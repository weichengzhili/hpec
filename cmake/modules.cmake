# 模块测试注册（底层）
#
# 约定（自动发现，无需维护模块清单）：
#   <module>/tests/test_<level>_*.c     测试用例
#   <module>/include/src/*.c            被测实现
#
# 目标名与测试名由模块相对路径生成，例如：
#   driver/bit-register + test_l0_logic.c -> test_driver_bit_register_l0_logic

function(hpec_add_module_tests module)
    set(_dir "${CMAKE_CURRENT_SOURCE_DIR}/${module}")

    file(GLOB _impls "${_dir}/include/src/*.c")
    file(GLOB _tests "${_dir}/tests/test_*.c")
    if(NOT _impls OR NOT _tests)
        return()
    endif()

    file(RELATIVE_PATH _rel "${CMAKE_CURRENT_SOURCE_DIR}" "${_dir}")
    string(REPLACE "/" "_" _rel "${_rel}")
    string(REPLACE "-" "_" _rel "${_rel}")

    foreach(_test IN LISTS _tests)
        get_filename_component(_stem "${_test}" NAME_WE)
        string(REGEX REPLACE "^test_" "" _stem "${_stem}")

        set(_target "test_${_rel}_${_stem}")
        add_executable(${_target} "${_test}" ${_impls})
        target_include_directories(${_target} PRIVATE ${HPEC_INCLUDE_DIRS})
        hpec_set_warnings(${_target})
        hpec_enable_sanitizers(${_target})

        add_test(NAME "${_rel}_${_stem}" COMMAND ${_target})

        # 按文件名前缀打层标签：test_l0_* -> L0
        if(_stem MATCHES "^l([0-9])_")
            string(TOUPPER "l${CMAKE_MATCH_1}" _level)
            set_tests_properties("${_rel}_${_stem}" PROPERTIES LABELS "${_level}")
        endif()
    endforeach()
endfunction()
