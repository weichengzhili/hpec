// ============================================================================
// asm_common.inc — RK3588 汇编计算库 ABI 契约（模型无关）
//
// 所有模型通过 .asmbin 头 128 字节的参数自描述，库按参数动态配置，
// 不写死任何具体架构（Qwen3-0.6B 只是首个适配实例）。
// ============================================================================

// ---- .asmbin 文件头偏移（128 字节，与 llm.asm export_weights.py 对齐）----
.set HDR_MAGIC,          0
.set HDR_VERSION,        4
.set HDR_DIM,            8
.set HDR_HIDDEN_DIM,     12
.set HDR_N_LAYERS,       16
.set HDR_N_HEADS,        20
.set HDR_N_KV_HEADS,     24
.set HDR_HEAD_DIM,       28
.set HDR_VOCAB_SIZE,     32
.set HDR_MAX_SEQ_LEN,    36
.set HDR_RMS_EPS,        40
.set HDR_ROPE_THETA,     44
.set HDR_EOS_1,          48
.set HDR_EOS_2,          52
.set HDR_HT_MASK,        56
.set HDR_FLAGS,          60
.set HDR_OFF_TOKENIZER,  64
.set HDR_OFF_EMBED,      72
.set HDR_OFF_LAYERS,     80
.set HDR_LAYER_STRIDE,   88
.set HDR_OFF_FINAL_NORM, 96
.set HDR_FILE_SIZE,      104

.set HDR_FLAG_TIED_EMB,  1
.set HDR_FLAG_QK_NORM,   2
.set HDR_FLAG_FP16_SCALES, 4
.set HDR_FLAG_ROPE_INTERLEAVED, 8
.set HDR_FLAG_MLA,       16
.set HDR_FLAG_MOE,       32

// ---- tokenizer 段偏移（相对 off_tokenizer）----
.set TOKH_OFF_B2T,       0
.set TOKH_OFF_OFFSETS,   8
.set TOKH_OFF_BYTES,     16
.set TOKH_OFF_HT,        24

// ---- 运行时上下文 g_ctx 偏移（模型无关，模型加载时填充）----
// 每个字段 8 字节对齐；标量存低 32 位，指针存 64 位。
.set CTX_DIM,            0
.set CTX_HIDDEN_DIM,     8
.set CTX_N_LAYERS,       16
.set CTX_N_HEADS,        24
.set CTX_N_KV_HEADS,     32
.set CTX_HEAD_DIM,       40
.set CTX_Q_DIM,          48
.set CTX_KV_DIM,         56
.set CTX_VOCAB_SIZE,     64
.set CTX_MAX_SEQ,        72
.set CTX_LAYER_STRIDE,   80
.set CTX_HT_MASK,        88
.set CTX_EOS_1,          96
.set CTX_EOS_2,          104
.set CTX_RMS_EPS,        112     // float32
.set CTX_ROPE_THETA,     120     // float32
.set CTX_EMB_PTR,        128
.set CTX_LAYERS_PTR,     136
.set CTX_FINAL_NORM_PTR, 144
.set CTX_B2T_PTR,        152
.set CTX_TOK_OFFS_PTR,   160
.set CTX_TOK_BYTES_PTR,  168
.set CTX_HT_PTR,         176
.set CTX_FP16_SCALES,    184     // uint32: 0=v1 fp32, 1=v2 fp16
.set CTX_SCALE_SHIFT,    192     // uint32: 3=v1, 4=v2 (K>>shift)
// scratch 缓冲指针（模型加载时按 MAX_* 分配）
.set CTX_BUF_X,          200
.set CTX_BUF_XB,         208
.set CTX_BUF_Q,          216
.set CTX_BUF_K,          224
.set CTX_BUF_V,          232
.set CTX_BUF_ATT_OUT,    240
.set CTX_BUF_ATT_SCR,    248
.set CTX_BUF_GATE,       256
.set CTX_BUF_UP,         264
.set CTX_BUF_LOGITS,     272
.set CTX_BUF_COS,        280
.set CTX_BUF_SIN,        288
.set CTX_BUF_INV_FREQ,   296
.set CTX_K_CACHE_PTR,    304
.set CTX_V_CACHE_PTR,    312
.set CTX_BUF_PROBS,      320
.set CTX_HAS_QK_NORM,    328     // uint32: 1=有 QK-Norm（Qwen3），0=无（DeepSeek 标准架构）
.set CTX_ROPE_INTERLEAVED, 336   // uint32: 1=interleaved RoPE，0=NeoX split-half
.set CTX_KV_LORA_RANK,   344     // uint32: MLA c_KV 低秩维
.set CTX_Q_LORA_RANK,    352     // uint32: MLA c_Q 低秩维
.set CTX_QK_NOPE_DIM,    360     // uint32: n_heads * qk_nope_head_dim
.set CTX_QK_ROPE_DIM,    368     // uint32: qk_rope_head_dim（shared）
.set CTX_V_HEAD_DIM,     376     // uint32: MLA value head dim
.set CTX_N_EXPERTS,      384     // uint32: MoE routed experts 数
.set CTX_N_SHARED,       392     // uint32: MoE shared experts 数
.set CTX_TOP_K,          400     // uint32: MoE 每 token 激活 expert 数
.set CTX_HAS_MLA,        408     // uint32: 1=MLA 注意力
.set CTX_HAS_MOE,        416     // uint32: 1=MoE FFN
.set CTX_EXPERT_STRIDE,  424     // uint64: 单个 expert 权重字节跨度
.set CTX_SIZE,           432

// ---- 静态缓冲上限（覆盖 Qwen3-0.6B 及更大模型，按需调整）----
.set MAX_DIM,            4096
.set MAX_HIDDEN,         16384
.set MAX_Q,              4096
.set MAX_KV,             2048
.set MAX_VOCAB,          200000
.set MAX_SEQ_BUF,        1024
.set MAX_LAYERS,         64

// ---- Qwen3 聊天模板特殊 token（库通用，可在模型头覆盖 EOS）----
.set TOK_ENDOFTEXT,      151643
.set TOK_IM_START,       151644
.set TOK_IM_END,         151645
.set TOK_THINK_START,    151667
.set TOK_THINK_END,      151668
.set TOK_USER,           872
.set TOK_ASSISTANT,      77091
.set TOK_NL,             198
.set TOK_NL2,            271

// ---- tokenizer merge 哈希表 ----
.set HT_EMPTY_RANK,      0xFFFFFFFF
.set HT_SHIFT,           45
.set FIB_MULT_64,        0x9E3779B97F4A7C15

// ---- 限制 ----
.set MAX_SEQ,            8192
