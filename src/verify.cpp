#include "covarray/verify.hpp"

#include "covarray/combinatorics.hpp"
#include "covarray/detail/verify_kernel.hpp"
#include "covarray/log.hpp"
#include "covarray/thread_pool.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cassert>
#include <chrono>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <span>
#include <stop_token>
#include <thread>
#include <utility>

// The bitset kernel's AVX2 path: compiled with a per-function target
// attribute (not a global -mavx2), and only run after a run-time CPU check,
// so the library still runs on x86-64 CPUs without AVX2, and still builds
// elsewhere (where the scalar path is the only one).
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
#define COVARRAY_HAVE_AVX2_KERNEL 1 // NOLINT(cppcoreguidelines-macro-usage): used in #if
#include <immintrin.h>
#else
#define COVARRAY_HAVE_AVX2_KERNEL 0
#endif

namespace covarray {

namespace {

[[nodiscard]] auto product_of_levels(std::span<const std::uint8_t> levels) noexcept
    -> std::uint64_t {
    std::uint64_t total = 1;
    for (const auto level : levels) {
        total *= level;
    }
    return total;
}

// The most combinations of columns, or value tuples, the verifiers accept:
// half the range of `std::uint64_t`, so that rounding a count up (to whole
// chunks or bitset words) can't overflow either.
constexpr auto max_verifiable = std::numeric_limits<std::uint64_t>::max() / 2;

[[nodiscard]] auto too_large(std::string message) -> std::unexpected<Error> {
    return std::unexpected(
        Error{.code = ErrorCode::too_large_to_verify, .message = std::move(message)}
    );
}

// Whether `product_of_levels(levels)` is at most `max_verifiable`.
[[nodiscard]] auto tuple_count_fits(std::span<const std::uint8_t> levels) noexcept -> bool {
    std::uint64_t total = 1;
    for (const auto level : levels) {
        if (level != 0 && total > max_verifiable / level) {
            return false;
        }
        total *= level;
    }
    return true;
}

// The number of t-subsets of columns, or an `Error` if there are more than
// `max_verifiable`, or if some t-subset has more value tuples than that.
[[nodiscard]] auto count_subsets(const Spec& spec) -> std::expected<std::uint64_t, Error> {
    const auto t = spec.strength();
    const auto subsets = checked_binomial(spec.columns(), t);
    if (!subsets || *subsets > max_verifiable) {
        return too_large(
            std::format(
                "too many combinations to verify: choosing {} of {} columns gives more than 2^63",
                t, spec.columns()
            )
        );
    }
    // The t largest levels have the most tuples.
    std::vector<std::uint8_t> largest(t);
    std::ranges::partial_sort_copy(spec.levels(), largest, std::ranges::greater{});
    if (!tuple_count_fits(largest)) {
        return too_large(
            std::format("too many value tuples to verify: {} columns can take more than 2^63", t)
        );
    }
    return *subsets;
}

// Checks that the value tuples of all t-subsets together, which is
// `VerificationResult::total_tuples`, are at most `max_verifiable`.
[[nodiscard]] auto check_total_tuples(const Spec& spec) -> std::expected<void, Error> {
    const auto levels = spec.levels();
    const std::size_t n = levels.size();
    const std::size_t t = spec.strength();
    // sums[j]: the number of tuples over all j-subsets of the columns so far.
    std::vector<std::uint64_t> sums(t + 1, 0);
    sums[0] = 1;
    for (std::size_t i = 0; i < n; ++i) {
        // Only the sizes that can still grow to t with the columns left. Each
        // of those sums is at most the final one, so exceeding the limit here
        // means the total does too.
        const auto left = n - i - 1;
        const auto smallest = std::max<std::size_t>(t > left ? t - left : 0, 1);
        for (std::size_t j = std::min(i + 1, t); j >= smallest; --j) {
            if (sums[j - 1] > (max_verifiable - sums[j]) / levels[i]) {
                return too_large(
                    std::format(
                        "too many value tuples to verify: more than 2^63 over all combinations "
                        "of {} of {} columns",
                        t, n
                    )
                );
            }
            sums[j] += sums[j - 1] * levels[i];
        }
    }
    return {};
}

[[nodiscard]] auto
levels_for(std::span<const std::uint8_t> levels, std::span<const std::size_t> columns)
    -> std::vector<std::uint8_t> {
    std::vector<std::uint8_t> subset(columns.size());
    for (std::size_t i = 0; i < columns.size(); ++i) {
        subset[i] = levels[columns[i]];
    }
    return subset;
}

[[nodiscard]] auto to_vector(std::span<const std::size_t> values) -> std::vector<std::size_t> {
    return {values.begin(), values.end()};
}

// Per-worker scratch space for the per-t-subset kernels below, reused from
// one subset to the next so that checking a subset allocates nothing (the
// vectors only grow, the first few times they're used). One per worker,
// never shared between threads.
struct SubsetScratch {
    std::vector<std::uint8_t> levels;   // the subset's per-column levels
    std::vector<std::uint64_t> weights; // mixed-radix place value per column

    // Row kernel: covered-tuple bitset, bit i = tuple i.
    std::vector<std::uint64_t> words;

    // Bitset kernel: `tables[j]` holds, for every value tuple of
    // `prefix_columns[0..j]` in tuple-index order, the AND of those
    // columns' row bitsets (`table_entries[j]` of them, each
    // `ColumnBitsets::words` long). The first `valid_tables` are current;
    // consecutive subsets usually share all t-1 prefix columns, so most
    // subsets reuse every table.
    std::vector<std::size_t> prefix_columns;
    std::vector<std::uint64_t> table_entries;
    std::vector<std::vector<std::uint64_t>> tables;
    std::size_t valid_tables = 0;
    // The indices of the current subset's uncovered tuples, as the bitset
    // scan finds them.
    std::vector<std::uint64_t> missing_indices;

