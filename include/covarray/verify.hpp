#pragma once

#include "covarray/covering_array.hpp"
#include "covarray/error.hpp"
#include "covarray/spec.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace covarray {

/// One t-tuple of values over one t-subset of columns that no row of the
/// array covers. `columns` is strictly increasing (matches
/// `for_each_combination`'s order); `values[i]` is the missing value for
/// `columns[i]`.
struct MissingTuple {
    std::vector<std::size_t> columns;
    std::vector<std::uint8_t> values;
};

/// The result of checking an array against `spec.strength()`-way coverage:
/// every t-subset of columns, crossed with every value tuple those
/// columns' levels allow, is either covered by some row or listed in
/// `missing`.
struct VerificationResult {
    std::uint64_t total_tuples;
    std::vector<MissingTuple> missing;

    [[nodiscard]] auto covered_tuples() const noexcept -> std::uint64_t {
        return total_tuples - missing.size();
    }

    [[nodiscard]] auto coverage_percent() const noexcept -> double {
        if (total_tuples == 0) {
            return 100.0;
        }
        return 100.0 * static_cast<double>(covered_tuples()) / static_cast<double>(total_tuples);
    }
};

// Every verifier returns an `Error` (`ErrorCode::too_large_to_verify`)
// rather than a wrong answer when a count it depends on is more than 2^63:
// the t-subsets of columns, the value tuples of one t-subset, or, for the
// ones that report `total_tuples`, the value tuples of all of them.

/// Deliberately naive: for every t-subset of `array`'s columns and every
/// value tuple those columns' levels allow, linearly scans every row for a
/// literal match. No indexing, no cleverness — slow, but obviously
/// correct, so it's the differential-testing ground truth for
/// `verify_index`. Precondition (asserted, not an `Error`: this is a
/// caller bug, not untrusted input per ADR-003): `array.columns() ==
/// spec.columns()`.
[[nodiscard]] auto verify_reference(const CoveringArray& array, const Spec& spec)
    -> std::expected<VerificationResult, Error>;

/// Lists every missing tuple, in the same order as `verify_reference`. Each
/// t-subset is checked with whichever of two kernels is expected to be
/// cheaper for it (shared with `verify_fast` and the parallel verifiers):
///
/// - Rows: one pass over the rows marks each row's projected value tuple
///   (via `rank_tuple`) as covered in a bitset sized to the subset's
///   levels' product; every unmarked index is missing. Cost ~ N*t per
///   subset. Wins when each tuple appears in only a few rows (large v^t,
///   e.g. orthogonal arrays).
/// - Bitsets: one bitset over the rows per (column, value), built once per
///   call; a tuple is covered when the AND of its columns' bitsets is
///   non-zero. The ANDs over a subset's first t-1 columns are cached and
///   reused by the following subsets that share those columns, so a
///   subset costs ~ v^t short bitset tests. Wins when tuples appear in
///   many rows (small v^t, e.g. binary arrays; bench/README.md has
///   the measured speedups).
///
/// `verify_index_parallel` splits the work across threads. Same
/// precondition as `verify_reference`.
[[nodiscard]] auto verify_index(const CoveringArray& array, const Spec& spec)
    -> std::expected<VerificationResult, Error>;

/// The outcome of `verify_fast`: whether the array is `spec.strength()`-way
/// covering, and, if not, one concrete counterexample.
struct FastVerificationResult {
    [[nodiscard]] auto is_covering() const noexcept -> bool {
        return !first_missing.has_value();
    }

    std::optional<MissingTuple> first_missing;
};

