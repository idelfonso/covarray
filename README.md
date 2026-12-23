# covarray

[![CI](https://github.com/idelfonso/covarray/actions/workflows/ci.yml/badge.svg)](https://github.com/idelfonso/covarray/actions/workflows/ci.yml)

**covarray** is a library for constructing, verifying and working with
[covering arrays](https://math.nist.gov/coveringarrays/coveringarray.html), the combinatorial
designs behind pairwise and t-way software testing. It is a modern C++23 library
with a command-line tool; a Python package and a network API are planned.

> **Status: early development.** Verifying covering arrays works, from the CLI and
> from C++ (see [Known limitations](#known-limitations)). Constructing them, the
> Python package and the rest of the [roadmap](#roadmap) are still to come, and the
> API may change between minor versions before 1.0.

## Goals

- **Verify** covering arrays fast: count and list missing t-tuples, report coverage.
- **Construct** covering arrays with algebraic methods (orthogonal arrays over
  finite fields, CPHF-based constructions), greedy methods (IPOG) and
  metaheuristics (simulated annealing).
- **Generate test plans** from named parameters, values and constraints.
- **Use it from anywhere:** a C++ library, a Python package (`pip install covarray`),
  a CLI and a service API.
- **Engineer it properly:** tests, sanitizers, static analysis and measured
  performance from day one.

## Usage

Each [release](https://github.com/idelfonso/covarray/releases) has CLI binaries for
Linux (x86-64, glibc 2.38 or newer), macOS 14 or newer (Arm) and Windows (x86-64).
To build it yourself instead:

```bash
cmake --preset release
cmake --build --preset release --target covarray_cli
```

This produces `build/release/apps/cli/covarray`.

`covarray verify` checks a covering array file against its own declared
strength, or an override. By default it runs a fail-fast check that stops
as soon as any thread finds a missing tuple and reports that one (on a
non-covering array, which one can vary between runs and thread counts);
`--index` or `--reference` enumerate every missing tuple and report
coverage % instead:

```bash
covarray verify data/ipogf/t3_v2_k6_N14.txt
covarray verify data/ipogf/t3_v2_k6_N14.txt -t 2            # check against a different strength
covarray verify data/ipogf/t3_v2_k6_N14.txt --index         # list every missing tuple, coverage %
covarray verify data/ipogf/t3_v2_k6_N14.txt --reference     # same, via the naive reference verifier
covarray verify data/ipogf/t3_v2_k6_N14.txt -o missing.txt  # write every missing tuple to a file
covarray verify data/ipogf/t3_v2_k6_N14.txt -j 4            # use 4 worker threads
```

`--fast` and `--index` run in parallel by default, on every hardware thread
(fewer for small arrays, where starting threads costs more than it saves).
`--index` gives the same output as a single-threaded run (`-j 1`); `--fast`
gives the same verdict. `-j` is capped at the hardware thread count, and
`--reference` is always single-threaded.

`covarray info` prints a file's N, k, t and levels:

```bash
covarray info data/ipogf/t3_v2_k6_N14.txt
```

Supported file formats are `.txt`, `.csv`, `.json` and `.bin`, dispatched
by extension (see `docs/design/ca-file-format.md` for the text format).
Exit codes: `0` fully covering, `1` not covering, `2` usage error or an
array too large to verify, `3` file/parse error. Run
`covarray <subcommand> --help` for the full option list, and
`covarray --version` for the version.

Both subcommands accept `--log-level LEVEL` (`trace`, `debug`, `info`,
`warn`, `error` or `off`, the default) to log to stderr, e.g. each
verification's thread count, kernel and timing at `debug`. The library
itself logs nothing unless a program installs a sink; see
[docs/design/logging.md](docs/design/logging.md).

The `data/` directory holds sample covering arrays from NIST's IPOG-F
results (`data/ipogf/`) and Colbourn's tables of best-known covering array
sizes for t=2..6 and v=2..25 (`data/colbourn_tables/`); see
[data/README.md](data/README.md).

## Using the library

Install covarray (a static library, its headers, the CLI and a CMake
package) to a prefix:

```bash
cmake --preset release
cmake --build --preset release
cmake --install build/release --prefix ~/.local
```

Then, from CMake (add the prefix to `CMAKE_PREFIX_PATH` if it isn't a
default one):

```cmake
find_package(covarray 0.1 REQUIRED)
target_link_libraries(my_app PRIVATE covarray::covarray)
```

Builds with `COVARRAY_WITH_SPDLOG=ON` also install `covarray::spdlog_sink`
(see [docs/design/logging.md](docs/design/logging.md)). Without CMake, use
pkg-config: `pkg-config --cflags --libs covarray` (compile with
`-std=c++23`). To build covarray as part of your own project instead,
use FetchContent; covarray's own dependency, nlohmann_json, still has to
come from `find_package` (vcpkg, say).

[examples/](examples/) has a small program built all three ways; CI
builds each against the commit under test.

## Known limitations

- **Verification only.** covarray can't construct arrays yet, and `verify`
  ignores a `Spec`'s forbidden tuples and seed rows.
- **Verification is exhaustive,** so its time grows with the number of column
  combinations, C(k, t). [data/README.md](data/README.md) has timings: about 4 s
  for 2,000 binary columns at t=3, but 112 s for 909 columns at t=4.
- **Very large problems are refused:** more than 2^63 column combinations or value
  tuples is an error. Below that, a strength with a huge number of value tuples
  per combination (40 binary columns at t=40, say) can still run out of memory.
- **At most 255 values per column,** since a cell is one byte.
- **Recent toolchains only.** CI builds with GCC 16, Clang 23, and the latest MSVC
  and AppleClang on GitHub's runners; older compilers may lack the C++23 features
  covarray uses. The fastest verification kernel needs an x86-64 CPU with AVX2 and
  GCC or Clang; elsewhere a slower portable one is used.

## Roadmap

| Phase | Target release | Focus |
| --- | --- | --- |
| P0 | Nov 2026 | Repository, build system, CI |
| P1 | v0.1.0 (Dec 2026) | Core types, file formats, parallel verification, CLI |
| P2 | v0.2.0 (Jan 2027) | Python package with wheels on PyPI |
| P3 | v0.3.0 (Jan 2027) | Algebraic constructions, IPOG, bounds |
| P4 | v0.4.0 (Jan 2027) | Public API and test-plan generation |
| P5 | v0.5.0 (Feb 2027) | LLM test-plan assistant and MCP server |
| P6 | v0.6.0 (Feb 2027) | Simulated annealing and performance work |
| P7 | v0.7.0 (Mar 2027) | gRPC and REST services, cloud deployment |
| P8 | v0.8.0 (Mar 2027) | ML-based method selection |
| P9 | v1.0.0 (Mar 2027) | Stable API, packaging, documentation |

Progress is tracked in the [project board](https://github.com/idelfonso/covarray/projects)
and the [milestones](https://github.com/idelfonso/covarray/milestones).

## Development

The project is developed in a VS Code dev container (see `.devcontainer/`), which
provides GCC 16, Clang 23, CMake, Ninja and the rest of the toolchain. Build and
test instructions are in [CONTRIBUTING.md](CONTRIBUTING.md), and changes are listed in
the [changelog](CHANGELOG.md).

## Documentation

The docs site (a quickstart, the API reference generated from the
headers, and the pages below) builds with Doxygen and Sphinx; it needs
Doxygen and [uv](https://docs.astral.sh/uv/), which fetches the pinned
Sphinx packages:

```bash
cmake --preset dev -DCOVARRAY_BUILD_DOCS=ON
cmake --build --preset dev --target docs   # -> build/dev/docs/html/index.html
```

To debug covarray with gdb, load the pretty printers in
[tools/gdb/](tools/gdb/README.md), which print a `CoveringArray`'s rows
and a `Spec`'s levels.

Architecture decisions and file-format specs live under `docs/`:

- [ADR-001: Monorepo](docs/adr/0001-monorepo.md) — why the C++ core, Python
  bindings, CLI, and future services all live in this one repository.
- [ADR-002: Toolchain and dependency policy](docs/adr/0002-toolchain-and-dependency-policy.md) —
  compilers, build system, and how a new C++ dependency gets added.
- [ADR-003: Errors as values](docs/adr/0003-errors-as-values.md) — why
  functions that can fail on their input return an error instead of throwing.
- [Core types](docs/design/core-types.md) — `Error`, `Spec`, and
  `CoveringArray`'s storage layout and ownership rules.
- [Logging](docs/design/logging.md) — the log sink interface, what logging
  costs when off, and the CLI and spdlog sinks.
- [Covering array text file format](docs/design/ca-file-format.md) — the
  `.txt` grammar, comments, and wildcard conventions.
- [Covering array binary file format](docs/design/ca-binary-format.md) —
  the versioned `.bin` layout.
- [Performance](docs/performance.md) — how to profile the verifier with
  `perf` and flame graphs, and what the first profile found.
- [Benchmarks](bench/README.md) — the verifier benchmark suite, how to run
  it (`bench` preset), and recorded results.

## Contributing

The project is not ready for outside contributions yet. Questions and ideas are
welcome in [Discussions](https://github.com/idelfonso/covarray/discussions).

## License

Licensed under the [Apache License 2.0](LICENSE).
