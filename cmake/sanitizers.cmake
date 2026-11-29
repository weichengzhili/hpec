# Sanitizer 配置：ASan + UBSan（主机单测用）
# 交叉编译裸机目标时禁用。
#
# 注意：部分 MinGW 工具链不带 libasan/libubsan，配置阶段做一次链接探测，
#       不支持时自动降级为普通构建，避免预设直接失败。

include(CheckCSourceCompiles)

function(hpec_check_sanitizers)
    if(NOT HPEC_ENABLE_SANITIZERS)
        return()
    endif()
    if(MSVC)
        set(HPEC_SANITIZERS_SUPPORTED OFF CACHE INTERNAL "sanitizer support")
        return()
    endif()

    set(CMAKE_REQUIRED_FLAGS   "-fsanitize=address,undefined")
    set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=address,undefined")
    check_c_source_compiles("int main(void){return 0;}" HPEC_SANITIZERS_LINK_OK)
    unset(CMAKE_REQUIRED_FLAGS)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)

    set(HPEC_SANITIZERS_SUPPORTED ${HPEC_SANITIZERS_LINK_OK} CACHE INTERNAL "sanitizer support")
    if(NOT HPEC_SANITIZERS_LINK_OK)
        message(WARNING
            "HPEC: 当前工具链缺少 ASan/UBSan 运行时（如 MinGW 的 libasan/libubsan），"
            "sanitizer 已自动关闭。需要时请安装对应运行时包。")
    endif()
endfunction()

function(hpec_enable_sanitizers target)
    if(NOT HPEC_ENABLE_SANITIZERS)
        return()
    endif()
    if(NOT HPEC_SANITIZERS_SUPPORTED)
        return()
    endif()

    target_compile_options(${target} PRIVATE
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
        -fno-sanitize-recover=all
    )
    target_link_options(${target} PRIVATE
        -fsanitize=address,undefined
    )
endfunction()
