# Quickstart

## Build and install

covarray builds with CMake and gets its dependencies from vcpkg:

```bash
cmake --preset release
cmake --build --preset release
cmake --install build/release --prefix ~/.local
```

This installs the static library, its headers, the `covarray` command and
a CMake package.

## Check a covering array from the command line

```bash
covarray verify data/ipogf/t3_v2_k6_N14.txt         # fail-fast check
covarray verify data/ipogf/t3_v2_k6_N14.txt --index # every missing tuple, coverage %
covarray info data/ipogf/t3_v2_k6_N14.txt           # N, k, t and levels
```

The text format is described in [](design/ca-file-format.md).

## Use the library

In CMake:

```cmake
find_package(covarray 0.1 REQUIRED)
target_link_libraries(my_app PRIVATE covarray::covarray)
```

Then read an array and check it:

```cpp
#include <covarray/text_format.hpp>
#include <covarray/verify.hpp>

const auto parsed = covarray::read_text_format(text);
if (!parsed) {
    // parsed.error().message says what's wrong, and where
}
const auto result = covarray::verify_fast(parsed->array, parsed->spec);
if (!result) {
    // result.error(): the array is too large to verify
} else if (!result->is_covering()) {
    // result->first_missing: the columns and values of one uncovered tuple
}
```

`verify_index` lists every missing tuple instead, and the `_parallel`
variants spread the work over threads; see [the API reference](api.md).
The repository's `examples/` directory has this program built with
`find_package`, pkg-config and FetchContent.