/// A fail-fast covering check: two independent early exits, both exploiting
/// that most covering arrays genuinely are covering, so the expected cost of
/// a pass/fail question is far below enumerating every missing tuple.
///
/// - Across t-subsets: stops enumerating columns entirely at the first
///   t-subset found to have any missing tuple — later subsets are never
///   examined, since the answer ("not covering") is already known.
/// - Within one t-subset: the row kernel (see `verify_index`) stops
///   scanning rows as soon as every one of that subset's v^t tuples has
///   been marked covered — later rows can't add anything, since there's
///   nothing left to cover; the bitset kernel stops at the subset's first
///   uncovered tuple.
///
/// Reports only the first missing tuple found, not every one — this is a
/// yes/no check, not an enumeration (`verify_reference`/`verify_index`
/// remain the way to list every gap). Same precondition as
/// `verify_reference`.
///
/// Reports the first failing subset's lowest-index missing tuple, with
/// either kernel.
///
/// Measured before the bitset kernel existed (full-factorial CA(3^10; 10,
/// 3), a one-off `chrono` comparison; bench/ has the current numbers): on a
/// covering instance,
/// `verify_fast` beat `verify_index` by ~4x purely from the inner
/// optimization (`verify_index` always takes one full N-row pass per
/// subset; `verify_fast` only takes one when that subset never reaches full
/// coverage). When the very first t-subset `for_each_combination` would
/// visit was made non-covering, the outer optimization added another ~35x
/// on top (~150x total vs `verify_index`) by never visiting the other 119
/// subsets. When instead the *last* t-subset was the non-covering one, the
/// outer optimization earned nothing (every other subset still had to be
/// checked), so the result fell back to roughly the inner-only ~4x.
/// `verify_reference` turned out faster than `verify_index` on this
/// instance too, for an unrelated reason: its own per-tuple scan already
/// exits on the first matching row, so it never pays for the unconditional
/// full pass `verify_index` always takes.
[[nodiscard]] auto verify_fast(const CoveringArray& array, const Spec& spec)
    -> std::expected<FastVerificationResult, Error>;

// Parallel verifiers.
//
// Both split the C(k, t) t-subsets, addressed by lexicographic rank
// (`rank_combination`), into contiguous chunks (several per thread, so
// cheap and expensive chunks even out) that worker threads on a private
// `ThreadPool` claim until none are left. Same precondition as
// `verify_reference`.
//
// `threads` is the number of workers. `0` means automatic: one per
// hardware thread (`std::thread::hardware_concurrency()`), but fewer for
// small arrays, where starting threads would cost more than the work they
// share -- down to none at all (the sequential verifier runs on the
// calling thread). An explicit count is used as given, except that no
// more workers are started than there are chunks, and `1` runs the
// sequential verifier.

/// `verify_fast` across threads, for the fastest possible yes/no answer.
/// Keeps `verify_fast`'s inner early exit (a subset's row scan stops once
/// every tuple is covered), and replaces the outer one with: every worker
/// stops as soon as any worker finds a subset with a missing tuple.
///
/// So `is_covering()` always agrees with `verify_fast`, but on a
/// non-covering array the reported tuple may differ from `verify_fast`'s
/// and from one run to the next: it is whichever failing subset some
/// worker reached first, together with that subset's lowest-index missing
/// tuple. It is always a genuinely missing tuple; `verify_combination` on
/// its `columns` confirms that independently.
[[nodiscard]] auto
verify_fast_parallel(const CoveringArray& array, const Spec& spec, unsigned threads = 0)
    -> std::expected<FastVerificationResult, Error>;

/// `verify_index` across threads. Each chunk collects its own missing
/// tuples, and chunks are merged in rank order, so the result is exactly
/// `verify_index`'s, including the order of `missing`, for any thread count
/// and scheduling.
[[nodiscard]] auto
verify_index_parallel(const CoveringArray& array, const Spec& spec, unsigned threads = 0)
    -> std::expected<VerificationResult, Error>;

/// Checks one given combination of columns on its own: every value tuple
/// those columns' levels allow is either covered by some row of `array` or
/// listed in `missing`, in increasing tuple-index order, and
/// `total_tuples` is the number of such tuples. A wildcard cell never
/// covers anything, as in the other verifiers.
///
/// Meant as an independent second check of a reported failure (e.g. the
/// `columns` of `verify_fast_parallel`'s `first_missing`, which must come
/// back with that tuple in `missing`), and for inspecting one combination
/// without verifying the whole array. It deliberately doesn't share the
/// other verifiers' per-subset kernel, so a bug there can't hide itself
/// here. Usually `columns.size() == spec.strength()`, but any size from 1
/// to `spec.columns()` is accepted.
///
/// `columns` comes from the caller (e.g. Python), so it is validated and
/// reported as an `Error` (`ErrorCode::invalid_combination`) when empty,
/// not strictly increasing, or naming a column `>= array.columns()`. Too many
/// value tuples is `ErrorCode::too_large_to_verify`, as for the others.
/// Precondition (asserted, as for the other verifiers): `array.columns() ==
/// spec.columns()`.
[[nodiscard]] auto verify_combination(
    const CoveringArray& array, const Spec& spec, std::span<const std::size_t> columns
) -> std::expected<VerificationResult, Error>;

} // namespace covarray
