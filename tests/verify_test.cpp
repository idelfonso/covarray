#include "covarray/combinatorics.hpp"
#include "covarray/covering_array.hpp"
#include "covarray/detail/verify_kernel.hpp"
#include "covarray/log.hpp"
#include "covarray/spec.hpp"
#include "covarray/verify.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <iterator>
#include <memory>
#include <mutex>
#include <numeric>
#include <random>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace covarray {

namespace {

// OA(4; 2, 3, 2): every column pair sees all 4 value combinations across
// these 4 rows.
[[nodiscard]] auto make_fully_covered_array() -> CoveringArray {
    CoveringArray array(4, 3);
    const std::array<std::array<std::uint8_t, 3>, 4> rows{
        {{0, 0, 0}, {0, 1, 1}, {1, 0, 1}, {1, 1, 0}},
    };
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            array[r, c] = rows[r][c];
        }
    }
    return array;
}

// The same 3-row truncation of `make_fully_covered_array()` used by
// `BothVerifiersListTheSameMissingTuplesForATruncatedArray`, factored out so
// `verify_fast`'s tests can reuse the same hand-verified instance.
[[nodiscard]] auto make_truncated_array() -> CoveringArray {
    const auto array = make_fully_covered_array();
    CoveringArray truncated(3, 3);
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            truncated[r, c] = array[r, c];
        }
    }
    return truncated;
}

[[nodiscard]] auto contains_missing_tuple(
    const std::vector<MissingTuple>& missing, std::vector<std::size_t> columns,
    std::vector<std::uint8_t> values
) -> bool {
    return std::ranges::any_of(missing, [&](const MissingTuple& tuple) -> bool {
        return tuple.columns == columns && tuple.values == values;
    });
}

struct RandomInstance {
    CoveringArray array;
    Spec spec;
};

[[nodiscard]] auto make_random_instance(std::mt19937_64& rng) -> RandomInstance {
    std::uniform_int_distribution<std::size_t> columns_dist(2, 5);
    const auto columns = columns_dist(rng);
    std::uniform_int_distribution<unsigned> strength_dist(
        2, std::min<unsigned>(3, static_cast<unsigned>(columns))
    );
    const auto strength = strength_dist(rng);

    std::uniform_int_distribution<int> level_dist(2, 4);
    std::vector<std::uint8_t> levels(columns);
    for (auto& level : levels) {
        level = static_cast<std::uint8_t>(level_dist(rng));
    }
    auto spec = Spec::create(strength, levels);

    std::uniform_int_distribution<std::size_t> rows_dist(1, 12);
    const auto rows = rows_dist(rng);
    CoveringArray array(rows, columns);
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            std::uniform_int_distribution<unsigned> value_dist(0, levels[c] - 1U);
            array[r, c] = static_cast<std::uint8_t>(value_dist(rng));
        }
    }
    return RandomInstance{.array = std::move(array), .spec = std::move(*spec)};
}

void expect_same_result(const VerificationResult& a, const VerificationResult& b) {
    EXPECT_EQ(a.total_tuples, b.total_tuples);
    ASSERT_EQ(a.missing.size(), b.missing.size());
    for (std::size_t i = 0; i < a.missing.size(); ++i) {
        EXPECT_EQ(a.missing[i].columns, b.missing[i].columns) << "i=" << i;
        EXPECT_EQ(a.missing[i].values, b.missing[i].values) << "i=" << i;
    }
}

// Column 2 is a wildcard in every row (value == its level, 2): per
// docs/design/ca-file-format.md, that column is never used to cover any
// tuple, so any subset including it is 0% covered while {0,1} alone is
// still fully covered by the first 4 rows.
[[nodiscard]] auto make_array_with_a_wildcard_column() -> CoveringArray {
    CoveringArray array(4, 3);
    const std::array<std::array<std::uint8_t, 3>, 4> rows{
        {{0, 0, 2}, {0, 1, 2}, {1, 0, 2}, {1, 1, 2}},
    };
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            array[r, c] = rows[r][c];
        }
    }
    return array;
}

} // namespace

