cmake_minimum_required(VERSION 3.21)
project(hpec LANGUAGES C)

# ============================================================
# 构建选项
# ============================================================
option(HPEC_BUILD_TESTS        "构建主机单元测试"                ON)
option(HPEC_ENABLE_SANITIZERS  "主机单测启用 ASan+UBSan"         OFF)
option(HPEC_STRICT_WARNINGS    "启用更严格警告（-Wconversion）"   OFF)
option(HPEC_WARNINGS_AS_ERRORS "警告当错误（-Werror）"            ON)
option(HPEC_BUILD_FIRMWARE     "构建目标平台固件（需交叉工具链）"  OFF)
option(HPEC_BUILD_CROSS_PROBE  "构建交叉编译探针静态库"           OFF)

# ============================================================
# 全局语言标准
# ============================================================
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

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
