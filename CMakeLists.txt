cmake_minimum_required(VERSION 3.21)
project(hpec LANGUAGES C CXX)

# ============================================================
# 构建选项
# ============================================================
option(HPEC_BUILD_TESTS        "构建主机单元测试"                ON)
option(HPEC_ENABLE_SANITIZERS  "主机单测启用 ASan+UBSan"         OFF)
option(HPEC_STRICT_WARNINGS    "启用更严格警告（-Wconversion）"   OFF)
option(HPEC_WARNINGS_AS_ERRORS "警告当错误（-Werror）"            ON)
option(HPEC_BUILD_FIRMWARE     "构建目标平台固件（需交叉工具链）"  OFF)
option(HPEC_BUILD_ASM_OS       "构建纯汇编裸机 OS 模块"            ON)
option(HPEC_BUILD_CROSS_PROBE  "构建交叉编译探针静态库"           OFF)

# ============================================================
# 全局语言标准
# ============================================================
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# C++ 层（header-only 声明/模板）：inline constexpr 等特性需要 C++17。
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 生成 compile_commands.json：clangd/IDE 需要它解析跨目录 include，
# 否则所有 kernel/*/include/src/*.c 会显示"找不到头文件/未声明标识符"。
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ============================================================
# 项目级构建引导
# 模块 / 测试 / 固件均按目录约定自动发现，此处不列举任何具体文件
# ============================================================
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(hpec)

if(HPEC_BUILD_TESTS OR HPEC_BUILD_FIRMWARE)
    enable_testing()
endif()

hpec_bootstrap()

# 纯汇编模块不使用 C 固件自动发现路径，由模块自带 CMakeLists 注册。
# ARM 固件与 AArch64 交叉工程都会进入该模块，由模块内部按目标架构分流。
if(HPEC_BUILD_ASM_OS AND (HPEC_BUILD_FIRMWARE OR CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|ARM64"))
    add_subdirectory(boot/asm-os)
endif()
