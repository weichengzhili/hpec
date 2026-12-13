# DMA 与缓存一致性

> 模块目录：`workspace/kernel/dma/` · 接口文件：`include/dma.h`

## 0. 问题定位

- **解决什么问题**：内核态 DMA buffer 的映射、cache 一致性、IOMMU 配置如何保证设备访问正确内存。
- **边界标准**：
  1. DMA buffer 用 DMA API 分配/映射，禁止裸物理地址（硬约束）。
  2. streaming DMA 的 direction 与 cache 操作一致（硬约束）。
  3. IOMMU 使设备只能访问授权内存，越权即 fault（硬约束）。
- **系统位置**：环 2；`memory-model`、`memory-barrier` → 本模块 → `platform/dma-engine`。

## 1. 模块定位与目标
建立内核 DMA 与缓存一致性管理方案：DMA API、一致性/流式映射、IOMMU/SMMU 保护，保证设备与 CPU 之间数据一致性，支撑高吞吐外设。

**服务场景**：RK3588 流媒体/AI 数据搬移、PCIe 设备 DMA、存储 DMA（与 platform/dma-engine 对应）。

## 2. 需求与约束
| 类别 | 要求 |
|------|------|
| 一致性 | DMA 与 CPU 缓存数据一致 |
| 映射 | 一致性/流式映射 |
| 约束 | 缓冲对齐、方向正确 |

## 3. 架构设计

### 3.1 DMA API
| 类型 | 说明 |
|------|------|
| 一致性映射 (coherent) | 自动一致性 |
| 流式映射 (streaming) | 手动 cache 同步 |
| scatter-gather | 非连续缓冲 |

### 3.2 IOMMU/SMMU
- 地址转换与设备访问隔离。
- 防设备越界访问内存。

## 4. 接口设计

| 接口 | 说明 |
|------|------|
| `dma_init()/hpec_dma_ops_install()` | 初始化与操作集注入 |
| `dma_dir_t` | 方向 |
| `dma_alloc_coherent/free_coherent()` | 一致性映射 |
| `dma_map_single/unmap_single()` | 流式映射 |
| `dma_sync_for_cpu/device()` | cache 同步 |
| `dma_sg_t` + `dma_map_sg()` | scatter-gather；返回 `hpec_dma_status_t`，映射条目数经 `*mapped` 输出 |
| `dma_unmap_sg()` | 取消 scatter-gather 映射 |
| `iommu_attach/detach/map/unmap()` | IOMMU，统一错误码；未安装 ops 返回 `ENOSYS` |

状态码统一别名到 `foundation/status/include/hpec_status.h`（`hpec_status_t`），所有模块共享同一错误码语义。

### 4.1 实现与平台钩子

- 所有 DMA 操作经 `hpec_dma_ops_t` 分派，默认 ops 复用 `kernel/mm` 并做恒等映射。
- 生产平台必须注入真实 ops，并提供 cache 一致性钩子：

```text
hpec_dma_cache_clean_range
hpec_dma_cache_invalidate_range
hpec_dma_cache_flush_range
```

- IOMMU 未安装时相关接口返回错误，不允许设备越权访问内存。

## 5. 关键流程与时序
分配缓冲 → 映射（cache 清理/无效化）→ 设备传输 → 同步 → CPU 访问。

## 6. 设计决策与权衡
| 决策点 | 选择 | 备选 | 理由 |
|--------|------|------|------|
| 映射 | 流式为主 | 一致性 | 灵活、开销可控 |
| 保护 | IOMMU | 无 | 隔离与安全 |
| 缓冲 | CMA 连续 | 离散 | 设备要求 |

## 7. 性能指标（KPI）
- DMA 吞吐、CPU 占用。
- 缓存一致性问题 = 0。

## 8. 可靠性设计
- 缓冲生命周期管理。
- DMA 错误检测。

## 9. 安全设计
- IOMMU 隔离设备 DMA 访问。

## 10. 测试与验证策略
- DMA 压力测试、一致性专项测试。

## 11. 集成与部署
- DMA 缓冲池与 IOMMU 配置。

## 12. 参考资料
- Linux DMA-API 文档。
- IOMMU 文档。

## 关联模块
- `platform/dma-engine`：RK3588 DMA 控制器。
- `memory/memory-barrier`：缓存操作底层。
- `kernel/mm`：CMA 连续内存。
