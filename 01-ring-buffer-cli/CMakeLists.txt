cmake_minimum_required(VERSION 3.16)
project(ring_buffer_cli C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ENABLE_SANITIZERS "Build host tests with ASan and UBSan" ON)

add_library(ring_buffer src/ring_buffer.c)
target_include_directories(ring_buffer PUBLIC include)
target_compile_options(ring_buffer PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Werror)

enable_testing()

add_executable(test_ring_buffer test/test_ring_buffer.c)
target_link_libraries(test_ring_buffer PRIVATE ring_buffer)
target_compile_options(test_ring_buffer PRIVATE -Wall -Wextra -Wpedantic -Werror)

if(ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    foreach(tgt ring_buffer test_ring_buffer)
        target_compile_options(${tgt} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${tgt} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()

add_test(NAME ring_buffer COMMAND test_ring_buffer)
