# Changelog

All notable changes to covarray are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow
[Semantic Versioning](https://semver.org/spec/v2.0.0.html): before 1.0, a minor
release may break the API.

## [0.1.0] - 2026-12-23

The first release: a C++23 library and a command-line tool for verifying
covering arrays.

### Added

- **Core types:** `CoveringArray` (row-major storage with `std::mdspan` views)
  and `Spec` (strength, per-column levels, forbidden tuples and seed rows).
  Functions that can fail on their input return `std::expected`.
- **Verification:** `verify_fast` stops at the first missing tuple,
  `verify_index` lists every one, and `verify_fast_parallel` and
  `verify_index_parallel` spread the work over threads. `verify_reference` is a
  simple implementation to test the others against, and `verify_combination`
  checks one set of columns. An array too large to verify is an error.
- **File formats:** readers and writers for text, CSV, JSON and a versioned
  binary format.
- **Command-line tool:** `covarray verify` and `covarray info`, with binaries for
  Linux (x86-64), macOS (Arm) and Windows (x86-64).
- **Combinatorics:** ranking, unranking and iterating over combinations, and
  binomial coefficients with overflow detection.
- **Logging:** a log sink interface that is silent by default, with an optional
  spdlog adapter.
- **Packaging:** a CMake package (`find_package(covarray)`), a pkg-config file and
  FetchContent support.
- **Tooling:** GDB pretty printers, a benchmark suite and libFuzzer targets for
  every file format.

[0.1.0]: https://github.com/idelfonso/covarray/releases/tag/v0.1.0
