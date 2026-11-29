# RK3588 / AArch64 Linux 交叉编译工具链
# 前提：Ubuntu 内已装 gcc-aarch64-linux-gnu
# 用法：cmake -B build/aarch64 -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64-linux.cmake
set(CMAKE_SYSTEM_NAME      Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

find_program(AARCH64_GCC aarch64-linux-gnu-gcc REQUIRED)
find_program(AARCH64_GXX aarch64-linux-gnu-g++)

set(CMAKE_C_COMPILER   ${AARCH64_GCC})
set(CMAKE_CXX_COMPILER ${AARCH64_GXX})

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
