#!/usr/bin/env python3
"""
export_deepseek.py — DeepSeek-V2/V3 (MLA + DeepSeekMoE) 权重导出骨架。

把 HuggingFace safetensors 的 DeepSeek 权重，导出为扩展 .asmbin：
  - 128 字节标准头（与 llm.asm export_weights.py 对齐）
  - 扩展头（128..256）：MLA/MoE 参数（kv_lora_rank/q_lora_rank/.../expert_stride）
  - 每层权重（MLA 低秩矩阵 + MoE router + shared/expert FFN），Q8_0 量化

本脚本为骨架，量化与布局已定义；完整数值对齐需在板卡侧与 HF 参考逐层对比。
"""

import struct, json, os
import numpy as np

MAGIC = b"ASML"
HEADER_SIZE = 128
EXT_HEADER_SIZE = 128          # 扩展头 128 字节，紧跟标准头
FLAG_MLA = 16
FLAG_MOE = 32
FLAG_ROPE_INTERLEAVED = 8
FLAG_FP16_SCALES = 4


def align64(n: int) -> int:
    return (n + 63) & ~63


def quantize_q8_0_row_split(w: np.ndarray, scale_dtype: str = "fp16") -> bytes:
    """复用参考项目的 per-row Q8_0：每行 [K int8][K/32 个 scale]。"""
    M, K = w.shape
    nb = K // 32
    blocks = w.reshape(M, nb, 32).astype(np.float32)
    amax = np.max(np.abs(blocks), axis=2)
    scale_f32 = np.where(amax > 0, amax / 127.0, 0.0).astype(np.float32)
    if scale_dtype == "fp16":
        scale_f16 = scale_f32.astype(np.float16)
        inv = np.where(scale_f16.astype(np.float32) > 0,
                       1.0 / scale_f16.astype(np.float32), 0.0).astype(np.float32)
        q = np.clip(np.rint(blocks * inv[:, :, None]), -127, 127).astype(np.int8)
        s = scale_f16.astype("<f2").view(np.uint8).reshape(M, nb * 2)
    else:
        inv = np.where(scale_f32 > 0, 1.0 / scale_f32, 0.0).astype(np.float32)
        q = np.clip(np.rint(blocks * inv[:, :, None]), -127, 127).astype(np.int8)
        s = scale_f32.astype("<f4").view(np.uint8).reshape(M, nb * 4)
    return np.concatenate([q.reshape(M, K).view(np.uint8), s], axis=1).tobytes()


def row_stride(K: int, scale_dtype: str) -> int:
    return K + (K // 32) * (2 if scale_dtype == "fp16" else 4)


def write_q8_0(f, mat: np.ndarray, scale_dtype: str):
    """写一个 Q8_0 矩阵（pad64 对齐），返回字节数。"""
    data = quantize_q8_0_row_split(mat, scale_dtype)
    f.write(data)
    pad = align64(len(data)) - len(data)
    if pad:
        f.write(b"\x00" * pad)
    return align64(len(data))


def export_model(cfg, safetensors_path, out_path, scale_dtype="fp16"):
    """骨架：按 cfg 写出 MLA/MoE 布局。"""
    dim = int(cfg["hidden_size"])
    n_layers = int(cfg["num_hidden_layers"])
    kv_lora_rank = int(cfg.get("kv_lora_rank", 512))
    q_lora_rank = int(cfg.get("q_lora_rank", 1536))
    qk_nope_head_dim = int(cfg.get("qk_nope_head_dim", 128))
    qk_rope_head_dim = int(cfg.get("qk_rope_head_dim", 64))
    v_head_dim = int(cfg.get("v_head_dim", 128))
    n_heads = int(cfg["num_attention_heads"])
    n_experts = int(cfg.get("n_routed_experts", 256))
    n_shared = int(cfg.get("n_shared_experts", 1))
    top_k = int(cfg.get("num_experts_per_tok", 8))
    inter = int(cfg.get("moe_intermediate_size", 0)) or int(cfg["intermediate_size"])

    flags = FLAG_MLA | FLAG_MOE | FLAG_ROPE_INTERLEAVED
    flags |= FLAG_FP16_SCALES if scale_dtype == "fp16" else 0

    with open(out_path, "wb") as f:
        f.write(b"\x00" * HEADER_SIZE)

        # 扩展头（128..256）：MLA/MoE 参数
        ext = struct.pack(
            "<8I2IQ", kv_lora_rank, q_lora_rank, n_heads * qk_nope_head_dim,
            qk_rope_head_dim, v_head_dim, n_experts, n_shared, top_k,
            0, 0
        )
        f.write(ext.ljust(EXT_HEADER_SIZE, b"\x00"))

        # 每层（骨架：仅写布局顺序，实际需从 safetensors 读各张量）
        layer_stride = 0
        for l in range(n_layers):
            start = f.tell()
            # MLA: W_DKV[kv_lora_rank,dim] W_UK[qk_nope*dim? ...] 等
            # MoE: router[n_experts,dim] + shared(3) + N experts(3)
            # 此处按布局写出占位；实际张量读取见完整实现
            expert_stride = align64(
                inter * row_stride(dim, scale_dtype) * 2 +
                dim * row_stride(inter, scale_dtype))
            # （占位：写入各矩阵需 read_tensor + write_q8_0）
            end = f.tell()
            if l == 0:
                layer_stride = end - start

        # 回填标准头（含 flags）与扩展头中的 expert_stride
        f.seek(0)
        f.write(MAGIC)
        f.write(struct.pack("<I", 2))
        f.write(struct.pack("<I", dim))
        f.write(struct.pack("<I", inter))
        f.write(struct.pack("<I", n_layers))
        f.write(struct.pack("<I", n_heads))
        f.write(struct.pack("<I", n_heads))  # n_kv_heads（MLA 用 MHA）
        f.write(struct.pack("<I", qk_nope_head_dim + qk_rope_head_dim))
        f.write(struct.pack("<I", cfg.get("vocab_size", 102400)))
        f.write(struct.pack("<I", cfg.get("max_position_embeddings", 163840)))
        f.write(struct.pack("<f", float(cfg.get("rms_norm_eps", 1e-6))))
        f.write(struct.pack("<f", float(cfg.get("rope_theta", 10000.0))))
        f.seek(56)
        f.write(struct.pack("<I", flags))
        f.seek(88)
        f.write(struct.pack("<Q", layer_stride))
        # 扩展头 expert_stride
        f.seek(HEADER_SIZE + 40)
        f.write(struct.pack("<Q", expert_stride))

    print(f"exported skeleton -> {out_path} (layer_stride={layer_stride}, "
          f"expert_stride={expert_stride})")


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", required=True)
    ap.add_argument("--safetensors", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    with open(args.config) as fh:
        cfg = json.load(fh)
    export_model(cfg, args.safetensors, args.out)
