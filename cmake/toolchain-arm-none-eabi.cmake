# ARM Cortex-M 裸机交叉编译工具链
# 用法：cmake -B build/arm-mcu -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-arm-none-eabi.cmake
set(CMAKE_SYSTEM_NAME      Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

# 裸机目标无法直接链接可执行文件做编译器探测，用静态库探测
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

find_program(ARM_NONE_EABI_GCC arm-none-eabi-gcc REQUIRED)
find_program(ARM_NONE_EABI_OBJCOPY arm-none-eabi-objcopy REQUIRED)
find_program(ARM_NONE_EABI_SIZE arm-none-eabi-size REQUIRED)
find_program(ARM_NONE_EABI_GDB arm-none-eabi-gdb)

set(CMAKE_C_COMPILER   ${ARM_NONE_EABI_GCC})
set(CMAKE_ASM_COMPILER ${ARM_NONE_EABI_GCC})
set(CMAKE_OBJCOPY      ${ARM_NONE_EABI_OBJCOPY})
set(CMAKE_SIZE         ${ARM_NONE_EABI_SIZE})

set(HPEC_MCU_CPU "cortex-m3" CACHE STRING "Cortex-M 目标核心")

set(CMAKE_C_FLAGS_INIT   "-mcpu=${HPEC_MCU_CPU} -mthumb -ffreestanding -fno-common")
set(CMAKE_ASM_FLAGS_INIT "-mcpu=${HPEC_MCU_CPU} -mthumb")

# 平台适配层与模拟器参数（供项目级构建引导自动发现固件时使用）
set(HPEC_TARGET_SUPPORT_DIR "${CMAKE_CURRENT_LIST_DIR}/../verify/platforms/arm-cortex-m3"
    CACHE PATH "目标平台适配层目录")
set(HPEC_QEMU_EMULATOR "qemu-system-arm" CACHE STRING "QEMU 模拟器可执行文件")
set(HPEC_QEMU_MACHINE  "lm3s6965evb"     CACHE STRING "QEMU 目标机器")

# 交叉环境里不要在主机路径下找库/头文件
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