    // The automatic kernel choice for the last tuple count seen
    // (`KernelContext::use_bitsets`). It only depends on that count, which
    // is the same for every subset of a uniform-level array, so this
    // saves its two 64-bit divisions on almost every subset. 0 is never a
    // real tuple count (every level is at least 1).
    std::uint64_t cached_total = 0;
    bool cached_use_bitsets = false;
};

constexpr std::uint64_t word_bits = 64;
constexpr auto wildcard_row = std::numeric_limits<std::uint64_t>::max();

// Fills `scratch.levels` for `columns`, and returns the subset's tuple
// count (the product of its levels). Writes through a local pointer: a
// `uint8_t` store may alias anything, so writing through the vector
// would make the compiler reload its data pointer on every iteration.
auto prepare_levels(
    std::span<const std::uint8_t> levels, std::span<const std::size_t> columns,
    SubsetScratch& scratch
) -> std::uint64_t {
    const auto t = columns.size();
    if (scratch.levels.size() != t) {
        scratch.levels.resize(t);
    }
    auto* out = scratch.levels.data();
    std::uint64_t total = 1;
    for (std::size_t i = 0; i < t; ++i) {
        const auto level = levels[columns[i]];
        out[i] = level;
        total *= level;
    }
    return total;
}

// Fills `scratch.weights` from `scratch.levels` (`prepare_levels`), for
// the row kernel only: they make `sum(values[i] * weights[i])` equal
// `rank_tuple(levels, values)` (most significant digit first), without
// the per-row Horner loop's dependency chain.
auto prepare_weights(SubsetScratch& scratch) -> void {
    const auto t = scratch.levels.size();
    if (scratch.weights.size() != t) {
        scratch.weights.resize(t);
    }
    const auto* levels = scratch.levels.data();
    auto* weights = scratch.weights.data();
    std::uint64_t place = 1;
    for (std::size_t i = t; i-- > 0;) {
        weights[i] = place;
        place *= levels[i];
    }
}

// Row `r` projected onto `columns`, as a tuple index; or `wildcard_row` if
// any of those cells is a wildcard (value == that column's level). A
// wildcard cell isn't used to cover any tuple drawn from a subset that
// includes it (see docs/design/ca-file-format.md, "Alphabet"), so such a
// row is skipped for that subset.
[[nodiscard]] inline auto project_row(
    const CoveringArray& array, std::size_t r, std::span<const std::size_t> columns,
    const SubsetScratch& scratch
) noexcept -> std::uint64_t {
    std::uint64_t index = 0;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        const auto value = array[r, columns[i]];
        if (value >= scratch.levels[i]) {
            return wildcard_row;
        }
        index += value * scratch.weights[i];
    }
    return index;
}

// Marks every tuple some row covers in `scratch.words` (bit i of the
// bitset = tuple index i, for i < `total`), and returns whether all
// `total` tuples are covered. With `StopWhenFull`, stops scanning rows as
// soon as they are (the fail-fast verifiers' inner early exit; the bitset
// is then complete anyway).
//
// Subsets with at most 64 tuples -- every binary subset up to t=6, and
// v=3 up to t=3 -- keep the whole bitset in one register and test
// "full" with a single compare; larger ones use a word array and count
// newly set bits.
template <bool StopWhenFull>
// NOLINTNEXTLINE(readability-function-cognitive-complexity): two plain loops
auto mark_covered(
    const CoveringArray& array, std::span<const std::size_t> columns, std::uint64_t total,
    SubsetScratch& scratch
) -> bool {
    const auto rows = array.rows();
    if (total <= word_bits) {
        const std::uint64_t full =
            total == word_bits ? ~std::uint64_t{0} : (std::uint64_t{1} << total) - 1;
        std::uint64_t mask = 0;
        for (std::size_t r = 0; r < rows; ++r) {
            const auto index = project_row(array, r, columns, scratch);
            if (index == wildcard_row) {
                continue;
            }
            mask |= std::uint64_t{1} << index;
            if constexpr (StopWhenFull) {
                if (mask == full) {
                    break;
                }
            }
        }
        scratch.words.assign(1, mask);
        return mask == full;
    }

    scratch.words.assign((total + word_bits - 1) / word_bits, 0);
    std::uint64_t covered = 0;
    for (std::size_t r = 0; r < rows; ++r) {
        const auto index = project_row(array, r, columns, scratch);
        if (index == wildcard_row) {
            continue;
        }
        auto& word = scratch.words[index / word_bits];
        const auto bit = std::uint64_t{1} << (index % word_bits);
        if ((word & bit) == 0) {
            word |= bit;
            ++covered;
            if constexpr (StopWhenFull) {
                if (covered == total) {
                    break;
                }
            }
        }
    }
    return covered == total;
}

// Calls `fn(index)` for every tuple index `< total` whose bit in `words`
// is clear, in increasing order. Returns early, with `true`, as soon as
// `fn` returns `true`.
template <typename Fn>
auto for_each_uncovered(std::span<const std::uint64_t> words, std::uint64_t total, Fn fn) -> bool {
    for (std::size_t w = 0; w < words.size(); ++w) {
        auto uncovered = ~words[w];
        const auto bits_in_word = std::min(word_bits, total - (w * word_bits));
        if (bits_in_word < word_bits) {
            uncovered &= (std::uint64_t{1} << bits_in_word) - 1;
        }
        while (uncovered != 0) {
            const auto index =
                (w * word_bits) + static_cast<std::uint64_t>(std::countr_zero(uncovered));
            if (fn(index)) {
                return true;
            }
            uncovered &= uncovered - 1;
        }
    }
    return false;
}

// The bitset kernel's per-array input: for every column c and value
// x < levels[c], a bitset over the rows with bit r set when row r has x
// in column c. A wildcard cell (value == level) sets no bit, so it never
// covers anything, with no separate check. Built once per verification and
// shared, read-only, by every worker.
//
// Each bitset is `words` long, rounded up to a multiple of
// `bitset_block` so `intersects` can test a whole block at a time
// without a tail loop; the padding bits are always zero.
constexpr std::size_t bitset_block = 4;

// `rows` bits, in whole `bitset_block`s of 64-bit words.
[[nodiscard]] constexpr auto padded_bitset_words(std::size_t rows) noexcept -> std::size_t {
    const auto words = (rows + word_bits - 1) / word_bits;
    return ((words + bitset_block - 1) / bitset_block) * bitset_block;
}

struct ColumnBitsets {
    std::size_t words = 0;
    std::vector<std::size_t> offsets; // per column: index of its value-0 bitset
    std::vector<std::uint64_t> bits;

