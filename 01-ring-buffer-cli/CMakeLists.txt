cmake_minimum_required(VERSION 3.16)
project(ring_buffer_cli C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ENABLE_SANITIZERS "Build host tests with ASan and UBSan" ON)

set(LIB_WARNINGS -Wall -Wextra -Wpedantic -Wconversion -Werror)
set(TEST_WARNINGS -Wall -Wextra -Wpedantic -Werror)

add_library(ring_buffer src/ring_buffer.c)
target_include_directories(ring_buffer PUBLIC include)
target_compile_options(ring_buffer PRIVATE ${LIB_WARNINGS})

add_library(shell src/line_editor.c src/tokenizer.c src/shell.c)
target_include_directories(shell PUBLIC include)
target_compile_options(shell PRIVATE ${LIB_WARNINGS})

enable_testing()

set(TEST_NAMES ring_buffer line_editor tokenizer shell)
set(SANITIZED_TARGETS ring_buffer shell)

foreach(name ${TEST_NAMES})
    add_executable(test_${name} test/test_${name}.c)
    target_compile_options(test_${name} PRIVATE ${TEST_WARNINGS})
    add_test(NAME ${name} COMMAND test_${name})
    list(APPEND SANITIZED_TARGETS test_${name})
endforeach()

target_link_libraries(test_ring_buffer PRIVATE ring_buffer)
target_link_libraries(test_line_editor PRIVATE shell)
target_link_libraries(test_tokenizer PRIVATE shell)
target_link_libraries(test_shell PRIVATE shell)

if(ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    foreach(tgt ${SANITIZED_TARGETS})
        target_compile_options(${tgt} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${tgt} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()