TEST(Verify, IndexDoesNotCrashOnAWildcardCellAndExcludesItsSubsetsFromCoverage) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_array_with_a_wildcard_column();

    const auto result = verify_index(array, *spec).value();
    EXPECT_EQ(result.missing.size(), 8); // all 2*2*2 tuples over {0,2} and {1,2}
    EXPECT_FALSE(contains_missing_tuple(result.missing, {0, 1}, {0, 0}));
    EXPECT_TRUE(contains_missing_tuple(result.missing, {0, 2}, {0, 0}));
    EXPECT_TRUE(contains_missing_tuple(result.missing, {1, 2}, {0, 0}));
}

TEST(Verify, ReferenceAndIndexAgreeOnAWildcardCell) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_array_with_a_wildcard_column();

    const auto reference = verify_reference(array, *spec).value();
    const auto index = verify_index(array, *spec).value();
    expect_same_result(reference, index);
}

TEST(Verify, FastDoesNotCrashOnAWildcardCell) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_array_with_a_wildcard_column();

    const auto result = verify_fast(array, *spec).value();
    ASSERT_FALSE(result.is_covering());
    EXPECT_EQ(result.first_missing->columns, (std::vector<std::size_t>{0, 2}));
}

TEST(Verify, ReferenceFindsFullCoverage) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_fully_covered_array();

    const auto result = verify_reference(array, *spec).value();
    EXPECT_EQ(result.total_tuples, 12); // C(3,2) subsets * 2*2 tuples each
    EXPECT_TRUE(result.missing.empty());
    EXPECT_DOUBLE_EQ(result.coverage_percent(), 100.0);
}

TEST(Verify, IndexFindsFullCoverage) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_fully_covered_array();

    const auto result = verify_index(array, *spec).value();
    EXPECT_EQ(result.total_tuples, 12);
    EXPECT_TRUE(result.missing.empty());
    EXPECT_DOUBLE_EQ(result.coverage_percent(), 100.0);
}

TEST(Verify, BothVerifiersListTheSameMissingTuplesForATruncatedArray) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto truncated = make_truncated_array();

    const auto reference = verify_reference(truncated, *spec).value();
    const auto index = verify_index(truncated, *spec).value();
    expect_same_result(reference, index);

    EXPECT_EQ(reference.total_tuples, 12);
    EXPECT_EQ(reference.missing.size(), 3);
    EXPECT_DOUBLE_EQ(reference.coverage_percent(), 75.0);

    EXPECT_TRUE(contains_missing_tuple(reference.missing, {0, 1}, {1, 1}));
    EXPECT_TRUE(contains_missing_tuple(reference.missing, {0, 2}, {1, 0}));
    EXPECT_TRUE(contains_missing_tuple(reference.missing, {1, 2}, {1, 0}));
}

TEST(Verify, ReferenceAndIndexAgreeOnRandomInstances) {
    std::mt19937_64 rng(1234567);
    for (int iteration = 0; iteration < 1000; ++iteration) {
        auto instance = make_random_instance(rng);
        const auto reference = verify_reference(instance.array, instance.spec).value();
        const auto index = verify_index(instance.array, instance.spec).value();
        expect_same_result(reference, index);
    }
}

TEST(Verify, FastFindsFullCoverage) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_fully_covered_array();

    const auto result = verify_fast(array, *spec).value();
    EXPECT_TRUE(result.is_covering());
    EXPECT_FALSE(result.first_missing.has_value());
}

TEST(Verify, FastFindsAMissingTupleForATruncatedArray) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto truncated = make_truncated_array();

    const auto result = verify_fast(truncated, *spec).value();
    ASSERT_FALSE(result.is_covering());
    ASSERT_TRUE(result.first_missing.has_value());
    // Columns {0,1} is the lexicographically first pair and is itself
    // incomplete (rows only cover (0,0), (0,1), (1,0)), so it's what a
    // fail-fast walk must report.
    EXPECT_EQ(result.first_missing->columns, (std::vector<std::size_t>{0, 1}));
    EXPECT_EQ(result.first_missing->values, (std::vector<std::uint8_t>{1, 1}));
}

