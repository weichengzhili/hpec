// ============================================================================
// rk3588/generate.s — AArch64 纯汇编 采样 + 生成 + chat 主循环
//
// asm_pick_token : 贪心 / top-p 采样（读 g_ctx logits/probs）
// asm_generate   : prefill -> decode 循环 -> UART 输出（KV-cache 跨轮续接）
// asm_chat_prompt: Qwen3 chat 模板 token 化（im_start/user/.../assistant）
// ============================================================================

    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_pick_token ============================
// uint64 asm_pick_token(uint32 temp_bits, uint32 topp_bits, uint64 *rng)
//   x0=temp_bits, x1=topp_bits, x2=rng -> x0=token
    .global asm_pick_token
    .type   asm_pick_token, %function
asm_pick_token:
    stp     x29, x30, [sp, #-16]!
    mov     w3, w0
    mov     w4, w1
    mov     x5, x2
    fmov    s0, w3                  // temp
    mov     w6, #0
    fmov    s1, w6
    fcmp    s0, s1
    b.gt    .Lsample
    adrp    x6, g_ctx
    add     x6, x6, :lo12:g_ctx
    ldr     x0, [x6, #CTX_BUF_LOGITS]
    ldr     x1, [x6, #CTX_VOCAB_SIZE]
    bl      asm_argmax_f32
    b       .Ldone
.Lsample:
    adrp    x6, g_ctx
    add     x6, x6, :lo12:g_ctx
    ldr     x0, [x6, #CTX_BUF_LOGITS]
    ldr     x1, [x6, #CTX_BUF_PROBS]
    ldr     x2, [x6, #CTX_VOCAB_SIZE]
    fmov    s0, w3
    fmov    s1, w4
    mov     x3, x5
    bl      asm_sample_top_p
.Ldone:
    ldp     x29, x30, [sp], #16
    ret
    .size asm_pick_token, . - asm_pick_token

// ============================ asm_generate ============================
// uint64 asm_generate(const uint32 *tokens, uint64 n_prompt, uint64 max_tok,
//                     float temp, float topp, uint64 *rng_state)
//   x0=tokens, x1=n_prompt, x2=max_tok, s0=temp, s1=topp, x3=rng_state
// 从 g_chat_pos 起 prefill + decode，token 解码后经 UART 输出；返回生成数。
    .global asm_generate
    .type   asm_generate, %function
asm_generate:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    stp     x25, x26, [sp, #-16]!
    stp     x27, x28, [sp, #-16]!
    mov     x19, x0                 // tokens
    mov     x20, x1                 // n_prompt
    mov     x21, x2                 // max_tok
    mov     x22, x3                 // rng_state
    fmov    w27, s0                 // temp bits
    fmov    w28, s1                 // topp bits

    adrp    x26, g_ctx
    add     x26, x26, :lo12:g_ctx
    adrp    x0, g_chat_pos
    add     x0, x0, :lo12:g_chat_pos
    ldr     x23, [x0]               // pos = g_chat_pos

    // prefill
    mov     x24, xzr                // i
.Lprefill:
    cmp     x24, x20
    b.hs    .Lprefill_done
    add     x0, x24, #1
    cmp     x0, x20
    cset    w2, eq                  // compute_logits = (i == n_prompt-1)
    ldr     w0, [x19, x24, lsl #2]
    add     x1, x23, x24
    bl      asm_forward
    add     x24, x24, #1
    b       .Lprefill
.Lprefill_done:
    add     x23, x23, x20           // pos += n_prompt

    // 采样第一个 token
    mov     w0, w27
    mov     w1, w28
    mov     x2, x22
    bl      asm_pick_token
    mov     x24, x0                 // tok
    mov     x25, xzr                // gen = 0

.Ldecode:
    cmp     x25, x21
    b.hs    .Ldecode_done
    ldr     w0, [x26, #CTX_EOS_1]
    cmp     w24, w0
    b.eq    .Ldecode_done
    ldr     w0, [x26, #CTX_EOS_2]
    cmp     w24, w0
    b.eq    .Ldecode_done

    // 输出 token
    mov     x0, x24
    ldr     x1, [x26, #CTX_TOK_OFFS_PTR]
    ldr     x2, [x26, #CTX_TOK_BYTES_PTR]
    adrp    x3, dec_buf
    add     x3, x3, :lo12:dec_buf
    bl      tok_decode               // x0 = n_bytes
    mov     x6, x0
    adrp    x7, dec_buf
    add     x7, x7, :lo12:dec_buf
    mov     x8, xzr
.Lout_lp:
    cmp     x8, x6
    b.hs    .Lout_done
    ldrb    w0, [x7, x8]
    bl      uart_putc
    add     x8, x8, #1
    b       .Lout_lp
.Lout_done:

    // 前向 + 采样
    mov     x0, x24
    mov     x1, x23
    mov     x2, #1
    bl      asm_forward
    add     x23, x23, #1
    add     x25, x25, #1
    mov     w0, w27
    mov     w1, w28
    mov     x2, x22
    bl      asm_pick_token
    mov     x24, x0
    b       .Ldecode

.Ldecode_done:
    adrp    x0, g_chat_pos
    add     x0, x0, :lo12:g_chat_pos
    str     x23, [x0]               // 保存 KV 续接位置
    mov     x0, x25
    ldp     x27, x28, [sp], #16
    ldp     x25, x26, [sp], #16
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_generate, . - asm_generate

// ============================ asm_chat_prompt ============================
// uint64 asm_chat_prompt(const uint8 *text, uint64 len, uint32 *out, uint64 max)
//   x0=text, x1=len, x2=out, x3=max -> x0=n_tokens
// 模板：<|im_start|> user \n {text} <|im_end|> \n <|im_start|> assistant \n
    .global asm_chat_prompt
    .type   asm_chat_prompt, %function
asm_chat_prompt:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    mov     x19, x0                 // text
    mov     x20, x1                 // len
    mov     x21, x2                 // out
    mov     x22, x3                 // max

    ldr     w9, =TOK_IM_START
    str     w9, [x21]
    ldr     w9, =TOK_USER
    str     w9, [x21, #4]
    ldr     w9, =TOK_NL
    str     w9, [x21, #8]

    // 编码 text -> out+3
    mov     x0, x19
    mov     x1, x20
    add     x2, x21, #12
    sub     x3, x22, #8
    bl      tok_encode_bpe          // x0 = n_user
    mov     x23, x0

    // 尾部 im_end \n im_start assistant \n
    add     x4, x23, #3
    add     x4, x21, x4, lsl #2     // out + 3 + n_user
    ldr     w9, =TOK_IM_END
    str     w9, [x4]
    ldr     w9, =TOK_NL
    str     w9, [x4, #4]
    ldr     w9, =TOK_IM_START
    str     w9, [x4, #8]
    ldr     w9, =TOK_ASSISTANT
    str     w9, [x4, #12]
    ldr     w9, =TOK_NL
    str     w9, [x4, #16]

    add     x0, x23, #8             // 3 + n_user + 5
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_chat_prompt, . - asm_chat_prompt

// ============================ 全局状态 ============================
    .section .bss
    .balign 8
    .global g_chat_pos
g_chat_pos:
    .space 8
    .global g_rng
g_rng:
    .space 8
    .balign 4
dec_buf:
    .space 128

    .end
