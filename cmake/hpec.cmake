# HPEC 项目级构建引导
#
# 顶层 CMakeLists.txt 只负责声明选项并调用 hpec_bootstrap()；
# 具体模块、测试、固件全部按目录约定自动发现，不在此处写死任何路径。

include(warnings)
include(sanitizers)
include(modules)

# RMW 策略（表示允许的最高级别，按 C > B > A 自动降级）：
#   auto/hw → C 硬件别名 > B 原子 CAS > A 临界区
#   atomic  → B > A
#   critical→ 仅 A
set(HPEC_RMW_STRATEGY "auto" CACHE STRING "RMW 策略: auto|hw|atomic|critical")

# 收集全项目所有含头文件的目录（C 头与 C++ 头都要，供 clangd 正确解析 .hpp）
function(hpec_collect_includes)
    file(GLOB_RECURSE _headers "${CMAKE_CURRENT_SOURCE_DIR}/*.h")
    file(GLOB_RECURSE _cxx_headers "${CMAKE_CURRENT_SOURCE_DIR}/*.hpp")
    list(APPEND _headers ${_cxx_headers})
    list(FILTER _headers EXCLUDE REGEX "/build/")
    # 平台专用头（如 semihosting）只由固件目标显式引入，不进全局 include
    list(FILTER _headers EXCLUDE REGEX "/verify/")

    set(_dirs "")
    foreach(_header IN LISTS _headers)
        get_filename_component(_dir "${_header}" DIRECTORY)
        list(APPEND _dirs "${_dir}")
    endforeach()
    list(REMOVE_DUPLICATES _dirs)

    set(HPEC_INCLUDE_DIRS ${_dirs} PARENT_SCOPE)
endfunction()

# 递归列出指定“父目录名 + 文件名模式”的文件
# 参数：out_var  parent_dir_name  file_regex
function(hpec_glob_by_dir out_var parent_dir_name file_regex)
    file(GLOB_RECURSE _all "${CMAKE_CURRENT_SOURCE_DIR}/*")
    list(FILTER _all EXCLUDE REGEX "/build/")

    set(_result "")
    foreach(_f IN LISTS _all)
        get_filename_component(_path "${_f}" ABSOLUTE)
        if(IS_DIRECTORY "${_path}")
            continue()
        endif()

        get_filename_component(_dir "${_path}" DIRECTORY)
        get_filename_component(_dir_name "${_dir}" NAME)
        get_filename_component(_file_name "${_path}" NAME)

        if(_dir_name STREQUAL parent_dir_name AND _file_name MATCHES "${file_regex}")
            list(APPEND _result "${_path}")
        endif()
    endforeach()

    list(REMOVE_DUPLICATES _result)
    set(${out_var} "${_result}" PARENT_SCOPE)
endfunction()

# 自动发现并注册所有模块的主机测试
function(hpec_discover_tests)
    hpec_glob_by_dir(_test_files "tests" "^test_.*\\.c$")

    set(_modules "")
    foreach(_test IN LISTS _test_files)
        get_filename_component(_test_dir "${_test}" DIRECTORY)
        get_filename_component(_module_dir "${_test_dir}" DIRECTORY)
        list(APPEND _modules "${_module_dir}")
    endforeach()
    list(REMOVE_DUPLICATES _modules)

    foreach(_module IN LISTS _modules)
        file(RELATIVE_PATH _rel "${CMAKE_CURRENT_SOURCE_DIR}" "${_module}")
        hpec_add_module_tests("${_rel}")
    endforeach()
endfunction()