    // Value `value`'s bitset; values 0..level-1 of one column are
    // consecutive, `words` apart.
    [[nodiscard]] auto of(std::size_t column, std::size_t value) const noexcept
        -> const std::uint64_t* {
        return bits.data() + ((offsets[column] + value) * words);
    }
};

[[nodiscard]] auto
build_column_bitsets(const CoveringArray& array, std::span<const std::uint8_t> levels)
    -> ColumnBitsets {
    ColumnBitsets bitsets;
    const auto rows = array.rows();
    bitsets.words = padded_bitset_words(rows);
    bitsets.offsets.resize(levels.size());
    std::size_t total = 0;
    for (std::size_t c = 0; c < levels.size(); ++c) {
        bitsets.offsets[c] = total;
        total += levels[c];
    }
    bitsets.bits.assign(total * bitsets.words, 0);
    for (std::size_t r = 0; r < rows; ++r) {
        const auto row = array.row(r);
        const auto word = r / word_bits;
        const auto bit = std::uint64_t{1} << (r % word_bits);
        for (std::size_t c = 0; c < levels.size(); ++c) {
            if (row[c] < levels[c]) {
                bitsets.bits[((bitsets.offsets[c] + row[c]) * bitsets.words) + word] |= bit;
            }
        }
    }
    return bitsets;
}

// Whether two row bitsets share a row, i.e. whether the tuple they stand
// for is covered. Stops at the first block with a common row: a covered
// tuple usually has one in the first block or two, so only missing tuples
// (and rare ones) pay for all `words`.
[[nodiscard]] inline auto
intersects(const std::uint64_t* a, const std::uint64_t* b, std::size_t words) noexcept -> bool {
    for (std::size_t w = 0; w < words; w += bitset_block) {
        const auto common =
            (a[w] & b[w]) | (a[w + 1] & b[w + 1]) | (a[w + 2] & b[w + 2]) | (a[w + 3] & b[w + 3]);
        if (common != 0) {
            return true;
        }
    }
    return false;
}

#if COVARRAY_HAVE_AVX2_KERNEL
// `intersects` with one 256-bit `vptest` per block: it sets ZF exactly when
// `a & b` is all zero, so a block costs two loads and a test, with no
// separate AND, OR or compare. Unaligned loads, since nothing guarantees
// the bitsets' storage is 32-byte aligned (on current x86 CPUs an
// unaligned load of aligned data costs the same as an aligned one).
[[nodiscard]] __attribute__((target("avx2"))) inline auto
intersects_avx2(const std::uint64_t* a, const std::uint64_t* b, std::size_t words) noexcept
    -> bool {
    static_assert(bitset_block * sizeof(std::uint64_t) == sizeof(__m256i));
    for (std::size_t w = 0; w < words; w += bitset_block) {
        // The intrinsics take __m256i pointers.
        // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast)
        const auto va = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(a + w));
        const auto vb = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(b + w));
        // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
        if (_mm256_testz_si256(va, vb) == 0) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto cpu_has_avx2() noexcept -> bool {
    static const bool has_avx2 = static_cast<int>(__builtin_cpu_supports("avx2")) != 0;
    return has_avx2;
}
#else
[[nodiscard]] constexpr auto cpu_has_avx2() noexcept -> bool {
    return false;
}
#endif

// Brings `scratch.tables[0..t-2]` up to date for `columns`' first t-1
// columns, rebuilding only from the first column that differs from the
// ones they were built for. `scratch.levels` must already be `columns`'
// levels (`prepare_levels`).
auto update_prefix_tables(
    const ColumnBitsets& bitsets, std::span<const std::size_t> columns, SubsetScratch& scratch
) -> void {
    const auto prefix = columns.size() - 1;
    const auto words = bitsets.words;
    if (scratch.tables.size() < prefix) {
        scratch.tables.resize(prefix);
        scratch.table_entries.resize(prefix);
        scratch.prefix_columns.resize(prefix);
    }
    std::size_t j = 0;
    const auto valid = std::min(scratch.valid_tables, prefix);
    while (j < valid && scratch.prefix_columns[j] == columns[j]) {
        ++j;
    }
    for (; j < prefix; ++j) {
        const auto column = columns[j];
        const std::size_t level = scratch.levels[j];
        auto& table = scratch.tables[j];
        if (j == 0) {
            const auto* first = bitsets.of(column, 0);
            table.assign(first, first + (level * words));
            scratch.table_entries[0] = level;
        } else {
            const auto previous_entries = scratch.table_entries[j - 1];
            scratch.table_entries[j] = previous_entries * level;
            table.resize(scratch.table_entries[j] * words);
            const auto* previous = scratch.tables[j - 1].data();
            const auto* values = bitsets.of(column, 0);
            auto* out = table.data();
            for (std::uint64_t q = 0; q < previous_entries; ++q) {
                const auto* p = previous + (q * words);
                for (std::size_t x = 0; x < level; ++x) {
                    const auto* b = values + (x * words);
                    for (std::size_t w = 0; w < words; ++w) {
                        out[w] = p[w] & b[w];
                    }
                    out += words;
                }
            }
        }
        scratch.prefix_columns[j] = column;
    }
    scratch.valid_tables = prefix;
}

// Appends the index of every uncovered tuple of the current subset to
// `out`, in increasing tuple-index order (the prefix tuple is the more
// significant part, matching `rank_tuple`); with `first_only`, stops
// after the first. `last_column` is the subset's last column and `t` its
// size. Precondition: `update_prefix_tables` was called for the subset.
//
// Plain arguments that fit in registers, and indices out rather than a
// callback: the AVX2 copy below can't be inlined into its caller (see
// there), and passing it a callback's captures built that argument block
// on the stack on every call, which the profile showed stalling on
// store-to-load forwarding (docs/performance.md).
auto scan_bitset_tuples(
    const ColumnBitsets& bitsets, std::size_t last_column, const SubsetScratch& scratch,
    std::size_t t, bool first_only, std::vector<std::uint64_t>& out
) -> void {
    const auto words = bitsets.words;
    const std::size_t level = scratch.levels[t - 1];
    const auto* last = bitsets.of(last_column, 0);
    const auto entries = scratch.table_entries[t - 2];
    const auto* prefix = scratch.tables[t - 2].data();
    for (std::uint64_t q = 0; q < entries; ++q) {
        const auto* p = prefix + (q * words);
        for (std::size_t x = 0; x < level; ++x) {
            if (!intersects(p, last + (x * words), words)) {
                out.push_back((q * level) + x);
                if (first_only) {
                    return;
                }
            }
        }
    }
}

#if COVARRAY_HAVE_AVX2_KERNEL
// `scan_bitset_tuples` with `intersects_avx2`. A separate copy of the loop
// rather than a shared template: a function without the AVX2 target
// attribute can't inline `intersects_avx2`, so the loop that calls it per
// tuple has to carry the attribute itself.
__attribute__((target("avx2"))) auto scan_bitset_tuples_avx2(
    const ColumnBitsets& bitsets, std::size_t last_column, const SubsetScratch& scratch,
    std::size_t t, bool first_only, std::vector<std::uint64_t>& out
) -> void {
    const auto words = bitsets.words;
    const std::size_t level = scratch.levels[t - 1];
    const auto* last = bitsets.of(last_column, 0);
    const auto entries = scratch.table_entries[t - 2];
    const auto* prefix = scratch.tables[t - 2].data();
    for (std::uint64_t q = 0; q < entries; ++q) {
        const auto* p = prefix + (q * words);
        for (std::size_t x = 0; x < level; ++x) {
            if (!intersects_avx2(p, last + (x * words), words)) {
                out.push_back((q * level) + x);
                if (first_only) {
                    return;
                }
            }
        }
    }
}
#endif

// Whether the bitset kernel is expected to beat the row kernel on a
// subset of `total` tuples and `t` columns of an array with `rows` rows
// (`words` per row bitset). The row kernel costs about `rows * t`. The
// bitset kernel tests every tuple, each up to its first covering row:
// with `copies` rows per tuple on average, that row is about `1 / (copies
// + 1)` of the way down, so a tuple costs that fraction of the bitset's
// blocks, and at least one. Fitted to bench/ (see bench/README.md): this
// picks the faster kernel on every instance there, from binary arrays
// (bitsets up to 7x faster) to orthogonal arrays, where every tuple
// appears exactly once (rows up to 5x faster at v=23).
[[nodiscard]] auto bitsets_are_cheaper(
    std::uint64_t total, std::size_t t, std::size_t rows, std::size_t words
) noexcept -> bool {
    const std::uint64_t blocks = words / bitset_block;
    const auto copies = rows / std::max<std::uint64_t>(total, 1);
    const auto blocks_per_tuple = std::max<std::uint64_t>(blocks / (copies + 1), 1);
    return total * blocks_per_tuple <= std::uint64_t{rows} * t;
}

// What the per-subset kernels below need from the verification as a
// whole: the array, its levels, and (unless every subset uses the row
// kernel) its column bitsets.
struct KernelContext {
    const CoveringArray& array;
    std::span<const std::uint8_t> levels;
    detail::SubsetKernel kernel;
    ColumnBitsets bitsets;
    bool simd = false; // the bitset kernel uses `intersects_avx2`

