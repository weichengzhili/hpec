// ============================================================================
// rk3588/startup.s — RK3588 (AArch64) 纯汇编裸机启动骨架
//
// 假定由 U-Boot / TF-A 将 ELF 加载到 DDR 后降级到 EL1 并跳转到 _start。
// 职责：设置异常向量、栈、BSS 清零、UART 输出、内核算子自检，
// 并导出 asm_infer_main 作为完整推理入口，由 U-Boot/loader 传入模型镜像与 prompt。
// ============================================================================

    .set UART_BASE, 0xFEB50000      // RK3588 UART2 (16550 兼容, 按板卡 DTS 可改)
    .set PROMPT_TOKEN_CAP, 256

    .section .text.boot, "ax"
    .global _start
    .type   _start, %function
_start:
    // 1) 异常向量表 (EL1)
    adrp    x0, vector_table
    add     x0, x0, :lo12:vector_table
    msr     vbar_el1, x0

    // 2) 栈
    adrp    x0, stack_top
    add     x0, x0, :lo12:stack_top
    mov     sp, x0

    // 3) 清零 BSS
    adrp    x0, __bss_start
    add     x0, x0, :lo12:__bss_start
    adrp    x1, __bss_end
    add     x1, x1, :lo12:__bss_end
1:
    cmp     x0, x1
    b.hs    2f
    str     xzr, [x0], #8
    b       1b
2:
    // 4) UART 与控制台
    bl      uart_init
    adrp    x0, banner
    add     x0, x0, :lo12:banner
    bl      uart_puts

    // 5) 算子自检
    bl      asm_self_test

    adrp    x0, done_msg
    add     x0, x0, :lo12:done_msg
    bl      uart_puts

3:
    b       3b
    .size _start, . - _start

// ============================ 异常向量表 ============================
    .macro  VECTOR
    .balign 0x80
    b       default_handler
    .endm

    .section .vectors, "ax"
    .balign 2048
vector_table:
    VECTOR                          // 0  Sync  SP0
    VECTOR                          // 1  IRQ   SP0
    VECTOR                          // 2  FIQ   SP0
    VECTOR                          // 3  SError SP0
    VECTOR                          // 4  Sync  SPx
    VECTOR                          // 5  IRQ   SPx
    VECTOR                          // 6  FIQ   SPx
    VECTOR                          // 7  SError SPx
    VECTOR                          // 8  Sync  EL1 64
    VECTOR                          // 9  IRQ   EL1 64
    VECTOR                          // 10 FIQ   EL1 64
    VECTOR                          // 11 SError EL1 64
    VECTOR                          // 12 Sync  EL1 32
    VECTOR                          // 13 IRQ   EL1 32
    VECTOR                          // 14 FIQ   EL1 32
    VECTOR                          // 15 SError EL1 32

    .text
    .global default_handler
    .type   default_handler, %function
default_handler:
    b       default_handler
    .size   default_handler, . - default_handler

// ============================ UART (16550) ============================
    .global uart_init
    .type   uart_init, %function
uart_init:
    // 假定 U-Boot 已初始化 UART 时钟与引脚；裸机需要时再补充 CRU/pinctrl。
    ret
    .size   uart_init, . - uart_init

    .global uart_putc
    .type   uart_putc, %function
uart_putc:
    ldr     x1, =UART_BASE