TEST(Verify, FastAgreesWithIndexOnRandomInstances) {
    std::mt19937_64 rng(7654321);
    for (int iteration = 0; iteration < 1000; ++iteration) {
        auto instance = make_random_instance(rng);
        const auto index = verify_index(instance.array, instance.spec).value();
        const auto fast = verify_fast(instance.array, instance.spec).value();

        EXPECT_EQ(fast.is_covering(), index.missing.empty());
        if (!index.missing.empty()) {
            ASSERT_TRUE(fast.first_missing.has_value());
            // Both walk t-subsets in the same lexicographic order and pick
            // the smallest unmarked tuple index within one subset, so the
            // first failure a fail-fast walk reports is exactly the first
            // entry a full enumeration would have listed.
            EXPECT_EQ(fast.first_missing->columns, index.missing.front().columns);
            EXPECT_EQ(fast.first_missing->values, index.missing.front().values);
        }
    }
}

} // namespace covarray

namespace covarray {

namespace {

// Wider than `make_random_instance` (up to 12 columns, strength up to 4,
// up to 80 rows), so there are hundreds of t-subsets to split into chunks,
// and enough rows that many instances are covering or fail only at a late
// subset -- the cases where the parallel early exit actually has to reason
// about rank order.
[[nodiscard]] auto make_wide_random_instance(std::mt19937_64& rng) -> RandomInstance {
    std::uniform_int_distribution<std::size_t> columns_dist(4, 12);
    const auto columns = columns_dist(rng);
    std::uniform_int_distribution<unsigned> strength_dist(2, 4);
    const auto strength = std::min<unsigned>(strength_dist(rng), static_cast<unsigned>(columns));

    std::uniform_int_distribution<int> level_dist(2, 3);
    std::vector<std::uint8_t> levels(columns);
    for (auto& level : levels) {
        level = static_cast<std::uint8_t>(level_dist(rng));
    }
    auto spec = Spec::create(strength, levels);

    std::uniform_int_distribution<std::size_t> rows_dist(1, 80);
    const auto rows = rows_dist(rng);
    CoveringArray array(rows, columns);
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            std::uniform_int_distribution<unsigned> value_dist(0, levels[c] - 1U);
            array[r, c] = static_cast<std::uint8_t>(value_dist(rng));
        }
    }
    return RandomInstance{.array = std::move(array), .spec = std::move(*spec)};
}

// The full factorial 2^k (every binary row), minus every row matching
// `values` on `columns` for each `{columns, values}` hole. For strength
// t == holes' size, each hole makes exactly its own t-subset miss exactly
// its own tuple: any other t-subset has a column outside the hole, which
// can take the value the hole's rows lacked.
[[nodiscard]] auto make_binary_factorial_with_holes(
    std::size_t k,
    const std::vector<std::pair<std::vector<std::size_t>, std::vector<std::uint8_t>>>& holes
) -> CoveringArray {
    std::vector<std::vector<std::uint8_t>> rows;
    for (std::uint64_t bits = 0; bits < (std::uint64_t{1} << k); ++bits) {
        std::vector<std::uint8_t> row(k);
        for (std::size_t c = 0; c < k; ++c) {
            row[c] = static_cast<std::uint8_t>((bits >> (k - 1 - c)) & 1U);
        }
        const bool in_a_hole = std::ranges::any_of(holes, [&](const auto& hole) -> bool {
            const auto& [columns, values] = hole;
            for (std::size_t i = 0; i < columns.size(); ++i) {
                if (row[columns[i]] != values[i]) {
                    return false;
                }
            }
            return true;
        });
        if (!in_a_hole) {
            rows.push_back(std::move(row));
        }
    }
    CoveringArray array(rows.size(), k);
    for (std::size_t r = 0; r < rows.size(); ++r) {
        for (std::size_t c = 0; c < k; ++c) {
            array[r, c] = rows[r][c];
        }
    }
    return array;
}

constexpr std::array<unsigned, 7> parallel_thread_counts{0, 1, 2, 3, 4, 8, 64};

// `verify_fast_parallel`'s contract on a non-covering array: the reported
// tuple is genuinely missing (checked against `verify_reference`, which
// shares no code with the fast kernel), and it is the lowest-index missing
// tuple of its combination (checked with `verify_combination`).
void expect_genuine_failure(
    const CoveringArray& array, const Spec& spec, const FastVerificationResult& result,
    const VerificationResult& reference
) {
    ASSERT_FALSE(result.is_covering());
    const auto& reported = *result.first_missing;
    EXPECT_TRUE(contains_missing_tuple(reference.missing, reported.columns, reported.values));

    const auto combination = verify_combination(array, spec, reported.columns);
    ASSERT_TRUE(combination.has_value());
    ASSERT_FALSE(combination->missing.empty());
    EXPECT_EQ(combination->missing.front().values, reported.values);
}

