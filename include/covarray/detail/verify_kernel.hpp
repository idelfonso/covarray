#pragma once

// Internal: lets the tests and benchmarks force one per-subset kernel of
// the fast and index verifiers, so both kernels are exercised (and timed)
// on every instance rather than only where the automatic choice picks
// them. Not part of the supported API; use `verify_fast`,
// `verify_fast_parallel`, `verify_index` and `verify_index_parallel`.

#include "covarray/covering_array.hpp"
#include "covarray/error.hpp"
#include "covarray/spec.hpp"
#include "covarray/verify.hpp"

#include <cstdint>
#include <expected>

namespace covarray::detail {

// How one t-subset's coverage is checked.
enum class SubsetKernel : std::uint8_t {
    // Per subset, whichever of the two below is expected to be cheaper
    // (what the public verifiers use).
    automatic,
    // One pass over the rows, marking each row's projected tuple in a
    // bitset over the subset's tuples.
    rows,
    // One bitset over the rows per (column, value); a tuple is covered
    // when the AND of its columns' bitsets is non-zero. The ANDs of the
    // first t-1 columns are cached and reused by consecutive subsets that
    // share them. Each tuple's AND is tested 256 bits at a time with AVX2
    // when the CPU supports it (checked at run time).
    bitsets,
    // `bitsets` without AVX2, even when the CPU supports it: so the tests
    // exercise the portable path, and the benchmarks can measure what the
    // SIMD test is worth.
    bitsets_scalar,
};

// `threads` as for `verify_fast_parallel`: 0 = automatic, 1 = sequential
// (exactly `verify_fast`'s result).
[[nodiscard]] auto verify_fast_with(
    const CoveringArray& array, const Spec& spec, unsigned threads, SubsetKernel kernel
) -> std::expected<FastVerificationResult, Error>;

// `threads` as for `verify_index_parallel`; the result is `verify_index`'s
// for every kernel and thread count.
[[nodiscard]] auto verify_index_with(
    const CoveringArray& array, const Spec& spec, unsigned threads, SubsetKernel kernel
) -> std::expected<VerificationResult, Error>;

} // namespace covarray::detail
