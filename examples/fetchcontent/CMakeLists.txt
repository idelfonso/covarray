# Builds covarray from source as part of this project, with FetchContent.
#
# covarray's own dependencies still come from find_package: covarray
# needs nlohmann_json (privately, for the JSON format), so configure with
# a toolchain that provides it, e.g. vcpkg:
#
#   cmake -S examples/fetchcontent -B build/example-fetchcontent \
#       -DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake \
#       -DVCPKG_MANIFEST_DIR=$PWD
#
# By default this fetches the `main` branch from GitHub; a real project
# should pin GIT_TAG to a release tag. COVARRAY_SOURCE_DIR points it at a
# local checkout instead (CI uses that to build the commit under test).
cmake_minimum_required(VERSION 3.28)
project(covarray_fetchcontent_example LANGUAGES CXX)

include(FetchContent)
set(COVARRAY_SOURCE_DIR "" CACHE PATH "Use this covarray checkout instead of fetching one")
if(COVARRAY_SOURCE_DIR)
    FetchContent_Declare(covarray SOURCE_DIR ${COVARRAY_SOURCE_DIR})
else()
    FetchContent_Declare(
        covarray
        GIT_REPOSITORY https://github.com/idelfonso/covarray.git
        GIT_TAG main
    )
endif()
# covarray isn't the top-level project here, so its tests, CLI and
# install rules are off by default.
FetchContent_MakeAvailable(covarray)

add_executable(covarray_example ../main.cpp)
target_link_libraries(covarray_example PRIVATE covarray::covarray)
