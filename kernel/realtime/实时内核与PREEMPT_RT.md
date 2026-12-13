# 实时内核与 PREEMPT_RT

> 模块目录：`workspace/kernel/realtime/` · 接口文件：`include/realtime.h`

## 0. 问题定位

- **解决什么问题**：完全抢占 + 中断线程化如何保证实时任务的确定性延迟。
- **边界标准**：
  1. 中断延迟/抢占延迟有测量上界（度量项）。
  2. 中断线程化后，硬中断只做必要工作（硬约束）。
  3. 实时任务抖动满足预算（度量项）。
- **系统位置**：环 7；`scheduler`、`irq` → 本模块 → `scheduler`。

## 1. 模块定位与目标
建立 Linux 实时能力方案：PREEMPT_RT 完全抢占内核、实时调度、中断线程化、优先级继承，实现有界延迟的硬实时/软实时应用。

**服务场景**：工业机器人运动控制、汽车域控实时任务、网关实时控制环。

## 2. 需求与约束
| 类别 | 要求 |
|------|------|
| 抢占 | 完全抢占（PREEMPT_RT） |
| 调度 | SCHED_FIFO/RR/DEADLINE |
| 约束 | 最坏延迟需有界、可测量 |

## 3. 架构设计

### 3.1 PREEMPT_RT 关键特性
| 特性 | 说明 |
|------|------|
| 完全抢占 | 内核态几乎处处可抢占 |
| 中断线程化 | 中断处理为内核线程 |
| 自旋锁 → rt_mutex | 可睡眠、优先级继承 |
| 高精度时钟 | hrtimer |

### 3.2 实时调优
- CPU 隔离（isolcpus）给实时任务。
- 禁用中断合并/电源管理对实时核影响。
- 实时任务绑定专用核 + 高优先级。

## 4. 接口设计

| 接口 | 说明 |
|------|------|
| `preempt_model_t` | 抢占模型 |
| `preempt_get_model()/enable_rt()/disable_rt()` | 切换前必须由平台确认支持，否则 `ENOSYS` |
| `irq_force_threaded()` | 委托 `irq_set_threaded()`；无线程化 handler 返回 `ENOSYS` |
| `rt_isolate_cpu()/unisolate_cpu()` | 委托 `scheduler` 的隔离接口 |
| `hrtimer_start()/cancel()/active()` | 定时器注册表（32 项）；过期时间已过返回 `EINVAL` |
| `latency_measure_start()/stop_ns()` | 单实例延迟测量，嵌套启动计错误 |
| `rt_set_latency_budget()/rt_latency_max_ns()/rt_latency_violations()` | 延迟预算与超限统计 |

### 4.1 实现要点

- 抢占模型是显式状态：平台不支持时保持 `PREEMPT_NONE` 并返回 `ENOSYS`，不假装生效。
- hrtimer 以调用方指针为键登记，取消未激活定时器返回 `ENOENT`，重复取消不静默成功。
- 延迟测量时钟回退计入 `rt_measure_errors()`，不产生负值或伪造结果。

### 4.2 平台钩子

| 钩子 | 说明 |
|------|------|
| `hpec_rt_kernel_supports_rt()` | 内核是否具备 RT 能力 |
| `hpec_rt_now_ns()` | 单调纳秒时钟 |
| `hpec_rt_hrtimer_program()/hpec_rt_hrtimer_cancel()` | 高精度定时器落地 |
| `hpec_rt_latency_violation()` | 超预算上报 |
| `hpec_rt_fatal()` | 状态机不一致时终止 |

## 5. 关键流程与时序
实时任务就绪 → 抢占当前 → 立即运行。中断线程化后中断处理可被更高优先级实时任务抢占，延迟有界。

## 6. 设计决策与权衡
| 决策点 | 选择 | 备选 | 理由 |
|--------|------|------|------|
| 内核 | PREEMPT_RT | 标准 | 完全抢占 |
| 隔离 | 实时核专用 | 共享 | 确定性 |
| 中断 | 线程化 | 原生 | 优先级可调 |

## 7. 性能指标（KPI）
- 最坏/最大调度延迟（cyclictest 量化，如 < 100µs）。
- 抖动（jitter）。

## 8. 可靠性设计
- 优先级继承防反转（见 lock）。
- 实时任务隔离防干扰。

## 9. 安全设计
- 实时任务资源限制防抢占风暴。

## 10. 测试与验证策略
- cyclictest 延迟/抖动测试。
- 高负载下实时性保持测试。

## 11. 集成与部署
- 实时内核与调优配置版本化。

## 12. 参考资料
- PREEMPT_RT 项目文档。
- 实时 Linux 调优指南。

## 关联模块
- `kernel/scheduler`：实时调度。
- `kernel/lock`：rt_mutex。
- `system/robot`：运动控制实时应用。
