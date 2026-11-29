cmake_minimum_required(VERSION 3.16)
project(bit_register_l0_test C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_executable(test_l0_logic
    tests/test_l0_logic.c
    include/src/bit_register.c
)

target_include_directories(test_l0_logic PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_options(test_l0_logic PRIVATE
    -Wall -Wextra -Werror
)