    KernelContext(
        const CoveringArray& array_, std::span<const std::uint8_t> levels_, unsigned t,
        detail::SubsetKernel kernel_
    )
        : array(array_), levels(levels_), kernel(kernel_) {
        if (kernel == detail::SubsetKernel::automatic && !any_subset_prefers_bitsets(t)) {
            kernel = detail::SubsetKernel::rows;
        }
        if (kernel != detail::SubsetKernel::rows) {
            bitsets = build_column_bitsets(array, levels);
            simd = kernel != detail::SubsetKernel::bitsets_scalar && cpu_has_avx2();
        }
    }

    [[nodiscard]] auto
    use_bitsets(std::uint64_t total, std::size_t t, SubsetScratch& scratch) const noexcept -> bool {
        switch (kernel) {
        case detail::SubsetKernel::rows:
            return false;
        case detail::SubsetKernel::bitsets:
        case detail::SubsetKernel::bitsets_scalar:
            return true;
        case detail::SubsetKernel::automatic:
            break;
        }
        if (total != scratch.cached_total) {
            scratch.cached_total = total;
            scratch.cached_use_bitsets = bitsets_are_cheaper(total, t, array.rows(), bitsets.words);
        }
        return scratch.cached_use_bitsets;
    }

    // The bitset kernel for one subset: brings the prefix tables up to
    // date, then puts the indices of its uncovered tuples (only the first,
    // with `first_only`) in `scratch.missing_indices`, using the AVX2 test
    // when available.
    auto scan_bitsets(
        std::span<const std::size_t> columns, SubsetScratch& scratch, bool first_only
    ) const -> void {
        update_prefix_tables(bitsets, columns, scratch);
        scratch.missing_indices.clear();
        const auto t = columns.size();
#if COVARRAY_HAVE_AVX2_KERNEL
        if (simd) {
            scan_bitset_tuples_avx2(
                bitsets, columns[t - 1], scratch, t, first_only, scratch.missing_indices
            );
            return;
        }
#endif
        scan_bitset_tuples(
            bitsets, columns[t - 1], scratch, t, first_only, scratch.missing_indices
        );
    }

