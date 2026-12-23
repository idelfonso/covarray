cmake_minimum_required(VERSION 3.28)

project(
    covarray
    VERSION 0.1.0
    DESCRIPTION "C++23 and Python covering array library"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# This project doesn't use C++20 modules; disable Ninja's module dependency
# scanning so compile_commands.json stays a plain compile command instead of
# referencing a .modmap response file that only exists after a real build
# (clang-tidy configures but never builds, so that file is never there).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()

option(COVARRAY_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

add_library(covarray_warnings INTERFACE)
target_compile_options(
    covarray_warnings
    INTERFACE
        $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:
            -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion
            -Wshadow -Wold-style-cast -Wnull-dereference
            $<$<BOOL:${COVARRAY_WARNINGS_AS_ERRORS}>:-Werror>
        >
        $<$<CXX_COMPILER_ID:MSVC>:
            /W4 /permissive-
            $<$<BOOL:${COVARRAY_WARNINGS_AS_ERRORS}>:/WX>
        >
)

find_package(nlohmann_json CONFIG REQUIRED)
find_package(Threads REQUIRED)

add_library(
    covarray
    src/covarray.cpp
    src/log.cpp
    src/spec.cpp
    src/format_support.cpp
    src/text_format.cpp
    src/csv_format.cpp
    src/json_format.cpp
    src/binary_format.cpp
    src/verify.cpp
    src/verify_report.cpp
    src/thread_pool.cpp
)
add_library(covarray::covarray ALIAS covarray)

# The version header is generated from `project(VERSION ...)` above, so
# the version is written down in exactly one place. It goes into the build
# tree, never the source tree, under the same `covarray/` prefix as the
# hand-written headers.
configure_file(
    cmake/version.hpp.in
    ${PROJECT_BINARY_DIR}/include/covarray/version.hpp
    @ONLY
)

# Log calls below this level compile to nothing (covarray/log.hpp).
set(COVARRAY_LOG_LEVELS trace debug info warn error off)
set(COVARRAY_LOG_MIN_LEVEL trace CACHE STRING "Lowest log level compiled in (${COVARRAY_LOG_LEVELS})")
set_property(CACHE COVARRAY_LOG_MIN_LEVEL PROPERTY STRINGS ${COVARRAY_LOG_LEVELS})
list(FIND COVARRAY_LOG_LEVELS "${COVARRAY_LOG_MIN_LEVEL}" COVARRAY_LOG_MIN_LEVEL_VALUE)
if(COVARRAY_LOG_MIN_LEVEL_VALUE EQUAL -1)
    list(JOIN COVARRAY_LOG_LEVELS ", " covarray_log_levels_text)
    message(FATAL_ERROR
        "COVARRAY_LOG_MIN_LEVEL must be one of ${covarray_log_levels_text} "
        "(got '${COVARRAY_LOG_MIN_LEVEL}')")
endif()
configure_file(
    cmake/log_config.hpp.in
    ${PROJECT_BINARY_DIR}/include/covarray/log_config.hpp
    @ONLY
)

# The public headers, hand-written and generated, as one file set: it
# gives the build tree's include paths here and the installed layout in
# `install(TARGETS ... FILE_SET HEADERS)` below, from one declaration.
file(GLOB_RECURSE covarray_public_headers CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/include/covarray/*.hpp)
target_sources(
    covarray
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/include ${PROJECT_BINARY_DIR}/include
        FILES
            ${covarray_public_headers}
            ${PROJECT_BINARY_DIR}/include/covarray/version.hpp
            ${PROJECT_BINARY_DIR}/include/covarray/log_config.hpp
)
target_compile_features(covarray PUBLIC cxx_std_23)
# nlohmann_json is an implementation detail of json_format.cpp, never
# named in a public header, so it stays PRIVATE: consumers of
# covarray::covarray don't need it on their own include path. Both
# PRIVATE links are wrapped in BUILD_INTERFACE: a static library's
# PRIVATE dependencies otherwise still end up in the exported target (as
# link-only dependencies), and installed consumers would need them too.
target_link_libraries(
    covarray
    PRIVATE
        $<BUILD_INTERFACE:covarray_warnings>
        $<BUILD_INTERFACE:nlohmann_json::nlohmann_json>
)
# PUBLIC: thread_pool.hpp exposes std::jthread, so consumers need the
# platform's thread library at link time too.
target_link_libraries(covarray PUBLIC Threads::Threads)

# The spdlog adapter (covarray/spdlog_sink.hpp) is header-only, so the
# library itself never links spdlog; this option only adds the
# covarray::spdlog_sink target, which does, and its tests. The vcpkg
# `spdlog` feature installs spdlog.
option(COVARRAY_WITH_SPDLOG "Build the spdlog log-sink adapter target and its tests" OFF)
if(COVARRAY_WITH_SPDLOG)
    find_package(spdlog CONFIG REQUIRED)
    add_library(covarray_spdlog_sink INTERFACE)
    add_library(covarray::spdlog_sink ALIAS covarray_spdlog_sink)
    target_link_libraries(covarray_spdlog_sink INTERFACE covarray::covarray spdlog::spdlog)
    set_target_properties(covarray_spdlog_sink PROPERTIES EXPORT_NAME spdlog_sink)
endif()

option(COVARRAY_BUILD_TESTS "Build tests" ${PROJECT_IS_TOP_LEVEL})
if(COVARRAY_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

option(COVARRAY_BUILD_CLI "Build the covarray command-line tool" ${PROJECT_IS_TOP_LEVEL})
if(COVARRAY_BUILD_CLI)
    add_subdirectory(apps/cli)
endif()

# Off by default: needs Doxygen and uv (docs/CMakeLists.txt).
option(COVARRAY_BUILD_DOCS "Add the `docs` target, which builds the docs site" OFF)
if(COVARRAY_BUILD_DOCS)
    add_subdirectory(docs)
endif()

option(COVARRAY_INSTALL "Generate install rules and the CMake package" ${PROJECT_IS_TOP_LEVEL})
if(COVARRAY_INSTALL)
    include(cmake/install.cmake)
endif()

# Off by default so ordinary builds never need Google Benchmark: the
# `bench` preset turns it on together with vcpkg's `bench` manifest
# feature, which is what installs the library.
option(COVARRAY_BUILD_BENCHMARKS "Build the Google Benchmark suite" OFF)
if(COVARRAY_BUILD_BENCHMARKS)
    add_subdirectory(bench)
endif()

# Off by default: a libFuzzer harness needs Clang and -fsanitize=fuzzer,
# which isn't a flag the other targets (gtest executables, the CLI) can
# share -- libFuzzer supplies its own main(), which collides with
# theirs. The `fuzz` preset builds only the library and this directory.
option(COVARRAY_BUILD_FUZZERS "Build libFuzzer harnesses (requires Clang)" OFF)
if(COVARRAY_BUILD_FUZZERS)
    add_subdirectory(fuzz)
endif()
