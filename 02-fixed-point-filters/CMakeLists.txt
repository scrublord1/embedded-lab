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

enable_testing()

set(TEST_NAMES q15 moving_average fir biquad vectors)
set(SANITIZED_TARGETS dsp)

foreach(name ${TEST_NAMES})
    add_executable(test_${name} test/test_${name}.c)
    target_compile_options(test_${name} PRIVATE ${TEST_WARNINGS})
    target_link_libraries(test_${name} PRIVATE dsp)
    add_test(NAME ${name} COMMAND test_${name})
    list(APPEND SANITIZED_TARGETS test_${name})
endforeach()

if(ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    foreach(tgt ${SANITIZED_TARGETS})
        target_compile_options(${tgt} PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
        target_link_options(${tgt} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()