  private:
    // `bitsets_are_cheaper` only gets less likely as `total` grows, so
    // this checks the subset with the fewest tuples: the t smallest
    // levels. Saves building the bitsets when no subset would use them.
    [[nodiscard]] auto any_subset_prefers_bitsets(unsigned t) const -> bool {
        std::vector<std::uint8_t> sorted(levels.begin(), levels.end());
        std::ranges::sort(sorted);
        std::uint64_t smallest = 1;
        for (std::size_t i = 0; i < t && i < sorted.size(); ++i) {
            smallest *= sorted[i];
        }
        const auto rows = array.rows();
        return bitsets_are_cheaper(smallest, t, rows, padded_bitset_words(rows));
    }
};

// The per-t-subset kernel of `verify_index` and `verify_index_parallel`:
// appends every uncovered tuple of `columns` to `missing`, in increasing
// tuple-index order, and returns the subset's tuple count, for the
// caller's `total_tuples`. With the row kernel, one pass over the rows
// marks each row's projected value tuple as covered in a bitset sized to
// the subset's levels' product, then every unmarked index is listed.
//
// Shared by both index verifiers, which differ only in how they walk the
// t-subsets and where the results go, so the two can't drift apart in
// what "covered" means.
auto check_subset_index(
    const KernelContext& context, std::span<const std::size_t> columns,
    std::vector<MissingTuple>& missing, SubsetScratch& scratch
) -> std::uint64_t {
    const auto total = prepare_levels(context.levels, columns, scratch);
    const auto add = [&](std::uint64_t index) -> bool {
        missing.push_back(
            MissingTuple{
                .columns = to_vector(columns),
                .values = unrank_tuple(index, scratch.levels),
            }
        );
        return false;
    };
    if (context.use_bitsets(total, columns.size(), scratch)) {
        context.scan_bitsets(columns, scratch, false);
        for (const auto index : scratch.missing_indices) {
            add(index);
        }
        return total;
    }
    prepare_weights(scratch);
    if (!mark_covered<false>(context.array, columns, total, scratch)) {
        for_each_uncovered(scratch.words, total, add);
    }
    return total;
}

// The per-t-subset kernel of `verify_fast` and `verify_fast_parallel`:
// returns the subset's lowest-index missing tuple, or `nullopt` if it's
// fully covered. The row kernel stops scanning rows as soon as every tuple
// is covered; the bitset kernel stops at the first uncovered tuple.
auto check_subset_fast(
    const KernelContext& context, std::span<const std::size_t> columns, SubsetScratch& scratch
) -> std::optional<MissingTuple> {
    const auto total = prepare_levels(context.levels, columns, scratch);
    std::optional<MissingTuple> first;
    const auto take = [&](std::uint64_t index) -> bool {
        first = MissingTuple{
            .columns = to_vector(columns),
            .values = unrank_tuple(index, scratch.levels),
        };
        return true;
    };
    if (context.use_bitsets(total, columns.size(), scratch)) {
        context.scan_bitsets(columns, scratch, true);
        if (!scratch.missing_indices.empty()) {
            take(scratch.missing_indices.front());
        }
        return first;
    }
    prepare_weights(scratch);
    if (!mark_covered<true>(context.array, columns, total, scratch)) {
        for_each_uncovered(scratch.words, total, take);
    }
    return first;
}

// Not `std::hardware_destructive_interference_size`: GCC warns that its
// value can change between compiler versions (-Winterference-size), and 64
// bytes is the cache line on every target this project builds for.
constexpr std::size_t cache_line_size = 64;

// How the C(k, t) t-subsets, addressed by lexicographic rank
// (`rank_combination`), are split into contiguous chunks for the parallel
// verifiers. There are more chunks than threads so that threads which
// draw cheap chunks (subsets with fewer levels, or that reach full
// coverage early in `check_subset_fast`) pick up more of them, rather
// than idling while one thread finishes an expensive fixed range.
struct ChunkPlan {
    std::uint64_t total_subsets;
    std::uint64_t chunk_size;
    std::uint64_t chunk_count;
    unsigned threads;

