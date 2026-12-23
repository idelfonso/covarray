# -fsanitize=fuzzer is scoped to these targets alone, not the whole build
# (see the `fuzz` preset): libFuzzer supplies its own main(), which would
# collide with every other executable's if applied globally.
foreach(format IN ITEMS text_format csv_format json_format binary_format)
    add_executable(covarray_fuzz_${format} ${format}_fuzzer.cpp)
    target_compile_options(covarray_fuzz_${format} PRIVATE -fsanitize=fuzzer)
    target_link_options(covarray_fuzz_${format} PRIVATE -fsanitize=fuzzer)
    target_link_libraries(covarray_fuzz_${format} PRIVATE covarray::covarray)
endforeach()
