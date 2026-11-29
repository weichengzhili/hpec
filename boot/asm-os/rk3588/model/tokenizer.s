// ============================================================================
// rk3588/tokenizer.s — AArch64 纯汇编 BPE 编码器 / UTF-8 解码器
//
// 对齐 llm.asm shared/tokenizer.asm 的 greedy lowest-rank BPE：
//   1) 每个 UTF-8 字节 -> byte_to_tok[256] 基础 token；
//   2) 扫描相邻 token 对，Fibonacci 哈希开放寻址查 merge 表，取最小 rank 合并。
// g_ctx 由 runtime.s 定义并填充，此处只读 CTX_* 指针。
// ============================================================================

    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ tok_encode_bpe ============================
// uint64 tok_encode_bpe(const uint8 *text, uint64 len, uint32 *out, uint64 max)
//   x0=text, x1=len, x2=out, x3=max -> x0 = n_tokens
    .global tok_encode_bpe
    .type   tok_encode_bpe, %function
tok_encode_bpe:
    stp     x29, x30, [sp, #-16]!
    // clamp len
    cmp     x1, x3
    b.ls    1f
    mov     x1, x3
1:
    cbz     x1, 98f
    adrp    x9, g_ctx
    add     x9, x9, :lo12:g_ctx
    ldr     x4, [x9, #CTX_B2T_PTR]
    ldr     x5, [x9, #CTX_HT_PTR]
    ldr     x6, [x9, #CTX_HT_MASK]
    mov     x7, x2                  // out
    mov     x8, x1                  // n

    // Step 1: byte -> token
    mov     x9, xzr
2:
    cmp     x9, x8
    b.hs    3f
    ldrb    w10, [x0, x9]
    ldr     w10, [x4, x10, lsl #2]
    str     w10, [x7, x9, lsl #2]
    add     x9, x9, #1
    b       2b
3:
    // Step 2: greedy merge
4:
    cmp     x8, #2
    b.lo    97f
    mvn     w10, wzr               // best_rank = 0xFFFFFFFF
    mov     x11, #-1               // best_idx
    mov     w12, wzr               // best_merged
    mov     x13, xzr               // i
    sub     x14, x8, #1            // limit = n-1
5:
    cmp     x13, x14
    b.hs    6f
    ldr     w15, [x7, x13, lsl #2]
    lsl     x15, x15, #32
    add     x17, x7, x13, lsl #2
    ldr     w16, [x17, #4]
    orr     x15, x15, x16          // key
    ldr     x16, =FIB_MULT_64
    mul     x17, x15, x16
    lsr     x17, x17, #HT_SHIFT    // slot
7:
    lsl     x18, x17, #4
    add     x19, x5, x18           // entry
    ldr     w9, [x19, #12]         // rank
    mvn     w20, wzr
    cmp     w9, w20
    b.eq    8f                      // empty -> next
    ldr     x20, [x19]             // key (u64)
    cmp     x20, x15
    b.eq    9f                      // found
    add     x17, x17, #1
    and     x17, x17, x6
    b       7b
9:
    cmp     w9, w10
    b.hs    8f                      // rank >= best -> next
    mov     w10, w9
    mov     x11, x13
    ldr     w12, [x19, #8]          // merged
8:
    add     x13, x13, #1
    b       5b
6:
    cmp     x11, #0
    b.lt    97f                     // no merge -> done
    str     w12, [x7, x11, lsl #2]
    add     x13, x11, #1            // j = best_idx+1
    sub     x14, x8, #1             // limit = n-1
10:
    cmp     x13, x14
    b.hs    11f
    add     x15, x7, x13, lsl #2
    ldr     w9, [x15, #4]
    str     w9, [x15]
    add     x13, x13, #1
    b       10b
11:
    sub     x8, x8, #1
    b       4b
97:
    mov     x0, x8                  // n_tokens
    b       99f
98:
    mov     x0, xzr
99:
    ldp     x29, x30, [sp], #16
    ret
    .size tok_encode_bpe, . - tok_encode_bpe

// ============================ tok_decode ============================
// uint64 tok_decode(uint32 token, const uint32 *offsets, const uint8 *bytes,
//                   uint8 *out)
//   x0=token, x1=offsets[vocab+1], x2=bytes, x3=out -> x0 = n_bytes
    .global tok_decode
    .type   tok_decode, %function
tok_decode:
    ldr     w4, [x1, x0, lsl #2]    // start
    add     x5, x0, #1
    ldr     w5, [x1, x5, lsl #2]    // end
    sub     x5, x5, x4              // len
    mov     x6, xzr
1:
    cmp     x6, x5
    b.hs    2f
    ldrb    w7, [x2, x4]
    strb    w7, [x3, x6]
    add     x4, x4, #1
    add     x6, x6, #1
    b       1b
2:
    mov     x0, x5
    ret
    .size tok_decode, . - tok_decode

    .end