    [[nodiscard]] auto begin_of(std::uint64_t chunk) const noexcept -> std::uint64_t {
        return chunk * chunk_size;
    }
    [[nodiscard]] auto end_of(std::uint64_t chunk) const noexcept -> std::uint64_t {
        return std::min(begin_of(chunk) + chunk_size, total_subsets);
    }
};

constexpr std::uint64_t chunks_per_thread = 16;

// With `threads == 0` (automatic), the least work, in row projections
// (t-subsets x rows), worth giving each worker: about 0.1-0.2 ms of
// kernel time, against tens of microseconds to start and join a thread.
// Measured (bench/): the 1,771-subset, 95-row `t3_v3_k23_N95` (~170k
// projections) ran faster sequentially than on any number of threads.
constexpr std::uint64_t min_auto_work_per_thread = std::uint64_t{1} << 18U;

[[nodiscard]] auto resolve_threads(unsigned threads, std::uint64_t total_subsets, std::size_t rows)
    -> unsigned {
    if (threads != 0) {
        return threads;
    }
    const unsigned hardware = std::max(1U, std::thread::hardware_concurrency());
    const auto rows_per_subset = std::max<std::uint64_t>(rows, 1);
    const auto work = total_subsets > max_verifiable / rows_per_subset
                          ? max_verifiable
                          : total_subsets * rows_per_subset;
    const auto affordable = std::max<std::uint64_t>(work / min_auto_work_per_thread, 1);
    return static_cast<unsigned>(std::min<std::uint64_t>(hardware, affordable));
}

// Precondition: `total_subsets > 0`.
[[nodiscard]] auto plan_chunks(std::uint64_t total_subsets, unsigned threads, std::size_t rows)
    -> ChunkPlan {
    assert(total_subsets > 0);
    const unsigned resolved = resolve_threads(threads, total_subsets, rows);
    const auto wanted = std::min(total_subsets, std::uint64_t{resolved} * chunks_per_thread);
    const auto chunk_size = (total_subsets + wanted - 1) / wanted;
    const auto chunk_count = (total_subsets + chunk_size - 1) / chunk_size;
    return ChunkPlan{
        .total_subsets = total_subsets,
        .chunk_size = chunk_size,
        .chunk_count = chunk_count,
        .threads = static_cast<unsigned>(std::min<std::uint64_t>(resolved, chunk_count)),
    };
}

// Runs `on_chunk(chunk, columns, begin, end, scratch)` for chunks of `plan`, on
// `plan.threads` workers that each claim the next unclaimed chunk (in
// increasing order) until none are left, or until their own `on_chunk`
// returns `false`: since a worker only ever claims chunks of higher rank
// than its last one, `false` means "nothing later can matter", and that
// worker stops claiming. `columns` holds the chunk's first t-subset
// (`unrank_combination(begin, ...)`) for `on_chunk` to advance with
// `next_combination`; `scratch` is that worker's own, reused across all the
// chunks it claims. Returns once every worker is done; results written
// by `on_chunk` are visible to the caller then (the workers are joined).
template <typename OnChunk>
auto run_chunks(const ChunkPlan& plan, std::size_t n, std::size_t t, OnChunk on_chunk) -> void {
    std::atomic<std::uint64_t> next_chunk{0};
    const auto worker = [&](const std::stop_token& /*unused*/) -> void {
        SubsetScratch scratch;
        while (true) {
            const auto chunk = next_chunk.fetch_add(1, std::memory_order_relaxed);
            if (chunk >= plan.chunk_count) {
                return;
            }
            const auto begin = plan.begin_of(chunk);
            auto columns = unrank_combination(begin, n, t);
            if (!on_chunk(
                    chunk, std::span<std::size_t>(columns), begin, plan.end_of(chunk), scratch
                )) {
                return;
            }
        }
    };

    // The pool's destructor drains and joins, so leaving this scope is the
    // "wait for every worker" step.
    ThreadPool pool(plan.threads);
    for (std::size_t i = 0; i < pool.size(); ++i) {
        [[maybe_unused]] const bool queued = pool.submit(worker);
        assert(queued); // nothing calls `request_stop()` on this private pool
    }
}

} // namespace

auto verify_reference(const CoveringArray& array, const Spec& spec)
    -> std::expected<VerificationResult, Error> {
    assert(array.columns() == spec.columns());
    if (const auto fits = check_total_tuples(spec); !fits) {
        return std::unexpected(fits.error());
    }
    const auto levels = spec.levels();
    const auto rows = array.rows();

    VerificationResult result{.total_tuples = 0, .missing = {}};

    for_each_combination(
        array.columns(), spec.strength(), [&](std::span<const std::size_t> columns) -> void {
            const auto subset_levels = levels_for(levels, columns);
            const auto total_for_subset = product_of_levels(subset_levels);
            result.total_tuples += total_for_subset;

            for (std::uint64_t index = 0; index < total_for_subset; ++index) {
                auto values = unrank_tuple(index, subset_levels);

                bool covered = false;
                for (std::size_t r = 0; r < rows && !covered; ++r) {
                    bool row_matches = true;
                    for (std::size_t i = 0; i < columns.size(); ++i) {
                        // `values[i]` is always `< subset_levels[i]` (from
                        // `unrank_tuple`), so a wildcard cell (value ==
                        // level) never matches here — a wildcard row
                        // correctly never covers any tuple for a subset
                        // that includes it, with no separate check needed.
                        if (array[r, columns[i]] != values[i]) {
                            row_matches = false;
                            break;
                        }
                    }
                    covered = row_matches;
                }

                if (!covered) {
                    result.missing.push_back(
                        MissingTuple{.columns = to_vector(columns), .values = std::move(values)}
                    );
                }
            }
        }
    );

    return result;
}

