# 统一编译警告配置
# 默认：核心警告集（主机 / 交叉通用），可被 HPEC_STRICT_WARNINGS 加强。

function(hpec_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
        if(HPEC_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
        return()
    endif()

    target_compile_options(${target} PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wshadow
        -Wundef
        -Wcast-qual
        -Wcast-align
        -Wpointer-arith
        -Wwrite-strings
        -Wstrict-prototypes
        -Wmissing-prototypes
        -Wold-style-definition
        -Wvla
    )

    if(HPEC_STRICT_WARNINGS)
        target_compile_options(${target} PRIVATE
            -Wconversion
            -Wsign-conversion
            -Wdouble-promotion
            -Wformat=2
            -Wnull-dereference
        )
    endif()

    if(HPEC_WARNINGS_AS_ERRORS)
        target_compile_options(${target} PRIVATE -Werror)
    endif()
endfunction()
