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
