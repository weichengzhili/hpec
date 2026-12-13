# HPEC 嵌入式技术文档库

> 工业级嵌入式开发知识库，面向 **汽车域控、工业网关、高端 IoT 边缘节点、AI 边缘计算部署、工业机器人** 五大落地场景。
> 技术底座：**C / C++ / Rust** 三语言 + **RK3588 SoC、FPGA、Linux 内核（含 PREEMPT_RT）、边缘 AI** 四领域。
> 面向正式生产环境，非 Demo。按功能领域划分，每个功能点独立成模块，统一文档结构。

---

## 0. 系统问题链（总纲）

整个项目围绕一条**系统问题链**展开，而不是围绕概念分类展开。详见 [系统问题链](system/document-resource-management/系统问题链.md)；每个模块「解决什么问题、边界标准是什么、位于哪一环」，见 [模块问题定义](system/document-resource-management/模块问题定义.md)。

```text
物理真相 → 启动 → 可见性 → 控制 → 事件 → 数据 → 并发 → 资源 → 故障 → 证据 → 演进
```

每个领域、每个模块，都挂靠在这条链的某一环上。新增或修改任何模块前，先确认它在问题链上的位置和上下游依赖。

---

## 1. 目录组织

- **按功能领域划分**（不按语言/序号），共 **10 个领域、88 个功能模块**。
- 每个模块目录内包含两部分：
  - **设计文档**（`.md`）：模块定位、架构、接口、流程、权衡、KPI 等 12 章节。
  - **接口声明 / 资源清单**：C 用 `.h`、C++ 用 `.hpp`、Rust 用 `.rs`、FPGA 用 `.sv`；系统资源管理类模块使用 `.json` 清单作为机器可读接口。

```
HPEC/
├── memory/          # 内存管理（跨 C/C++/Rust）
├── concurrency/     # 并发、中断、实时（跨 C/C++/Rust）
├── driver/          # 设备驱动与外设（跨 C/C++/Rust）
├── boot/            # 启动引导
├── foundation/      # 语言基础与规范
├── platform/        # RK3588 平台
├── kernel/          # Linux 内核
├── fpga/            # FPGA 逻辑
├── ai/              # 边缘 AI
└── system/          # 场景集成与系统资源
```

## 1.1 C 接口命名与命名空间规范

所有对外 C 接口（头文件中的宏、枚举常量、类型、函数）遵循统一前缀约定，避免与 Linux 内核头、libc 及第三方 RTOS 污染命名空间：

- **状态码**：全项目唯一枚举 `hpec_status_t`，定义于 `foundation/status/include/hpec_status.h`；各模块 `hpec_<module>_status_t` 为其别名，枚举值统一 `HPEC_E*`。
- **枚举常量 / 宏**：统一 `HPEC_` 前缀，模块内再细分如 `HPEC_DMA_*`、`HPEC_SCHED_*`、`HPEC_PREEMPT_*`、`HPEC_BIO_*`、`HPEC_RES_*`、`HPEC_BIT*`。
- **平台模块**：可叠加平台前缀，如 `rk3588_` / `RK3588_`。
- **类型**：规范名带 `hpec_` 或模块前缀；被替换的旧短名（如 `u8_t`、`BIT`）仅作为兼容别名保留，新代码不得使用。
- **兼容别名**：迁移期保留旧名映射到新名，**仅供既有代码编译通过**；新增代码一律使用规范名。
- **判定类接口**：返回状态码，结果通过 `bool *out` 输出，禁止用 `0/1` 双重语义（见 `security.h`、`mm.h`、`sched.h`）。

注册同名 Linux 风格 API（如 `spin_lock`）属刻意的“内核风格”设计，仅在 `kernel/` 内部使用，禁止与 `<linux/*.h>` 同时包含。

## 2. 领域总览

| 领域 | 模块数 | 说明 |
|------|--------|------|
| [memory](memory/README.md) | 6 | 内存模型、屏障、内存池、分配器、所有权、资源调度 |
| [concurrency](concurrency/README.md) | 6 | 临界区、状态机、RTOS、异步、RTIC |
| [driver](driver/README.md) | 3 | 寄存器编程、硬件抽象、PAC/HAL |
| [boot](boot/README.md) | 2 | 链接脚本与启动流程、纯汇编裸机 OS |
| [foundation](foundation/README.md) | 16 | 编译期计算、模板、RAII、错误处理、规范、调试、可移植、测试验证 |
| [platform](platform/README.md) | 13 | SoC 架构、启动、时钟电源、NPU、多媒体、驱动 |
| [kernel](kernel/README.md) | 15 | 调度、内存、中断、锁、驱动、实时、安全 |
| [fpga](fpga/README.md) | 12 | RTL、时序、CDC、FIFO、AXI、DSP、验证 |
| [ai](ai/README.md) | 9 | 量化、NPU 运行时、框架、视觉、MLOps |
| [system](system/README.md) | 6 | 场景集成方案、文档资源管理 |