# 交叉编译探针：把所有模块实现编成静态库，验证工具链可产出目标文件
function(hpec_discover_cross_probe)
    hpec_glob_by_dir(_impl_files "src" "^.*\\.c$")

    # 只保留 include/src 下的实现文件
    set(_sources "")
    foreach(_f IN LISTS _impl_files)
        get_filename_component(_dir "${_f}" DIRECTORY)
        get_filename_component(_parent "${_dir}" DIRECTORY)
        get_filename_component(_parent_name "${_parent}" NAME)
        if(_parent_name STREQUAL "include")
            list(APPEND _sources "${_f}")
        endif()
    endforeach()

    if(NOT _sources)
        return()
    endif()

    add_library(hpec_cross_probe STATIC ${_sources})
    target_include_directories(hpec_cross_probe PRIVATE ${HPEC_INCLUDE_DIRS})
    target_compile_options(hpec_cross_probe PRIVATE -Wall -Wextra -ffreestanding)
endfunction()

# 主机集成编译探针：以主机编译器把所有模块实现编成一个库。
# 目的不是链接运行，而是让 compile_commands.json 覆盖每个 include/src/*.c，
# 使 clangd/IDE 对全部实现文件提供正确的 include 路径与符号解析。
function(hpec_discover_compile_db)
    hpec_glob_by_dir(_impl_files "src" "^.*\\.c$")

    set(_sources "")
    foreach(_f IN LISTS _impl_files)
        get_filename_component(_dir "${_f}" DIRECTORY)
        get_filename_component(_parent "${_dir}" DIRECTORY)
        get_filename_component(_parent_name "${_parent}" NAME)
        if(_parent_name STREQUAL "include")
            list(APPEND _sources "${_f}")
        endif()
    endforeach()

    if(NOT _sources)
        return()
    endif()

    add_library(hpec_compile_db_probe STATIC ${_sources})
    target_include_directories(hpec_compile_db_probe PRIVATE ${HPEC_INCLUDE_DIRS})
    target_compile_options(hpec_compile_db_probe PRIVATE -Wall -Wextra -Wpedantic)

    # C++ 头文件探针：生成一个 include 全部 .hpp 的 .cpp，加入 CXX 目标，
    # 使 compile_commands.json 含 C++ 编译命令，clangd 才能以 C++ 模式解析 .hpp
    # （否则 namespace/enum class 等 C++ 语法会误报红）。
    file(GLOB_RECURSE _cxx_headers "${CMAKE_CURRENT_SOURCE_DIR}/*.hpp")
    list(FILTER _cxx_headers EXCLUDE REGEX "/build/")
    if(_cxx_headers)
        set(_probe_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
        file(MAKE_DIRECTORY ${_probe_dir})
        set(_probe_src "${_probe_dir}/hpec_cxx_header_probe.cpp")
        set(_includes "")
        foreach(_hpp IN LISTS _cxx_headers)
            # 纯文件名：各 .hpp 所在 include 目录已全部在 HPEC_INCLUDE_DIRS 中（编译器 -I）
            get_filename_component(_basename "${_hpp}" NAME)
            string(APPEND _includes "#include \"${_basename}\"\n")
        endforeach()
        file(WRITE ${_probe_src} "// 自动生成：仅供 compile_commands.json 覆盖 C++ 头文件\n${_includes}")
        add_library(hpec_cxx_header_probe OBJECT ${_probe_src})
        target_include_directories(hpec_cxx_header_probe PRIVATE ${HPEC_INCLUDE_DIRS})
        target_compile_features(hpec_cxx_header_probe PRIVATE cxx_std_17)
    endif()
endfunction()

# 自动发现并注册目标平台固件
# 约定：<module>/tests/firmware_*.c，平台适配文件由工具链提供 HPEC_TARGET_SUPPORT_DIR
function(hpec_discover_firmware)
    if(NOT HPEC_TARGET_SUPPORT_DIR)
        message(WARNING "HPEC: HPEC_TARGET_SUPPORT_DIR 未设置，跳过固件构建")
        return()
    endif()

    hpec_glob_by_dir(_firmwares "tests" "^firmware_.*\\.c$")

    foreach(_fw IN LISTS _firmwares)
        get_filename_component(_fw_dir "${_fw}" DIRECTORY)
        get_filename_component(_module_dir "${_fw_dir}" DIRECTORY)

        file(GLOB _impls "${_module_dir}/include/src/*.c")
        if(NOT _impls)
            continue()
        endif()

        file(RELATIVE_PATH _rel "${CMAKE_CURRENT_SOURCE_DIR}" "${_module_dir}")
        string(REPLACE "/" "_" _rel "${_rel}")
        string(REPLACE "-" "_" _rel "${_rel}")
        get_filename_component(_stem "${_fw}" NAME_WE)

        add_executable(${_rel}_${_stem}
            "${HPEC_TARGET_SUPPORT_DIR}/startup.c"
            "${_fw}"
            ${_impls}
        )
        target_include_directories(${_rel}_${_stem} PRIVATE
            "${_module_dir}/include"
            "${HPEC_TARGET_SUPPORT_DIR}")
        target_compile_options(${_rel}_${_stem} PRIVATE
            -Wall -Wextra -ffreestanding -fno-builtin -Os)

        set(_ld "${HPEC_TARGET_SUPPORT_DIR}/linker.ld")
        set_target_properties(${_rel}_${_stem} PROPERTIES LINK_DEPENDS "${_ld}")
        target_link_options(${_rel}_${_stem} PRIVATE
            -T "${_ld}"
            -nostdlib -nostartfiles
            -Wl,--gc-sections
            "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/${_rel}_${_stem}.map")

        if(HPEC_QEMU_EMULATOR AND HPEC_QEMU_MACHINE)
            add_test(NAME "${_rel}_${_stem}_run"
                COMMAND ${HPEC_QEMU_EMULATOR}
                    -M ${HPEC_QEMU_MACHINE}
                    -kernel $<TARGET_FILE:${_rel}_${_stem}>
                    -nographic -monitor none -semihosting)
            set_tests_properties("${_rel}_${_stem}_run" PROPERTIES LABELS "L3")

            # 供 IDE 直接 Run 的自定义目标（构建后自动用 QEMU 执行）
            add_custom_target(run_${_rel}_${_stem}
                COMMAND ${HPEC_QEMU_EMULATOR}
                    -M ${HPEC_QEMU_MACHINE}
                    -kernel $<TARGET_FILE:${_rel}_${_stem}>
                    -nographic -monitor none -semihosting
                DEPENDS ${_rel}_${_stem}
                USES_TERMINAL
                COMMENT "Run ${_rel}_${_stem} on QEMU (${HPEC_QEMU_MACHINE})")
        endif()
    endforeach()
endfunction()

# 项目级入口：顶层 CMakeLists.txt 唯一需要调用的函数
function(hpec_bootstrap)
    # 策略名 -> 头文件宏值（1=A / 2=B / 3=C 最高级别）
    if(HPEC_RMW_STRATEGY STREQUAL "critical")
        set(_hpec_rmw 1)
    elseif(HPEC_RMW_STRATEGY STREQUAL "atomic")
        set(_hpec_rmw 2)
    else()
        # auto / hw：C > B > A
        set(_hpec_rmw 3)
    endif()
    add_compile_definitions(HPEC_RMW_STRATEGY=${_hpec_rmw})

    hpec_check_sanitizers()
    hpec_collect_includes()

    if(HPEC_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
        hpec_discover_tests()
    endif()

    if(HPEC_BUILD_CROSS_PROBE)
        hpec_discover_cross_probe()
    endif()

    if(NOT CMAKE_CROSSCOMPILING)
        hpec_discover_compile_db()
    endif()

    if(HPEC_BUILD_FIRMWARE)
        hpec_discover_firmware()
    endif()

    message(STATUS "HPEC: tests=${HPEC_BUILD_TESTS} sanitizers=${HPEC_ENABLE_SANITIZERS} "
                   "strict=${HPEC_STRICT_WARNINGS} werror=${HPEC_WARNINGS_AS_ERRORS} "
                   "firmware=${HPEC_BUILD_FIRMWARE} probe=${HPEC_BUILD_CROSS_PROBE}")
endfunction()