void expect_fast_parallel_is_correct(const CoveringArray& array, const Spec& spec) {
    const auto reference = verify_reference(array, spec).value();
    for (const auto threads : parallel_thread_counts) {
        SCOPED_TRACE(std::format("threads={}", threads));
        const auto result = verify_fast_parallel(array, spec, threads).value();
        ASSERT_EQ(result.is_covering(), reference.missing.empty());
        if (!result.is_covering()) {
            expect_genuine_failure(array, spec, result, reference);
        }
    }
}

} // namespace

TEST(VerifyParallel, FastIsCorrectOnRandomInstances) {
    std::mt19937_64 rng(20261222);
    int covering = 0;
    for (int iteration = 0; iteration < 300; ++iteration) {
        SCOPED_TRACE(std::format("iteration={}", iteration));
        auto instance = make_wide_random_instance(rng);
        covering += verify_fast(instance.array, instance.spec).value().is_covering() ? 1 : 0;
        expect_fast_parallel_is_correct(instance.array, instance.spec);
    }
    // Not a correctness check: guards against the generator drifting into
    // producing only one kind of instance, which would hollow out the test.
    EXPECT_GT(covering, 10);
    EXPECT_LT(covering, 290);
}

TEST(VerifyParallel, IndexMatchesSequentialOnRandomInstances) {
    std::mt19937_64 rng(12222026);
    for (int iteration = 0; iteration < 300; ++iteration) {
        auto instance = make_wide_random_instance(rng);
        const auto sequential = verify_index(instance.array, instance.spec).value();
        for (const auto threads : parallel_thread_counts) {
            SCOPED_TRACE(std::format("iteration={} threads={}", iteration, threads));
            expect_same_result(
                sequential, verify_index_parallel(instance.array, instance.spec, threads).value()
            );
        }
    }
}

TEST(VerifyParallel, FastReportsTheOnlyFailingSubsetWhenItIsLastInRankOrder) {
    // k=10, t=3: 120 subsets, the hole in {7,8,9}, the last one. With a
    // single failing subset the answer is fully determined.
    const auto array = make_binary_factorial_with_holes(10, {{{7, 8, 9}, {1, 0, 1}}});
    const auto spec = Spec::create(3, std::vector<std::uint8_t>(10, 2));
    ASSERT_TRUE(spec.has_value());
    for (const auto threads : parallel_thread_counts) {
        SCOPED_TRACE(std::format("threads={}", threads));
        const auto result = verify_fast_parallel(array, *spec, threads).value();
        ASSERT_FALSE(result.is_covering());
        EXPECT_EQ(result.first_missing->columns, (std::vector<std::size_t>{7, 8, 9}));
        EXPECT_EQ(result.first_missing->values, (std::vector<std::uint8_t>{1, 0, 1}));
    }
}

TEST(VerifyParallel, FastReportsOneOfSeveralFailingSubsetsWithItsOwnMissingTuple) {
    // Holes at the first, a middle and the last subset: any of the three
    // may be reported, but always with that hole's own missing tuple.
    const std::vector<std::pair<std::vector<std::size_t>, std::vector<std::uint8_t>>> holes{
        {{0, 1, 2}, {1, 1, 0}},
        {{2, 5, 8}, {1, 1, 1}},
        {{7, 8, 9}, {0, 0, 0}},
    };
    const auto array = make_binary_factorial_with_holes(10, holes);
    const auto spec = Spec::create(3, std::vector<std::uint8_t>(10, 2));
    ASSERT_TRUE(spec.has_value());
    for (int repeat = 0; repeat < 20; ++repeat) {
        for (const auto threads : parallel_thread_counts) {
            SCOPED_TRACE(std::format("repeat={} threads={}", repeat, threads));
            const auto result = verify_fast_parallel(array, *spec, threads).value();
            ASSERT_FALSE(result.is_covering());
            EXPECT_TRUE(std::ranges::any_of(holes, [&](const auto& hole) -> bool {
                return hole.first == result.first_missing->columns &&
                       hole.second == result.first_missing->values;
            }));
        }
    }
    // And the full enumeration finds exactly the three holes, in rank order.
    const auto index = verify_index_parallel(array, *spec, 4).value();
    ASSERT_EQ(index.missing.size(), 3U);
    for (std::size_t i = 0; i < holes.size(); ++i) {
        EXPECT_EQ(index.missing[i].columns, holes[i].first);
        EXPECT_EQ(index.missing[i].values, holes[i].second);
    }
}

