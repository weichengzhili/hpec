// sampling/sample.s
    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_argmax_f32 ============================
// uint64 asm_argmax_f32(const float *x, uint64 n)   // x0=ptr, x1=n -> x0=idx
    .global asm_argmax_f32
    .type   asm_argmax_f32, %function
asm_argmax_f32:
    mov     x2, xzr                 // best idx
    ldr     s0, [x0]                // best val
    mov     x3, #1
1:
    cmp     x3, x1
    b.hs    2f
    ldr     s1, [x0, x3, lsl #2]
    fcmp    s1, s0
    b.le    3f
    fmov    s0, s1
    mov     x2, x3
3:
    add     x3, x3, #1
    b       1b
2:
    mov     x0, x2
    ret
    .size asm_argmax_f32, . - asm_argmax_f32


// ============================ asm_sample_top_p ============================
// uint64 asm_sample_top_p(float *logits, float *probs, uint64 vocab,
//                         float temp, float topp, uint64 *rng_state)
//   x0=logits, x1=probs, x2=vocab, s0=temp, s1=topp, x3=rng_state -> x0=token
// 温度缩放 + softmax + xorshift64* + top-p 过滤采样（对齐参考 sample_top_p）。
    .global asm_sample_top_p
    .type   asm_sample_top_p, %function
asm_sample_top_p:
    stp     x29, x30, [sp, #-16]!
    stp     x19, x20, [sp, #-16]!
    stp     x21, x22, [sp, #-16]!
    stp     x23, x24, [sp, #-16]!
    str     s1, [sp, #-16]!          // 保存 topp
    mov     x19, x0                  // logits
    mov     x20, x1                  // probs
    mov     x21, x2                  // vocab
    mov     x22, x3                  // rng_state

    // 1) probs[i] = logits[i] * (1/temp)
    mov     w4, #0x3F800000
    fmov    s5, w4                   // 1.0
    fdiv    s5, s5, s0               // inv_temp
    mov     x4, xzr
1:
    cmp     x4, x21
    b.hs    2f
    ldr     s0, [x19, x4, lsl #2]
    fmul    s0, s0, s5
    str     s0, [x20, x4, lsl #2]
    add     x4, x4, #1
    b       1b
2:
    // 2) softmax(probs, vocab) —— 向量化（vocab 大，收益显著）
    mov     x0, x20
    mov     x1, x21
    bl      asm_softmax_neon

    // 3) xorshift64* -> u in [0,1)
    ldr     x0, [x22]
    lsr     x1, x0, #12
    eor     x0, x0, x1
    lsl     x1, x0, #25
    eor     x0, x0, x1
    lsr     x1, x0, #27
    eor     x0, x0, x1
    str     x0, [x22]
    ldr     x1, =0x2545F4914F6CDD1D
    mul     x0, x0, x1
    lsr     x0, x0, #40             // [0, 2^24)
    ucvtf   s0, x0
    adrp    x9, f_inv_2p24
    add     x9, x9, :lo12:f_inv_2p24
    ldr     s1, [x9]
    fmul    s0, s0, s1              // u in [0,1)

    // 4) top-p
    ldr     s1, [sp]                // topp
    ldr     w4, =0x3F7FBE77         // 0.9999f
    fmov    s2, w4
    fcmp    s1, s2
    b.ge    .Lfull_cdf

    ldr     s3, [x20]               // max_p = probs[0]
    mov     x4, #1
.Lmp_lp:
    cmp     x4, x21
    b.hs    .Lmp_done
    ldr     s4, [x20, x4, lsl #2]
    fmax    s3, s3, s4
    add     x4, x4, #1
    b       .Lmp_lp
.Lmp_done:
    mov     w4, #0x3F800000
    fmov    s4, w4
    fsub    s5, s4, s1              // 1 - topp
    fmul    s5, s3, s5              // threshold
    movi    d6, #0                  // kept_sum
    mov     x4, xzr
.Lsum_lp:
    cmp     x4, x21
    b.hs    .Lsum_done
    ldr     s7, [x20, x4, lsl #2]
    fcmp    s7, s5
    b.lt    .Lsum_skip
    fadd    s6, s6, s7
.Lsum_skip:
    add     x4, x4, #1
    b       .Lsum_lp
.Lsum_done:
    fmul    s0, s0, s6              // target = u * kept_sum
    movi    d6, #0                  // cum
    mov     x4, xzr
    mov     x5, xzr                 // last valid
.Lcdf_filt:
    cmp     x4, x21
    b.hs    .Lret_last
    ldr     s7, [x20, x4, lsl #2]
    fcmp    s7, s5
    b.lt    .Lcf_next
    mov     x5, x4
    fadd    s6, s6, s7
    fcmp    s6, s0
    b.ge    .Lret
.Lcf_next:
    add     x4, x4, #1
    b       .Lcdf_filt
.Lret_last:
    mov     x0, x5
    b       .Lsm_done
.Lret:
    mov     x0, x4
    b       .Lsm_done

.Lfull_cdf:
    movi    d6, #0
    mov     x4, xzr
.Lcdf_lp:
    cmp     x4, x21
    b.hs    .Lret_last
    ldr     s7, [x20, x4, lsl #2]
    fadd    s6, s6, s7
    fcmp    s6, s0
    b.ge    .Lret
    add     x4, x4, #1
    b       .Lcdf_lp
.Lsm_done:
    add     sp, sp, #16
    ldp     x23, x24, [sp], #16
    ldp     x21, x22, [sp], #16
    ldp     x19, x20, [sp], #16
    ldp     x29, x30, [sp], #16
    ret
    .size asm_sample_top_p, . - asm_sample_top_p


    .end