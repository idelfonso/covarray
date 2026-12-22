# Examples

`main.cpp` is a minimal covarray consumer: it reads a small covering array
and checks it. Each directory builds it a different way:

| Directory | How it finds covarray |
| --- | --- |
| [`find_package/`](find_package/) | The installed CMake package: `find_package(covarray)` |
| [`pkg_config/`](pkg_config/) | The installed `covarray.pc`, from a Makefile |
| [`fetchcontent/`](fetchcontent/) | Builds covarray from source with FetchContent |

The first two need covarray installed first:

```bash
cmake --preset release
cmake --build --preset release
cmake --install build/release --prefix /tmp/covarray-prefix

cmake -S examples/find_package -B build/example -DCMAKE_PREFIX_PATH=/tmp/covarray-prefix
cmake --build build/example && build/example/covarray_example

PKG_CONFIG_PATH=/tmp/covarray-prefix/lib/pkgconfig make -C examples/pkg_config
examples/pkg_config/covarray_example
```

FetchContent builds covarray along with the example, so covarray's own
dependency, nlohmann_json, has to be available (here through vcpkg, using
covarray's manifest):

```bash
cmake -S examples/fetchcontent -B build/example-fetchcontent \
    -DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake \
    -DVCPKG_MANIFEST_DIR=$PWD \
    -DCOVARRAY_SOURCE_DIR=$PWD    # omit to fetch from GitHub instead
cmake --build build/example-fetchcontent && build/example-fetchcontent/covarray_example
```

The CI `package` job runs all three against the commit under test.
