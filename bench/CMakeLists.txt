find_package(benchmark CONFIG REQUIRED)

add_executable(covarray_bench verify_bench.cpp)
target_link_libraries(
    covarray_bench
    PRIVATE covarray::covarray covarray_warnings benchmark::benchmark
)
# The fixed instances are read from the source tree at run time, so the
# benchmark binary can be run from any working directory.
target_compile_definitions(
    covarray_bench
    PRIVATE COVARRAY_BENCH_DATA_DIR="${PROJECT_SOURCE_DIR}/data/ipogf"
)