TEST(VerifyParallel, FastFindsFullCoverage) {
    const auto array = make_binary_factorial_with_holes(10, {});
    const auto spec = Spec::create(4, std::vector<std::uint8_t>(10, 2));
    ASSERT_TRUE(spec.has_value());
    for (const auto threads : parallel_thread_counts) {
        SCOPED_TRACE(std::format("threads={}", threads));
        EXPECT_TRUE(verify_fast_parallel(array, *spec, threads).value().is_covering());
        const auto index = verify_index_parallel(array, *spec, threads).value();
        EXPECT_TRUE(index.missing.empty());
        EXPECT_EQ(index.total_tuples, 210U * 16U); // C(10,4) * 2^4
    }
}

TEST(VerifyParallel, HandlesAWildcardColumnLikeTheSequentialVerifiers) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_array_with_a_wildcard_column();
    expect_fast_parallel_is_correct(array, *spec);
    for (const auto threads : parallel_thread_counts) {
        SCOPED_TRACE(std::format("threads={}", threads));
        expect_same_result(
            verify_index(array, *spec).value(), verify_index_parallel(array, *spec, threads).value()
        );
    }
}

namespace {

// Like `make_wide_random_instance`, but with up to 300 rows (so row
// bitsets span several 64-bit words and more than one `intersects`
// block), levels up to 4, ~5% wildcard cells, and sometimes no rows at
// all: the inputs where the bitset kernel's padding, prefix caching and
// wildcard handling could go wrong.
[[nodiscard]] auto make_kernel_test_instance(std::mt19937_64& rng) -> RandomInstance {
    std::uniform_int_distribution<std::size_t> columns_dist(3, 9);
    const auto columns = columns_dist(rng);
    std::uniform_int_distribution<unsigned> strength_dist(2, 4);
    const auto strength = std::min<unsigned>(strength_dist(rng), static_cast<unsigned>(columns));

    std::uniform_int_distribution<int> level_dist(2, 4);
    std::vector<std::uint8_t> levels(columns);
    for (auto& level : levels) {
        level = static_cast<std::uint8_t>(level_dist(rng));
    }
    auto spec = Spec::create(strength, levels);

    std::uniform_int_distribution<std::size_t> rows_dist(0, 300);
    const auto rows = rows_dist(rng);
    std::uniform_int_distribution<int> wildcard_dist(0, 19);
    CoveringArray array(rows, columns);
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            std::uniform_int_distribution<unsigned> value_dist(0, levels[c] - 1U);
            array[r, c] =
                wildcard_dist(rng) == 0 ? levels[c] : static_cast<std::uint8_t>(value_dist(rng));
        }
    }
    return RandomInstance{.array = std::move(array), .spec = std::move(*spec)};
}

constexpr std::array<detail::SubsetKernel, 4> kernels{
    detail::SubsetKernel::automatic,
    detail::SubsetKernel::rows,
    detail::SubsetKernel::bitsets,
    detail::SubsetKernel::bitsets_scalar,
};

constexpr std::array<unsigned, 3> kernel_thread_counts{1, 0, 4};

} // namespace

TEST(VerifyKernel, IndexMatchesTheReferenceForEveryKernelAndThreadCount) {
    std::mt19937_64 rng(20261223);
    for (int iteration = 0; iteration < 200; ++iteration) {
        SCOPED_TRACE(std::format("iteration={}", iteration));
        const auto instance = make_kernel_test_instance(rng);
        const auto reference = verify_reference(instance.array, instance.spec).value();
        for (const auto kernel : kernels) {
            for (const auto threads : kernel_thread_counts) {
                SCOPED_TRACE(
                    std::format("kernel={} threads={}", static_cast<int>(kernel), threads)
                );
                expect_same_result(
                    reference,
                    detail::verify_index_with(instance.array, instance.spec, threads, kernel)
                        .value()
                );
            }
        }
    }
}

