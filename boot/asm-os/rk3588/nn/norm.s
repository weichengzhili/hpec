// nn/norm.s
    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_rmsnorm ============================
// void asm_rmsnorm(float *out, const float *x, const float *w, uint64 n, float eps)
//   x0=out, x1=x, x2=w, x3=n, s0=eps
// out[i] = x[i] * (1/sqrt(mean(x^2)+eps)) * w[i]
    .global asm_rmsnorm
    .type   asm_rmsnorm, %function
asm_rmsnorm:
    movi    v4.4s, #0              // sum = 0
    mov     x4, x3
    lsr     x4, x4, #2             // n/4
    mov     x5, x1
1:
    cbz     x4, 2f
    ld1     {v0.4s}, [x5], #16
    fmul    v1.4s, v0.4s, v0.4s
    fadd    v4.4s, v4.4s, v1.4s
    subs    x4, x4, #1
    b.ne    1b
2:
    faddp   v4.4s, v4.4s, v4.4s
    faddp   v4.4s, v4.4s, v4.4s

    ucvtf   s5, x3                 // n -> f32
    fdiv    s5, s4, s5             // mean
    fadd    s5, s5, s0             // + eps
    fsqrt   s6, s5
    mov     w6, #0x3F800000
    fmov    s7, w6                 // 1.0
    fdiv    s6, s7, s6             // rms = 1/sqrt(...)
    dup     v6.4s, v6.s[0]

    mov     x4, x3
    lsr     x4, x4, #2
    mov     x5, x1                 // x
    mov     x6, x2                 // w
    mov     x7, x0                 // out
3:
    cbz     x4, 4f
    ld1     {v0.4s}, [x5], #16
    ld1     {v2.4s}, [x6], #16
    fmul    v0.4s, v0.4s, v6.4s
    fmul    v0.4s, v0.4s, v2.4s
    st1     {v0.4s}, [x7], #16
    subs    x4, x4, #1
    b.ne    3b
4:
    ret
    .size asm_rmsnorm, . - asm_rmsnorm


    .end