# Replays a scripted session through the host demo and compares the full
# terminal output byte for byte with a reviewed transcript.
#
# Usage: cmake -DDEMO=<shell_demo> -DSCRIPT=<input> -DEXPECTED=<transcript>
#              -P run_demo_session.cmake

foreach(var DEMO SCRIPT EXPECTED)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is not set")
    endif()
endforeach()

execute_process(
    COMMAND "${DEMO}" "${SCRIPT}"
    OUTPUT_VARIABLE actual
    ERROR_VARIABLE errors
    RESULT_VARIABLE result)

if(NOT result EQUAL 0)
    message(FATAL_ERROR "shell_demo exited with ${result}\n${errors}")
endif()

file(READ "${EXPECTED}" expected)
if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "Transcript mismatch.\n--- expected ---\n${expected}\n--- actual ---\n${actual}")
endif()
message(STATUS "Transcript matches ${EXPECTED}")
