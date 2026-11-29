// nn/rope.s
    .arch armv8.2-a+fp16+dotprod
    .include "asm_common.inc"
    .text

// ============================ asm_init_rope_freqs ============================
// void asm_init_rope_freqs(float *inv_freq, uint64 dim, float theta)
//   x0=out, x1=dim, s0=theta
// inv_freq[i] = theta^(-2i/dim)  (等比数列, ratio = exp(-2*ln(theta)/dim))
    .global asm_init_rope_freqs
    .type   asm_init_rope_freqs, %function
asm_init_rope_freqs:
    stp     x29, x30, [sp, #-16]!
    mov     x3, x1
    lsr     x3, x3, #1              // half
    bl      asm_logf                // s0 = ln(theta)
    mov     w6, #0x40000000
    fmov    s5, w6                  // 2.0
    fmul    s0, s0, s5
    ucvtf   s5, x1                  // dim
    fdiv    s0, s0, s5
    fneg    s0, s0
    bl      asm_expf                // s0 = ratio
    mov     w6, #0x3F800000
    fmov    s5, w6                  // freq = 1.0
    mov     x4, xzr
1:
    cmp     x4, x3
    b.hs    2f
    str     s5, [x0, x4, lsl #2]
    fmul    s5, s5, s0
    add     x4, x4, #1
    b       1b
2:
    ldp     x29, x30, [sp], #16
    ret
    .size asm_init_rope_freqs, . - asm_init_rope_freqs


// ============================ asm_compute_rope_cs ============================
// void asm_compute_rope_cs(float *cos, float *sin, const float *inv_freq,
//                          uint64 half_dim, uint64 pos)
//   x0=cos, x1=sin, x2=inv_freq, x3=half_dim, x4=pos
    .global asm_compute_rope_cs
    .type   asm_compute_rope_cs, %function
asm_compute_rope_cs:
    stp     x29, x30, [sp, #-16]!
    mov     x5, xzr
1:
    cmp     x5, x3
    b.hs    2f
    ldr     s0, [x2, x5, lsl #2]    // inv_freq[i]
    ucvtf   s1, x4                  // pos -> f32
    fmul    s0, s0, s1              // angle
    bl      asm_sincosf             // s0=sin, s1=cos
    str     s1, [x0, x5, lsl #2]
    str     s0, [x1, x5, lsl #2]
    add     x5, x5, #1
    b       1b
2:
    ldp     x29, x30, [sp], #16
    ret
    .size asm_compute_rope_cs, . - asm_compute_rope_cs


// ============================ asm_rope_apply ============================
// void asm_rope_apply(float *vec, const float *cos, const float *sin,
//                     uint64 n_heads, uint64 head_dim)
//   x0=vec, x1=cos, x2=sin, x3=n_heads, x4=head_dim
// NeoX split-half：对每个 head，half=head_dim/2，i in [0,half):
//   (v[i], v[i+half]) 做二维旋转。
    .global asm_rope_apply
    .type   asm_rope_apply, %function
asm_rope_apply:
    lsr     x5, x4, #1              // half
    mov     x6, xzr                 // h
1:
    cmp     x6, x3
    b.hs    4f
    mul     x7, x6, x4
    lsl     x7, x7, #2
    add     x7, x0, x7              // head_base
    mov     x8, xzr                 // i
2:
    cmp     x8, x5
    b.hs    3f
    ldr     s0, [x7, x8, lsl #2]    // a
    add     x9, x8, x5
    ldr     s1, [x7, x9, lsl #2]    // b
    ldr     s2, [x1, x8, lsl #2]    // cos
    ldr     s3, [x2, x8, lsl #2]    // sin
    fmul    s4, s0, s2
    fmul    s5, s1, s3
    fsub    s4, s4, s5              // a*cos - b*sin
    fmul    s5, s0, s3
    fmul    s6, s1, s2
    fadd    s5, s5, s6              // a*sin + b*cos
    str     s4, [x7, x8, lsl #2]
    str     s5, [x7, x9, lsl #2]
    add     x8, x8, #1
    b       2b
3:
    add     x6, x6, #1
    b       1b
4:
    ret
    .size asm_rope_apply, . - asm_rope_apply


// ============================ asm_rope_apply_interleaved ============================
// void asm_rope_apply_interleaved(float *vec, const float *cos, const float *sin,
//                                 uint64 n_heads, uint64 head_dim)
//   x0=vec, x1=cos, x2=sin, x3=n_heads, x4=head_dim
// standard interleaved RoPE（DeepSeek）：对每 head，i in [0,half):
//   旋转 (v[2i], v[2i+1])。
    .global asm_rope_apply_interleaved
    .type   asm_rope_apply_interleaved, %function
asm_rope_apply_interleaved:
    lsr     x5, x4, #1              // half
    mov     x6, xzr                 // h
1:
    cmp     x6, x3
    b.hs    4f
    mul     x7, x6, x4
    lsl     x7, x7, #2
    add     x7, x0, x7              // head_base
    mov     x8, xzr                 // i
2:
    cmp     x8, x5
    b.hs    3f
    lsl     x9, x8, #1              // 2i
    ldr     s0, [x7, x9, lsl #2]    // a = v[2i]
    add     x10, x9, #1
    ldr     s1, [x7, x10, lsl #2]   // b = v[2i+1]
    ldr     s2, [x1, x8, lsl #2]    // cos
    ldr     s3, [x2, x8, lsl #2]    // sin
    fmul    s4, s0, s2
    fmul    s5, s1, s3
    fsub    s4, s4, s5
    fmul    s5, s0, s3
    fmul    s6, s1, s2
    fadd    s5, s5, s6
    str     s4, [x7, x9, lsl #2]
    str     s5, [x7, x10, lsl #2]
    add     x8, x8, #1
    b       2b
3:
    add     x6, x6, #1
    b       1b
4:
    ret
    .size asm_rope_apply_interleaved, . - asm_rope_apply_interleaved


// ============================ asm_rope_apply_2d ============================
// void asm_rope_apply_2d(float *vec, const float *cos, const float *sin, uint64 half_dim)
//   x0=vec, x1=cos, x2=sin, x3=half_dim (元素对数量)
// 对每对 (a,b): a' = a*cos - b*sin ; b' = a*sin + b*cos   (NeoX 半区旋转)
    .global asm_rope_apply_2d
    .type   asm_rope_apply_2d, %function
asm_rope_apply_2d:
    mov     x4, x3
1:
    cbz     x4, 2f
    ldr     s0, [x0]               // a
    ldr     s1, [x0, #4]           // b
    ldr     s2, [x1], #4           // cos
    ldr     s3, [x2], #4           // sin
    fmul    s4, s0, s2
    fmul    s5, s1, s3
    fsub    s4, s4, s5             // a*cos - b*sin
    fmul    s5, s0, s3
    fmul    s6, s1, s2
    fadd    s5, s5, s6             // a*sin + b*cos
    str     s4, [x0], #4
    str     s5, [x0], #4
    subs    x4, x4, #1
    b.ne    1b
2:
    ret
    .size asm_rope_apply_2d, . - asm_rope_apply_2d


    .end