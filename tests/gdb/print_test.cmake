# Runs gdb on tests/gdb/print_target.cpp's program with the covarray
# pretty printers loaded, and checks what `print` shows. Run by CTest:
#   cmake -DGDB=... -DTARGET=... -DPRINTERS=... -P print_test.cmake
execute_process(
    COMMAND ${GDB} -nx -batch
        -ex "set debuginfod enabled off"
        -ex "set width 0"
        -ex "source ${PRINTERS}"
        -ex "break inspect"
        -ex "run"
        -ex "print array"
        -ex "print spec"
        -ex "set covarray-max-rows 0"
        -ex "print array"
        ${TARGET}
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
    RESULT_VARIABLE result
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "gdb failed (${result}):\n${output}\n${errors}")
endif()

set(expected
    [=[CoveringArray\(N=12, k=3\) = {\[0\] = 0 0 0, \[1\] = 1 0 0,]=]
    [=[\[9\] = 1 0 0, \.\.\. = 2 more rows \(set covarray-max-rows 0\)}]=]
    [=[Spec\(t=2, k=3, levels=3\^1 2\^2\)]=]
    [=[\[10\] = 0 1 0, \[11\] = 1 1 0}]=]
)
foreach(pattern IN LISTS expected)
    if(NOT output MATCHES "${pattern}")
        message(FATAL_ERROR "gdb output doesn't match '${pattern}':\n${output}\n${errors}")
    endif()
endforeach()