TEST(VerifyKernel, SequentialFastReportsTheSameTupleWithEveryKernel) {
    std::mt19937_64 rng(20261224);
    for (int iteration = 0; iteration < 200; ++iteration) {
        SCOPED_TRACE(std::format("iteration={}", iteration));
        const auto instance = make_kernel_test_instance(rng);
        const auto rows =
            detail::verify_fast_with(instance.array, instance.spec, 1, detail::SubsetKernel::rows)
                .value();
        for (const auto kernel : kernels) {
            SCOPED_TRACE(std::format("kernel={}", static_cast<int>(kernel)));
            const auto result =
                detail::verify_fast_with(instance.array, instance.spec, 1, kernel).value();
            ASSERT_EQ(result.is_covering(), rows.is_covering());
            if (!rows.is_covering()) {
                EXPECT_EQ(result.first_missing->columns, rows.first_missing->columns);
                EXPECT_EQ(result.first_missing->values, rows.first_missing->values);
            }
        }
    }
}

TEST(VerifyKernel, ParallelFastReportsAGenuineFailureWithEveryKernel) {
    std::mt19937_64 rng(20261225);
    for (int iteration = 0; iteration < 200; ++iteration) {
        SCOPED_TRACE(std::format("iteration={}", iteration));
        const auto instance = make_kernel_test_instance(rng);
        const auto reference = verify_reference(instance.array, instance.spec).value();
        for (const auto kernel : kernels) {
            for (const auto threads : kernel_thread_counts) {
                SCOPED_TRACE(
                    std::format("kernel={} threads={}", static_cast<int>(kernel), threads)
                );
                const auto result =
                    detail::verify_fast_with(instance.array, instance.spec, threads, kernel)
                        .value();
                ASSERT_EQ(result.is_covering(), reference.missing.empty());
                if (!result.is_covering()) {
                    expect_genuine_failure(instance.array, instance.spec, result, reference);
                }
            }
        }
    }
}

TEST(VerifyKernel, BitsetsFindTheOnlyHoleOfAWideBinaryArray) {
    // 2^10 = 1024 rows: 16 words per row bitset, 4 blocks.
    const auto array = make_binary_factorial_with_holes(10, {{{2, 5, 9}, {0, 1, 1}}});
    auto spec = Spec::create(3, std::vector<std::uint8_t>(10, 2));
    ASSERT_TRUE(spec.has_value());
    for (const auto threads : kernel_thread_counts) {
        SCOPED_TRACE(std::format("threads={}", threads));
        const auto fast =
            detail::verify_fast_with(array, *spec, threads, detail::SubsetKernel::bitsets).value();
        ASSERT_FALSE(fast.is_covering());
        EXPECT_EQ(fast.first_missing->columns, (std::vector<std::size_t>{2, 5, 9}));
        EXPECT_EQ(fast.first_missing->values, (std::vector<std::uint8_t>{0, 1, 1}));

        const auto index =
            detail::verify_index_with(array, *spec, threads, detail::SubsetKernel::bitsets).value();
        ASSERT_EQ(index.missing.size(), 1U);
        EXPECT_EQ(index.missing.front().columns, (std::vector<std::size_t>{2, 5, 9}));
        EXPECT_EQ(index.missing.front().values, (std::vector<std::uint8_t>{0, 1, 1}));
    }
}

namespace {

class MessageCapturingSink final : public LogSink {
  public:
    auto write(const LogRecord& record) -> void override {
        const std::scoped_lock lock(mutex_);
        messages_.push_back(std::format("{}|{}", record.category, record.message));
    }

    [[nodiscard]] auto messages() const -> std::vector<std::string> {
        const std::scoped_lock lock(mutex_);
        return messages_;
    }

  private:
    mutable std::mutex mutex_;
    std::vector<std::string> messages_;
};

[[nodiscard]] auto
count_starting_with(const std::vector<std::string>& messages, std::string_view prefix)
    -> std::size_t {
    return static_cast<std::size_t>(
        std::ranges::count_if(messages, [&](const std::string& m) -> bool {
            return m.starts_with(prefix);
        })
    );
}

} // namespace

