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

add_library(demo_app demo/demo_app.c)
target_include_directories(demo_app PUBLIC demo)
target_link_libraries(demo_app PUBLIC shell ring_buffer)
target_compile_options(demo_app PRIVATE ${LIB_WARNINGS})

add_executable(shell_demo demo/main_host.c)
target_link_libraries(shell_demo PRIVATE demo_app)
target_compile_options(shell_demo PRIVATE ${LIB_WARNINGS})

# RX buffer sizing simulator (results in docs/, see tools/plot_rx_sizing.py).
add_library(rx_sim tools/rx_sim.c)
target_include_directories(rx_sim PUBLIC tools)
target_link_libraries(rx_sim PUBLIC ring_buffer)
target_compile_options(rx_sim PRIVATE ${LIB_WARNINGS})

add_executable(rx_sizing tools/rx_sizing.c)
target_link_libraries(rx_sizing PRIVATE rx_sim)
target_compile_options(rx_sizing PRIVATE ${LIB_WARNINGS})

enable_testing()

set(TEST_NAMES ring_buffer line_editor tokenizer shell demo_app rx_sim)
set(SANITIZED_TARGETS ring_buffer shell demo_app shell_demo rx_sim rx_sizing)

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
target_link_libraries(test_demo_app PRIVATE demo_app)
target_link_libraries(test_rx_sim PRIVATE rx_sim)

# End-to-end: replay a scripted session through the real host binary.
add_test(NAME demo_session
         COMMAND ${CMAKE_COMMAND}
                 -DDEMO=$<TARGET_FILE:shell_demo>
                 -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/demo/demo_session.txt
                 -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/demo/demo_session.expected
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/demo/run_demo_session.cmake)

if(ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    foreach(tgt ${SANITIZED_TARGETS})
        target_compile_options(${tgt} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${tgt} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()
