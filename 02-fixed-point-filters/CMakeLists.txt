cmake_minimum_required(VERSION 3.16)
project(fixed_point_filters C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ENABLE_SANITIZERS "Build host tests with ASan and UBSan" ON)

set(LIB_WARNINGS -Wall -Wextra -Wpedantic -Wconversion -Werror)
set(TEST_WARNINGS -Wall -Wextra -Wpedantic -Werror)

find_library(MATH_LIBRARY m)

add_library(dsp src/q15.c src/moving_average.c src/fir.c src/biquad.c)
target_include_directories(dsp PUBLIC include)
target_compile_options(dsp PRIVATE ${LIB_WARNINGS})
if(MATH_LIBRARY)
    target_link_libraries(dsp PUBLIC ${MATH_LIBRARY})
endif()

# Frequency-response measurement of the test-vector filters (host-only;
# results in docs/, see tools/plot_freq_response.py).
add_library(tone_sweep tools/tone_sweep.c tools/vector_filter.c)
target_include_directories(tone_sweep PUBLIC tools test)
target_link_libraries(tone_sweep PUBLIC dsp)
target_compile_options(tone_sweep PRIVATE ${LIB_WARNINGS})

add_executable(freq_response tools/freq_response.c)
target_link_libraries(freq_response PRIVATE tone_sweep)
target_compile_options(freq_response PRIVATE ${LIB_WARNINGS})

enable_testing()

set(TEST_NAMES q15 moving_average fir biquad vectors tone_sweep)
set(SANITIZED_TARGETS dsp tone_sweep freq_response)

foreach(name ${TEST_NAMES})
    add_executable(test_${name} test/test_${name}.c)
    target_compile_options(test_${name} PRIVATE ${TEST_WARNINGS})
    target_link_libraries(test_${name} PRIVATE dsp)
    add_test(NAME ${name} COMMAND test_${name})
    list(APPEND SANITIZED_TARGETS test_${name})
endforeach()

target_link_libraries(test_tone_sweep PRIVATE tone_sweep)

if(ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    foreach(tgt ${SANITIZED_TARGETS})
        target_compile_options(${tgt} PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
        target_link_options(${tgt} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()
