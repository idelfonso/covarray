#pragma once

#include <cstdint>

namespace covarray::cli {

// Which library verifier `covarray verify` runs.
//
// - `fast`: `verify_fast`/`verify_fast_parallel`, a yes/no check that
//   stops as soon as any missing tuple is found, and reports it. The default, since most arrays
//   people check are covering and the question is usually just "is it?".
// - `index`: `verify_index`, the full enumeration of every missing tuple
//   plus coverage %.
// - `reference`: `verify_reference`, the same full enumeration through the
//   naive, obviously-correct verifier, for cross-checking `index`.
enum class VerifyMethod : std::uint8_t { fast, index, reference };

} // namespace covarray::cli