1:
    ldr     w2, [x1, #0x14]         // LSR
    tbz     w2, #5, 1b              // 等待 THRE=1
    strb    w0, [x1]                // THR
    ret
    .size   uart_putc, . - uart_putc

    .global uart_puts
    .type   uart_puts, %function
uart_puts:
    mov     x2, x0
1:
    ldrb    w0, [x2], #1
    cbz     w0, 2f
    bl      uart_putc
    b       1b
2:
    ret
    .size   uart_puts, . - uart_puts

// ============================ 自检 ============================
    .global asm_self_test
    .type   asm_self_test, %function
asm_self_test:
    stp     x29, x30, [sp, #-16]!
    // dot([1,2,3,4], [1,1,1,1]) == 10
    adrp    x0, test_a
    add     x0, x0, :lo12:test_a
    adrp    x1, test_b
    add     x1, x1, :lo12:test_b
    mov     x2, #4
    bl      asm_dot_f32
    fcvtzs  w3, s0
    cmp     w3, #10
    b.eq    1f
    adrp    x0, fail_msg
    add     x0, x0, :lo12:fail_msg
    b       2f
1:
    adrp    x0, ok_msg
    add     x0, x0, :lo12:ok_msg
2:
    bl      uart_puts
    ldp     x29, x30, [sp], #16
    ret
    .size   asm_self_test, . - asm_self_test

// ============================ 完整推理入口 ============================
// int64 asm_infer_main(const void *model_base, uint64 model_size,
//                      const uint8 *prompt, uint64 prompt_len, uint64 max_tok)
//   x0=model_base, x1=model_size, x2=prompt, x3=prompt_len, x4=max_tok
// 返回：成功时为生成 token 数，失败时为负数。
    .global asm_infer_main
    .type   asm_infer_main, %function
asm_infer_main:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    mov     x19, x0                 // model_base
    mov     x20, x1                 // model_size
    mov     x21, x2                 // prompt
    mov     x22, x3                 // prompt_len
    mov     x23, x4                 // max_tok

    mov     x0, x19
    mov     x1, x20
    bl      asm_model_init
    cbz     x0, 1f
    adrp    x0, infer_model_fail
    add     x0, x0, :lo12:infer_model_fail
    bl      uart_puts
    mov     x0, #-1
    b       9f
1:
    adrp    x24, prompt_tokens
    add     x24, x24, :lo12:prompt_tokens
    mov     x0, x21
    mov     x1, x22
    mov     x2, x24
    mov     x3, #PROMPT_TOKEN_CAP
    bl      asm_chat_prompt
    cmp     x0, #0
    b.hi    2f
    adrp    x0, infer_prompt_fail
    add     x0, x0, :lo12:infer_prompt_fail
    bl      uart_puts
    mov     x0, #-2
    b       9f
2:
    mov     x20, x0                 // n_prompt
    adrp    x21, g_rng
    add     x21, x21, :lo12:g_rng
    ldr     x1, =0x9E3779B97F4A7C15
    str     x1, [x21]
    ldr     w0, =0x3F19999A         // temp = 0.6f
    fmov    s0, w0
    ldr     w1, =0x3F733333         // topp = 0.95f
    fmov    s1, w1
    mov     x0, x24                 // tokens
    mov     x1, x20                 // n_prompt
    mov     x2, x23                 // max_tok
    mov     x3, x21                 // rng_state
    bl      asm_generate
    mov     x24, x0                 // generated tokens
    adrp    x0, infer_done_msg
    add     x0, x0, :lo12:infer_done_msg
    bl      uart_puts
    mov     x0, x24
9:
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_infer_main, . - asm_infer_main

// ============================ 数据 ============================
    .section .rodata
banner:
    .asciz "\r\n[rk3588 asm-os] boot\r\n"
ok_msg:
    .asciz "[rk3588 asm-os] kernels self-test OK\r\n"
fail_msg:
    .asciz "[rk3588 asm-os] kernels self-test FAIL\r\n"
done_msg:
    .asciz "[rk3588 asm-os] halt\r\n"
infer_model_fail:
    .asciz "\r\n[rk3588 asm-os] model init FAIL\r\n"
infer_prompt_fail:
    .asciz "\r\n[rk3588 asm-os] prompt encode FAIL\r\n"
infer_done_msg:
    .asciz "\r\n[rk3588 asm-os] generation done\r\n"

    .section .data
    .p2align 4
test_a:
    .word 0x3F800000, 0x40000000, 0x40400000, 0x40800000   // 1,2,3,4
test_b:
    .word 0x3F800000, 0x3F800000, 0x3F800000, 0x3F800000   // 1,1,1,1

    .section .bss
    .balign 16
stack:
    .space 8192
stack_top:

    .balign 16
prompt_tokens:
    .space PROMPT_TOKEN_CAP * 4

    .end
