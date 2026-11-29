# asm-os：Cortex-M3 纯汇编裸机 OS + RK3588 AArch64 纯汇编推理
#
# 不属于 C 固件的自动发现路径（include/src/*.c），因此模块自带 CMake 入口。
# 按 CMAKE_SYSTEM_PROCESSOR 分流：AArch64 构建 GAS 推理镜像，ARM 固件构建 Cortex-M3 OS。

if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|ARM64")
    enable_language(ASM)

    set(_rk3588_asm_root "${CMAKE_CURRENT_SOURCE_DIR}/rk3588")
    set(_rk3588_asm_sources
        ${_rk3588_asm_root}/startup.s
        ${_rk3588_asm_root}/math/math.s
        ${_rk3588_asm_root}/nn/norm.s
        ${_rk3588_asm_root}/nn/rope.s
        ${_rk3588_asm_root}/nn/linear.s
        ${_rk3588_asm_root}/nn/elementwise.s
        ${_rk3588_asm_root}/nn/moe.s
        ${_rk3588_asm_root}/attention/gqa.s
        ${_rk3588_asm_root}/attention/mla.s
        ${_rk3588_asm_root}/sampling/sample.s
        ${_rk3588_asm_root}/model/tokenizer.s
        ${_rk3588_asm_root}/model/runtime.s
        ${_rk3588_asm_root}/model/transformer.s
        ${_rk3588_asm_root}/model/generate.s
    )

    add_executable(rk3588_asm_infer ${_rk3588_asm_sources})
    target_include_directories(rk3588_asm_infer PRIVATE ${_rk3588_asm_root})
    target_compile_options(rk3588_asm_infer PRIVATE
        -march=armv8.2-a+fp16+dotprod
    )
    target_link_options(rk3588_asm_infer PRIVATE
        -T "${_rk3588_asm_root}/linker.ld"
        -nostdlib
        -nostartfiles
        -Wl,--gc-sections
        "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/rk3588_asm_infer.map"
    )
    set_target_properties(rk3588_asm_infer PROPERTIES
        OUTPUT_NAME "rk3588_asm_infer"
        SUFFIX ".elf"
        LINK_DEPENDS "${_rk3588_asm_root}/linker.ld"
    )

    if(CMAKE_OBJCOPY)
        add_custom_command(TARGET rk3588_asm_infer POST_BUILD
            COMMAND ${CMAKE_OBJCOPY} -O binary
                    $<TARGET_FILE:rk3588_asm_infer>
                    ${CMAKE_CURRENT_BINARY_DIR}/rk3588_asm_infer.bin
            COMMENT "生成 rk3588_asm_infer.bin"
        )
    endif()

    if(CMAKE_SIZE)
        add_custom_command(TARGET rk3588_asm_infer POST_BUILD
            COMMAND ${CMAKE_SIZE} $<TARGET_FILE:rk3588_asm_infer>
            COMMENT "RK3588 汇编推理镜像尺寸"
        )
    endif()

    return()
endif()

if(NOT HPEC_BUILD_FIRMWARE)
    return()
endif()

if(NOT HPEC_TARGET_SUPPORT_DIR)
    return()
endif()

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "arm")
    return()
endif()

enable_language(ASM)

set(_asm_os_cpu "${HPEC_MCU_CPU}")
if(NOT _asm_os_cpu)
    set(_asm_os_cpu "cortex-m3")
endif()

add_executable(boot_asm_os
    src/startup.S
    src/kernel.S
    src/app_image.S
)

target_compile_options(boot_asm_os PRIVATE
    -mcpu=${_asm_os_cpu}
    -mthumb
    -Wall
    -Wextra
)

target_link_options(boot_asm_os PRIVATE
    -T "${CMAKE_CURRENT_SOURCE_DIR}/linker.ld"
    -nostdlib
    -nostartfiles
    -Wl,--gc-sections
    "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/boot_asm_os.map"
)

set_target_properties(boot_asm_os PROPERTIES
    OUTPUT_NAME "boot_asm_os"
    SUFFIX ".elf"
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/linker.ld"
)

if(CMAKE_OBJCOPY)
    add_custom_command(TARGET boot_asm_os POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -O binary
                $<TARGET_FILE:boot_asm_os>
                ${CMAKE_CURRENT_BINARY_DIR}/boot_asm_os.bin
        COMMENT "生成 boot_asm_os.bin"
    )
endif()

if(CMAKE_SIZE)
    add_custom_command(TARGET boot_asm_os POST_BUILD
        COMMAND ${CMAKE_SIZE} $<TARGET_FILE:boot_asm_os>
        COMMENT "asm-os 镜像尺寸"
    )
endif()

if(HPEC_QEMU_EMULATOR AND HPEC_QEMU_MACHINE)
    add_test(NAME boot_asm_os_run
        COMMAND ${HPEC_QEMU_EMULATOR}
            -M ${HPEC_QEMU_MACHINE}
            -kernel $<TARGET_FILE:boot_asm_os>
            -nographic -monitor none -semihosting
    )
    set_tests_properties(boot_asm_os_run PROPERTIES
        LABELS "L3"
        TIMEOUT 15
        PASS_REGULAR_EXPRESSION "done, app ticks="
        FAIL_REGULAR_EXPRESSION "FAULT;task exited unexpectedly"
    )

    add_custom_target(run_boot_asm_os
        COMMAND ${HPEC_QEMU_EMULATOR}
            -M ${HPEC_QEMU_MACHINE}
            -kernel $<TARGET_FILE:boot_asm_os>
            -nographic -monitor none -semihosting
        DEPENDS boot_asm_os
        USES_TERMINAL
        COMMENT "Run boot/asm-os on QEMU (${HPEC_QEMU_MACHINE})"
    )
endif()