namespace {

// For the verifiers' debug log: which kernel a verification runs.
[[nodiscard]] auto describe_kernel(const KernelContext& context) -> std::string_view {
    switch (context.kernel) {
    case detail::SubsetKernel::rows:
        return "rows";
    case detail::SubsetKernel::bitsets:
    case detail::SubsetKernel::bitsets_scalar:
        return context.simd ? "bitsets (avx2)" : "bitsets (scalar)";
    case detail::SubsetKernel::automatic:
        break;
    }
    return context.simd ? "automatic (avx2)" : "automatic (scalar)";
}

// Logs, at debug level, what a verification is about to run.
auto log_verification_plan(
    std::string_view verifier, const CoveringArray& array, unsigned t, const ChunkPlan& plan,
    const KernelContext& context
) -> void {
    if (plan.threads == 1) {
        log_debug(
            "verify", "{}: N={} k={} t={}, {} t-combinations sequentially, kernel {}", verifier,
            array.rows(), array.columns(), t, plan.total_subsets, describe_kernel(context)
        );
        return;
    }
    log_debug(
        "verify", "{}: N={} k={} t={}, {} t-combinations on {} threads in {} chunks, kernel {}",
        verifier, array.rows(), array.columns(), t, plan.total_subsets, plan.threads,
        plan.chunk_count, describe_kernel(context)
    );
}

[[nodiscard]] auto elapsed_ms(std::chrono::steady_clock::time_point since) -> double {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since)
        .count();
}

auto fast_sequential(const KernelContext& context, std::size_t n, unsigned t)
    -> FastVerificationResult {
    FastVerificationResult result{.first_missing = std::nullopt};
    if (t > n) {
        return result;
    }

    // A manual combination walk (rather than `for_each_combination`) so
    // finding a missing tuple can break out of the t-subset loop itself,
    // not just skip the work inside one iteration of it.
    std::vector<std::size_t> columns(t);
    for (std::size_t i = 0; i < t; ++i) {
        columns[i] = i;
    }

    SubsetScratch scratch;
    do {
        result.first_missing = check_subset_fast(context, columns, scratch);
        if (result.first_missing.has_value()) {
            break;
        }
    } while (next_combination(columns, n));

    return result;
}

auto index_sequential(const KernelContext& context, std::size_t n, unsigned t)
    -> VerificationResult {
    VerificationResult result{.total_tuples = 0, .missing = {}};
    SubsetScratch scratch;
    for_each_combination(n, t, [&](std::span<const std::size_t> columns) -> void {
        result.total_tuples += check_subset_index(context, columns, result.missing, scratch);
    });
    return result;
}

} // namespace

namespace detail {

auto verify_fast_with(
    const CoveringArray& array, const Spec& spec, unsigned threads, SubsetKernel kernel
) -> std::expected<FastVerificationResult, Error> {
    assert(array.columns() == spec.columns());
    const auto levels = spec.levels();
    const auto n = array.columns();
    const auto t = spec.strength();

    const auto subsets = count_subsets(spec);
    if (!subsets) {
        return std::unexpected(subsets.error());
    }
    const auto total_subsets = *subsets;
    const auto started = std::chrono::steady_clock::now();
    const KernelContext context(array, levels, t, kernel);
    const auto plan = plan_chunks(total_subsets, threads, array.rows());
    log_verification_plan("fast", array, t, plan, context);
    const auto log_result = [&](const FastVerificationResult& result) -> void {
        log_debug(
            "verify", "fast: {} in {:.3f} ms", result.is_covering() ? "covering" : "not covering",
            elapsed_ms(started)
        );
    };
    if (plan.threads == 1) {
        auto result = fast_sequential(context, n, t);
        log_result(result);
        return result;
    }

    // Set once, by whichever worker first finds a failing subset; every
    // worker checks it before each subset and stops when it's set. Only
    // the worker whose `exchange` flips it writes `first_missing`, and the
    // caller reads it only after every worker has been joined (which
    // synchronizes with everything the workers did), so neither needs a
    // lock or anything stronger than relaxed ordering: the flag only has
    // to pick a single winner and, eventually, be seen.
    std::atomic<bool> found{false};
    std::optional<MissingTuple> first_missing;

    run_chunks(
        plan, n, t,
        [&](std::uint64_t /*chunk*/, std::span<std::size_t> columns, std::uint64_t begin,
            std::uint64_t end, SubsetScratch& scratch) -> bool {
            for (auto rank = begin; rank < end; ++rank) {
                if (found.load(std::memory_order_relaxed)) {
                    return false;
                }
                if (auto missing = check_subset_fast(context, columns, scratch)) {
                    if (!found.exchange(true, std::memory_order_relaxed)) {
                        first_missing = std::move(missing);
                    }
                    return false;
                }
                if (rank + 1 < end) {
                    [[maybe_unused]] const bool advanced = next_combination(columns, n);
                    assert(advanced);
                }
            }
            return true;
        }
    );

    FastVerificationResult result{.first_missing = std::move(first_missing)};
    log_result(result);
    return result;
}

auto verify_index_with(
    const CoveringArray& array, const Spec& spec, unsigned threads, SubsetKernel kernel
) -> std::expected<VerificationResult, Error> {
    assert(array.columns() == spec.columns());
    const auto levels = spec.levels();
    const auto n = array.columns();
    const auto t = spec.strength();

    const auto subsets = count_subsets(spec);
    if (!subsets) {
        return std::unexpected(subsets.error());
    }
    const auto total_subsets = *subsets;
    if (const auto fits = check_total_tuples(spec); !fits) {
        return std::unexpected(fits.error());
    }
    const auto started = std::chrono::steady_clock::now();
    const KernelContext context(array, levels, t, kernel);
    const auto plan = plan_chunks(total_subsets, threads, array.rows());
    log_verification_plan("index", array, t, plan, context);
    const auto log_result = [&](const VerificationResult& result) -> void {
        log_debug(
            "verify", "index: {} of {} tuples missing in {:.3f} ms", result.missing.size(),
            result.total_tuples, elapsed_ms(started)
        );
    };
    if (plan.threads == 1) {
        auto result = index_sequential(context, n, t);
        log_result(result);
        return result;
    }

    // One slot per chunk (not per thread), so merging them in chunk order
    // reproduces `verify_index`'s missing-tuple order exactly. Each slot
    // gets its own cache line so workers updating neighboring slots'
    // counters don't false-share.
    struct alignas(cache_line_size) ChunkResult {
        std::uint64_t total_tuples = 0;
        std::vector<MissingTuple> missing;
    };
    std::vector<ChunkResult> chunk_results(plan.chunk_count);

    run_chunks(
        plan, n, t,
        [&](std::uint64_t chunk, std::span<std::size_t> columns, std::uint64_t begin,
            std::uint64_t end, SubsetScratch& scratch) -> bool {
            auto& slot = chunk_results[chunk];
            for (auto rank = begin; rank < end; ++rank) {
                slot.total_tuples += check_subset_index(context, columns, slot.missing, scratch);
                if (rank + 1 < end) {
                    [[maybe_unused]] const bool advanced = next_combination(columns, n);
                    assert(advanced);
                }
            }
            return true;
        }
    );

    VerificationResult result{.total_tuples = 0, .missing = {}};
    std::size_t missing_count = 0;
    for (const auto& slot : chunk_results) {
        missing_count += slot.missing.size();
    }
    result.missing.reserve(missing_count);
    for (auto& slot : chunk_results) {
        result.total_tuples += slot.total_tuples;
        std::ranges::move(slot.missing, std::back_inserter(result.missing));
    }
    log_result(result);
    return result;
}

} // namespace detail

