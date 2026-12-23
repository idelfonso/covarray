find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

add_executable(
    covarray_tests
    binary_format_test.cpp
    combinatorics_test.cpp
    covering_array_test.cpp
    csv_format_test.cpp
    error_test.cpp
    json_format_test.cpp
    log_test.cpp
    spec_test.cpp
    task_test.cpp
    text_format_test.cpp
    thread_pool_test.cpp
    verify_report_test.cpp
    verify_test.cpp
    version_test.cpp
)
target_link_libraries(
    covarray_tests
    PRIVATE
        covarray::covarray
        covarray_warnings
        GTest::gtest
        GTest::gtest_main
)

gtest_discover_tests(covarray_tests)

if(COVARRAY_WITH_SPDLOG)
    add_executable(covarray_spdlog_tests spdlog_sink_test.cpp)
    target_link_libraries(
        covarray_spdlog_tests
        PRIVATE covarray::spdlog_sink covarray_warnings GTest::gtest GTest::gtest_main
    )
    gtest_discover_tests(covarray_spdlog_tests)
endif()

# The GDB pretty printers (tools/gdb/), checked by running gdb on a small
# program. Skipped without gdb, in sanitizer builds, where the runtime's
# own setup can get in the way of running under ptrace, and with MSVC,
# whose PDB debug info gdb can't read (Windows CI runners do have a gdb).
find_program(COVARRAY_GDB gdb)
if(COVARRAY_GDB AND NOT MSVC AND NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize")
    add_executable(covarray_gdb_print_target gdb/print_target.cpp)
    target_link_libraries(covarray_gdb_print_target PRIVATE covarray::covarray covarray_warnings)
    # Debug info even in Release, so gdb can see the arguments' types.
    target_compile_options(covarray_gdb_print_target PRIVATE -g -O0)
    add_test(
        NAME GdbPrinters.PrintCoveringArrayAndSpec
        COMMAND
            ${CMAKE_COMMAND}
                -DGDB=${COVARRAY_GDB}
                -DTARGET=$<TARGET_FILE:covarray_gdb_print_target>
                -DPRINTERS=${PROJECT_SOURCE_DIR}/tools/gdb/covarray_printers.py
                -P ${CMAKE_CURRENT_SOURCE_DIR}/gdb/print_test.cmake
    )
endif()
