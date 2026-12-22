#pragma once

#include <optional>
#include <string>

#include "exit_code.hpp"
#include "verify_method.hpp"

namespace covarray::cli {

// What a command produced: an exit code and the human-readable text to
// print (stdout on `success`/`not_covering`, stderr otherwise). Kept as
// plain returned data rather than printing directly, so these are
// testable without capturing real stdout/stderr or spawning the built
// binary -- `main.cpp` is the only place that actually writes it out.
struct CommandResult {
    ExitCode code;
    std::string message;
};

// `verify`'s own options, independent of how they were parsed from argv.
struct VerifyOptions {
    // Overrides the file's own embedded strength rather than requiring it
    // to match -- e.g. checking whether a t=3 array also happens to
    // satisfy t=2.
    std::optional<unsigned> strength;
    // Which verifier to run (see `VerifyMethod`). Unset picks
    // `VerifyMethod::fast`, unless `missing_tuples_path` is set: writing
    // every missing tuple needs a full enumeration, so then it picks
    // `VerifyMethod::index`. An explicit `fast` together with
    // `missing_tuples_path` is a usage error.
    std::optional<VerifyMethod> method;
    // Worker threads for `fast` and `index`: 0 means automatic (one per
    // hardware thread, fewer for small arrays), 1 runs the sequential verifier with no thread pool
    // at all, and anything above the hardware thread count is capped to it (see
    // `effective_thread_count`).
    // `reference` ignores it and always runs single-threaded, staying the
    // simple ground truth the others are checked against.
    unsigned threads = 0;
    // When set, writes every missing tuple (`write_verification_report`)
    // to this path, in addition to the usual summary.
    std::optional<std::string> missing_tuples_path;
};

// The thread count `run_verify` actually uses for a requested `-j`:
// `requested` capped at `hardware_threads`, since the verifiers are
// CPU-bound and more threads than the hardware runs at once only add
// thread-start and scheduling cost (and an unbounded `-j` could try to
// start an absurd number of threads). 0 is passed through unchanged (it
// already means "automatic", which never exceeds the hardware threads), and so is everything when
// `hardware_threads` is 0, i.e. unknown. A parameter rather than a call
// to `std::thread::hardware_concurrency()`, so it's testable.
[[nodiscard]] auto effective_thread_count(unsigned requested, unsigned hardware_threads) noexcept
    -> unsigned;

// Reads `path` and verifies it per `options`. Reports coverage % and,
// when the array isn't fully covering, a summary of the first few
// missing tuples (or, with `VerifyMethod::fast`, just the first one found).
[[nodiscard]] auto run_verify(const std::string& path, const VerifyOptions& options)
    -> CommandResult;

// Reads `path` and reports its N, k, t, and levels.
[[nodiscard]] auto run_info(const std::string& path) -> CommandResult;

} // namespace covarray::cli