auto verify_index(const CoveringArray& array, const Spec& spec)
    -> std::expected<VerificationResult, Error> {
    return detail::verify_index_with(array, spec, 1, detail::SubsetKernel::automatic);
}

auto verify_fast(const CoveringArray& array, const Spec& spec)
    -> std::expected<FastVerificationResult, Error> {
    return detail::verify_fast_with(array, spec, 1, detail::SubsetKernel::automatic);
}

auto verify_fast_parallel(const CoveringArray& array, const Spec& spec, unsigned threads)
    -> std::expected<FastVerificationResult, Error> {
    return detail::verify_fast_with(array, spec, threads, detail::SubsetKernel::automatic);
}

auto verify_index_parallel(const CoveringArray& array, const Spec& spec, unsigned threads)
    -> std::expected<VerificationResult, Error> {
    return detail::verify_index_with(array, spec, threads, detail::SubsetKernel::automatic);
}

auto verify_combination(
    const CoveringArray& array, const Spec& spec, std::span<const std::size_t> columns
) -> std::expected<VerificationResult, Error> {
    assert(array.columns() == spec.columns());
    const auto invalid = [](std::string message) -> std::unexpected<Error> {
        return std::unexpected(
            Error{.code = ErrorCode::invalid_combination, .message = std::move(message)}
        );
    };
    if (columns.empty()) {
        return invalid("combination must name at least one column");
    }
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (columns[i] >= array.columns()) {
            return invalid(
                std::format(
                    "combination column {} is out of range (the array has {} columns)", columns[i],
                    array.columns()
                )
            );
        }
        if (i > 0 && columns[i] <= columns[i - 1]) {
            return invalid(
                std::format(
                    "combination columns must be strictly increasing, got {} after {}", columns[i],
                    columns[i - 1]
                )
            );
        }
    }

    // Written the plain way on purpose (see the header): its own
    // `vector<bool>` and `rank_tuple`, not the shared kernel.
    const auto subset_levels = levels_for(spec.levels(), columns);
    if (!tuple_count_fits(subset_levels)) {
        return too_large(
            std::format(
                "too many value tuples to verify: {} columns can take more than 2^63",
                columns.size()
            )
        );
    }
    const auto total = product_of_levels(subset_levels);
    std::vector<bool> covered(total, false);
    std::vector<std::uint8_t> values(columns.size());
    for (std::size_t r = 0; r < array.rows(); ++r) {
        bool has_wildcard = false;
        for (std::size_t i = 0; i < columns.size(); ++i) {
            values[i] = array[r, columns[i]];
            has_wildcard |= values[i] >= subset_levels[i];
        }
        if (!has_wildcard) {
            covered[rank_tuple(subset_levels, values)] = true;
        }
    }

    VerificationResult result{.total_tuples = total, .missing = {}};
    for (std::uint64_t index = 0; index < total; ++index) {
        if (!covered[index]) {
            result.missing.push_back(
                MissingTuple{
                    .columns = to_vector(columns),
                    .values = unrank_tuple(index, subset_levels),
                }
            );
        }
    }
    return result;
}

} // namespace covarray
