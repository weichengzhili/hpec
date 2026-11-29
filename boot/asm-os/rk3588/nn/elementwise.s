// nn/elementwise.s
    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_silu_mul ============================
// void asm_silu_mul(float *gate_inout, const float *up, uint64 n)
// gate = gate * sigmoid(gate) * up    (SwiGLU 激活, 逐元素)
    .global asm_silu_mul
    .type   asm_silu_mul, %function
asm_silu_mul:
    stp     x29, x30, [sp, #-16]!
    mov     x3, x2
    mov     w6, #0x3F800000
    fmov    s6, w6                 // one = 1.0
1:
    cbz     x3, 2f
    ldr     s4, [x0]               // g
    fneg    s0, s4
    bl      asm_expf               // s0 = exp(-g)
    fadd    s1, s6, s0             // 1 + e^-g
    fdiv    s1, s6, s1             // sigmoid
    ldr     s3, [x1], #4           // up
    fmul    s5, s4, s1             // g*sigmoid
    fmul    s5, s5, s3             // *up
    str     s5, [x0], #4
    subs    x3, x3, #1
    b.ne    1b
2:
    ldp     x29, x30, [sp], #16
    ret
    .size asm_silu_mul, . - asm_silu_mul


// ============================ asm_vec_add ============================
// void asm_vec_add(float *dst_inout, const float *src, uint64 n)
    .global asm_vec_add
    .type   asm_vec_add, %function
asm_vec_add:
    mov     x3, x2
    lsr     x3, x3, #2
1:
    cbz     x3, 2f
    ld1     {v0.4s}, [x0]
    ld1     {v1.4s}, [x1], #16
    fadd    v0.4s, v0.4s, v1.4s
    st1     {v0.4s}, [x0], #16
    subs    x3, x3, #1
    b.ne    1b
2:
    ret
    .size asm_vec_add, . - asm_vec_add


// ============================ asm_saxpy ============================
// void asm_saxpy(float *dst, const float *src, uint64 n, float a)
//   x0=dst, x1=src, x2=n, s0=a   ; dst[i] += a * src[i]
    .global asm_saxpy
    .type   asm_saxpy, %function
asm_saxpy:
    dup     v4.4s, v0.s[0]
    mov     x3, x2
    lsr     x3, x3, #2
1:
    cbz     x3, 2f
    ld1     {v1.4s}, [x1], #16
    ld1     {v2.4s}, [x0]
    fmla    v2.4s, v1.4s, v4.4s
    st1     {v2.4s}, [x0], #16
    subs    x3, x3, #1
    b.ne    1b
2:
    ret
    .size asm_saxpy, . - asm_saxpy


    .end