TEST(VerifyLogging, LogsThePlanAndResultAtDebugLevel) {
    const auto array = make_binary_factorial_with_holes(10, {});
    auto spec = Spec::create(3, std::vector<std::uint8_t>(10, 2));
    ASSERT_TRUE(spec.has_value());

    auto sink = std::make_shared<MessageCapturingSink>();
    set_log_sink(sink, LogLevel::debug);
    [[maybe_unused]] const auto fast = verify_fast_parallel(array, *spec, 4).value();
    [[maybe_unused]] const auto index = verify_index(array, *spec).value();
    set_log_sink(nullptr);

    const auto messages = sink->messages();
    EXPECT_EQ(
        count_starting_with(
            messages, "verify|fast: N=1024 k=10 t=3, 120 t-combinations on 4 threads"
        ),
        1U
    );
    EXPECT_EQ(count_starting_with(messages, "verify|fast: covering in "), 1U);
    EXPECT_EQ(
        count_starting_with(
            messages, "verify|index: N=1024 k=10 t=3, 120 t-combinations sequentially"
        ),
        1U
    );
    EXPECT_EQ(count_starting_with(messages, "verify|index: 0 of 960 tuples missing in "), 1U);
}

TEST(VerifyLogging, LogsNothingAboveDebugLevel) {
    const auto array = make_binary_factorial_with_holes(6, {});
    auto spec = Spec::create(2, std::vector<std::uint8_t>(6, 2));
    ASSERT_TRUE(spec.has_value());

    auto sink = std::make_shared<MessageCapturingSink>();
    set_log_sink(sink, LogLevel::info);
    [[maybe_unused]] const auto fast = verify_fast_parallel(array, *spec).value();
    set_log_sink(nullptr);
    EXPECT_TRUE(sink->messages().empty());
}

TEST(VerifyCombination, ListsEveryMissingTupleOfOneCombination) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    // Rows (0,0,0), (0,1,1), (1,0,1): columns {0,1} miss only (1,1).
    const auto result =
        verify_combination(make_truncated_array(), *spec, std::vector<std::size_t>{0, 1});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->total_tuples, 4U);
    ASSERT_EQ(result->missing.size(), 1U);
    EXPECT_EQ(result->missing[0].columns, (std::vector<std::size_t>{0, 1}));
    EXPECT_EQ(result->missing[0].values, (std::vector<std::uint8_t>{1, 1}));
}

TEST(VerifyCombination, FindsNothingMissingOnACoveredCombination) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto result =
        verify_combination(make_fully_covered_array(), *spec, std::vector<std::size_t>{1, 2});
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->total_tuples, 4U);
    EXPECT_TRUE(result->missing.empty());
}

TEST(VerifyCombination, ExcludesWildcardCellsFromCoverage) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_array_with_a_wildcard_column();
    const auto with_wildcard = verify_combination(array, *spec, std::vector<std::size_t>{0, 2});
    ASSERT_TRUE(with_wildcard.has_value());
    EXPECT_EQ(with_wildcard->missing.size(), 4U); // column 2 is a wildcard in every row
    const auto without = verify_combination(array, *spec, std::vector<std::size_t>{0, 1});
    ASSERT_TRUE(without.has_value());
    EXPECT_TRUE(without->missing.empty());
}

TEST(VerifyCombination, AcceptsSizesOtherThanTheSpecsStrength) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_fully_covered_array();
    const auto single = verify_combination(array, *spec, std::vector<std::size_t>{2});
    ASSERT_TRUE(single.has_value());
    EXPECT_EQ(single->total_tuples, 2U);
    const auto all = verify_combination(array, *spec, std::vector<std::size_t>{0, 1, 2});
    ASSERT_TRUE(all.has_value());
    EXPECT_EQ(all->total_tuples, 8U);
    EXPECT_EQ(all->missing.size(), 4U); // 4 rows can cover at most 4 of 8 triples
}

TEST(VerifyCombination, RejectsAnInvalidCombination) {
    auto spec = Spec::create(2, {2, 2, 2});
    ASSERT_TRUE(spec.has_value());
    const auto array = make_fully_covered_array();
    const std::vector<std::vector<std::size_t>> invalid{
        {},     // empty
        {0, 3}, // out of range
        {1, 0}, // not increasing
        {1, 1}, // duplicate
    };
    for (const auto& columns : invalid) {
        const auto result = verify_combination(array, *spec, columns);
        ASSERT_FALSE(result.has_value()) << std::format("{}", columns);
        EXPECT_EQ(result.error().code, ErrorCode::invalid_combination);
        EXPECT_FALSE(result.error().message.empty());
    }
}