## 3. 统一模块文档结构

每个模块的 `.md` 设计文档包含以下章节：

1. 模块定位与目标
2. 需求与约束
3. 架构设计
4. 接口设计
5. 关键流程与时序
6. 设计决策与权衡
7. 性能指标（KPI）
8. 可靠性设计
9. 安全设计
10. 测试与验证策略
11. 集成与部署
12. 参考资料 + 关联模块

## 4. 五大场景与技术映射

| 场景 | 核心诉求 | 依赖领域 |
|------|----------|----------|
| 汽车域控 | 功能安全/信息安全、实时、OTA | kernel、platform、foundation、ai |
| 工业网关 | 多协议、边缘计算、TSN、可靠 | kernel、platform、fpga、concurrency |
| IoT 边缘节点 | 边缘推理、低功耗、无线 | platform、ai、foundation |
| AI 边缘部署 | 量化、NPU、视觉、MLOps | ai、platform、kernel |
| 工业机器人 | 运动控制、实时、EtherCAT、安全 | kernel、fpga、platform、ai |

## 5. 模块依赖关系

```
            ┌──────────────────────────────────────────┐
            │   system（系统级整合）                     │
            │ 汽车域控/工业网关/IoT边缘/AI部署/工业机器人 │
            └──────────────────┬───────────────────────┘
                               │
   ┌───────────┬───────────────┼───────────────┬───────────┐
   ▼           ▼               ▼               ▼           ▼
 platform      fpga          kernel           ai
   │           │               │               │
   └───────────┴───────────────┴───────────────┘
               │  语言/基础基座
   ┌───────────┴───────────────────────────────┐
   │ memory · concurrency · driver ·            │
   │ boot · foundation                          │
   └────────────────────────────────────────────┘
```

- **语言/基础层**（memory、concurrency、driver、boot、foundation）是基座。
- **平台/领域层**（platform、fpga、kernel、ai）构建于基座之上。
- **system** 将各领域模块做系统级整合。

## 6. 构建、测试与运行

项目提供顶层 `CMakeLists.txt` + `CMakePresets.json`，覆盖主机单测、交叉编译与 QEMU 模拟。

### 6.1 预设

| 预设 | 说明 |
|------|------|
| `host-debug` | 主机 Debug，L0/L1 单测 |
| `host-release` | 主机 Release + 严格警告 |
| `host-asan` | 主机 + ASan/UBSan（不支持时自动降级） |
| `host-hw` | RMW 策略：C 硬件别名 > B 原子 > A 临界区 |
| `host-atomic` | RMW 策略：B 原子 > A 临界区 |
| `host-critical` | RMW 策略：仅 A 临界区 |
| `arm-mcu` | Cortex-M3 QEMU 固件（L3） |
| `riscv32` | RISC-V 交叉编译探针 |

### 6.2 常用命令

```bash
# 环境自检
powershell -ExecutionPolicy Bypass -File scripts\check-env.ps1

# 主机单测（L0/L1）
cmake --preset host-debug
cmake --build --preset host-debug
ctest --preset host-debug

# 含 QEMU 的一键验证（L0/L1/L3）
powershell -ExecutionPolicy Bypass -File scripts\run-tests.ps1 -WithQemu

# L2 编译产物检查（无函数调用）
powershell -ExecutionPolicy Bypass -File scripts\l2-check.ps1
```

### 6.3 在 IDE 中运行（L3）

ARM 固件不能在主机直接执行，已为每个固件自动生成 `run_*` 目标（内部调用 QEMU）。

1. CMake 工具窗口选择 `arm-mcu` 预设并 Reload。
2. 运行方式任选：
   - 右键 CMake 目标 `run_driver_bit_register_firmware_qemu` → Run；
   - 或 `Run → Edit Configurations → + → CTest`，Target 选 `build/arm-mcu`，运行 `driver_bit_register_firmware_qemu_run`。

目标名由模块路径自动生成，新增固件无需手动添加运行配置。

### 6.4 目录分工

| 位置 | 内容 |
|------|------|
| `cmake/` | 工具链文件、警告/Sanitizer 策略、模块测试自动注册 |
| `verify/platforms/<arch>/` | 跨模块复用的启动代码、链接脚本、semihosting |
| `<module>/tests/` | 该模块自己的 L0/L1 用例与 L3 固件业务逻辑 |
| `scripts/` | 环境自检、分层测试、L2 检查 |

完整环境搭建、版本锁定与工具链安装方式见 [编译环境与依赖](编译环境与依赖.md)，分层验证模型见 [测试与验证策略](foundation/test-verify/测试与验证策略.md)，验证基础设施见 [verify/README](verify/README.md)。
