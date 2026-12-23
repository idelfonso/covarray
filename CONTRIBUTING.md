# Contributing to covarray

covarray is in early development (see the [roadmap](README.md#roadmap)) and
isn't yet looking for outside contributions. The notes below are for the
maintainer and for anyone who wants to look under the hood in the meantime.
Questions and ideas are welcome in
[Discussions](https://github.com/idelfonso/covarray/discussions).

## Development environment

Open the repo in the provided [dev container](.devcontainer/) (VS Code
"Reopen in Container", or `devcontainer up`). It ships GCC 16, Clang 23,
CMake, Ninja, vcpkg, and `uv`, so there's no toolchain to install by hand.

## Building and testing

```sh
cmake --workflow --preset dev
```

Other presets: `release`, `asan-ubsan` (run this one before opening a PR —
CI requires it to pass), `coverage`, `fuzz` (see `fuzz/README.md`).
`scripts/coverage.sh` runs the `coverage` preset and prints line coverage; CI
requires at least 85%.

**Clang note:** if a preset resolves to Clang instead of GCC on your
machine, it needs `--gcc-toolchain=/usr/local` in its `CMAKE_CXX_FLAGS`/
`CMAKE_EXE_LINKER_FLAGS`. Without it, Clang falls back to Debian's older
system libstdc++, which is missing a working `<mdspan>`, and the build
fails with `'mdspan' file not found`. CI's `clang-23` job and the
`coverage`/`fuzz` presets already pass this flag; `asan-ubsan` currently
doesn't, since it doesn't pin a compiler — whether you hit this depends
on which compiler CMake's default search resolves to on your system.

## Before opening a PR

- Run `pre-commit run --all-files` (installed automatically by the dev
  container's `postCreateCommand`).
- Make sure `cmake --workflow --preset asan-ubsan` passes.
- CI also runs clang-tidy on everything but `bench/` and `fuzz/`, and any
  warning fails it. To run it on one file, after configuring the `dev` preset:
  `clang-tidy -p build/dev src/verify.cpp`.
- Keep PRs scoped to one change — `main` only takes squash merges.

## Commit messages

Short, imperative subject line. Explain *why* in the body when it isn't
obvious from the diff.

## Releasing

1. Set the version in `CMakeLists.txt` and `vcpkg.json`, and the release date in
   `CHANGELOG.md`.
2. The pull request runs `release.yml` as a dry run: it builds, packages and
   smoke-tests the CLI on every platform, without publishing.
3. After merging, tag the commit on `main` and push the tag
   (`git tag -a v0.1.0 -m "covarray 0.1.0" && git push origin v0.1.0`). The same
   workflow then publishes the GitHub Release.

## Architecture decisions

Non-obvious or hard-to-reverse technical decisions are recorded as ADRs
under `docs/adr/`. Propose new ones the same way: one file per decision,
with Status, Context, Decision, and Consequences sections.