TEST(VerifyCombination, AgreesWithIndexOnEveryCombinationOfRandomInstances) {
    std::mt19937_64 rng(31415926);
    for (int iteration = 0; iteration < 200; ++iteration) {
        auto instance = make_random_instance(rng);
        const auto index = verify_index(instance.array, instance.spec).value();
        VerificationResult combined{.total_tuples = 0, .missing = {}};
        for_each_combination(
            instance.array.columns(), instance.spec.strength(),
            [&](std::span<const std::size_t> columns) -> void {
                auto result = verify_combination(instance.array, instance.spec, columns);
                ASSERT_TRUE(result.has_value());
                combined.total_tuples += result->total_tuples;
                std::ranges::move(result->missing, std::back_inserter(combined.missing));
            }
        );
        expect_same_result(index, combined);
    }
}

namespace {

// Runs every verifier on a one-row array of zeros with these levels.
auto expect_all_too_large(unsigned strength, const std::vector<std::uint8_t>& levels) -> void {
    const auto spec = Spec::create(strength, levels);
    ASSERT_TRUE(spec.has_value());
    const CoveringArray array(1, levels.size());
    const auto expect_too_large = [](const auto& result) -> void {
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ErrorCode::too_large_to_verify);
    };
    expect_too_large(verify_reference(array, *spec));
    expect_too_large(verify_index(array, *spec));
    expect_too_large(verify_index_parallel(array, *spec, 4));
    expect_too_large(verify_fast(array, *spec));
    expect_too_large(verify_fast_parallel(array, *spec, 4));
}

} // namespace

TEST(VerifyLimits, TooManyColumnCombinationsIsAnError) {
    expect_all_too_large(6, std::vector<std::uint8_t>(10'000, 2)); // C(10000, 6) ~ 1.4e21
}

// 2^64 tuples used to wrap to 0, so this one row was "fully covering".
TEST(VerifyLimits, TooManyTuplesPerCombinationIsAnError) {
    expect_all_too_large(64, std::vector<std::uint8_t>(64, 2));
}

TEST(VerifyLimits, OneCombinationTooLargeAmongMixedLevelsIsAnError) {
    std::vector<std::uint8_t> levels(20, 2);
    for (const std::size_t column : {1U, 4U, 7U, 9U, 11U, 13U, 16U, 19U}) {
        levels[column] = 255; // only choosing all eight exceeds 2^63
    }
    expect_all_too_large(8, levels);
}

// C(10000, 5) ~ 8.3e17 combinations fit, and so do 25^5 tuples each, but not
// all of them together. Only the verifiers that count every tuple need that.
TEST(VerifyLimits, FastVerifierOnlyNeedsTheCombinationCountToFit) {
    const std::size_t columns = 10'000;
    const auto spec = Spec::create(5, std::vector<std::uint8_t>(columns, 25));
    ASSERT_TRUE(spec.has_value());
    const CoveringArray array(1, columns);

    const auto index = verify_index(array, *spec);
    ASSERT_FALSE(index.has_value());
    EXPECT_EQ(index.error().code, ErrorCode::too_large_to_verify);
    const auto reference = verify_reference(array, *spec);
    ASSERT_FALSE(reference.has_value());
    EXPECT_EQ(reference.error().code, ErrorCode::too_large_to_verify);

    for (const unsigned threads : {1U, 4U}) {
        const auto fast = verify_fast_parallel(array, *spec, threads);
        ASSERT_TRUE(fast.has_value());
        EXPECT_FALSE(fast->is_covering());
    }
}

TEST(VerifyLimits, CombinationWithTooManyTuplesIsAnError) {
    const auto spec = Spec::create(2, std::vector<std::uint8_t>(64, 2));
    ASSERT_TRUE(spec.has_value());
    std::vector<std::size_t> columns(64);
    std::ranges::iota(columns, std::size_t{0});
    const auto result = verify_combination(CoveringArray(1, 64), *spec, columns);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ErrorCode::too_large_to_verify);
}

} // namespace covarray
