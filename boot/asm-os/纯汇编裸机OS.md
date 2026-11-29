# 纯汇编裸机 OS（Cortex-M3）

> 模块目录：`boot/asm-os/` · 目标：QEMU `lm3s6965evb` · 运行层级：L3

## 0. 问题定位

- **解决什么问题**：验证“从复位向量到多任务运行”的最小完整链路能否只靠汇编完成，并尽可能压掉 C 运行时、HAL、CMSIS、libc 和通用 OS 抽象层。
- **边界标准**：
  1. 复位后不经过 C 启动代码，直接完成 MSP、`.data`、`.bss` 初始化。
  2. 从 Flash 加载应用镜像到 RAM，并从 RAM 执行。
  3. SysTick 抢占、PendSV 上下文切换、SVC 主动让出可同时工作。
  4. QEMU 半主机退出码可用于 CTest 自动判定。
- **系统位置**：boot 领域，W1 原语层；概念上承接 `boot/startup`，硬件寄存器操作参考 `driver/bit-register`。

## 1. 模块定位与目标

这不是通用 POSIX 内核，而是**硬件直通型裸机内核样板**：

- 纯汇编（`.S`），无 C 源文件、无 libc、无 CMSIS。
- 直接操作 Cortex-M3 内核外设与 LM3S6965 UART 寄存器。
- 单核、固定优先级、时间片轮转、静态任务表。
- 目标是把“启动 → 初始化 → 加载 → 调度 → 运行 → 退出”压缩到约 1 KB 代码。

## 2. 需求与约束

| 类别 | 约束 |
|------|------|
| 架构 | ARMv7-M / Cortex-M3，Thumb-2 |
| 机器 | QEMU `lm3s6965evb` |
| 存储 | Flash 256 KB @ `0x00000000`，RAM 64 KB @ `0x20000000` |
| 运行时 | 无 C 运行时、无 libc、无动态内存 |
| 调度 | 3 个静态任务，SysTick 抢占 + SVC 协作让出 |
| 退出 | ARM 半主机 `SYS_EXIT_EXTENDED`，供 CTest 判定 |
| 隔离 | 当前无 MPU/MMU 任务隔离，属于可信单地址空间模型 |

## 3. 架构设计

### 3.1 文件职责

| 文件 | 职责 |
|------|------|
| `src/startup.S` | 向量表、MSP、`.data` 拷贝、`.bss` 清零、跳 `os_main` |
| `src/kernel.S` | UART、SysTick、SVC、PendSV、任务表、加载器、异常处理 |
| `src/app_image.S` | 可搬到 RAM 执行的应用镜像 |
| `linker.ld` | Flash/RAM 布局、段符号、入口点 |
| `CMakeLists.txt` | 汇编目标、QEMU 测试与运行目标 |

### 3.2 内存布局

```text
0x00000000  .isr_vector   初始 MSP + 16 个异常向量
0x000000xx  .text/.rodata 启动、内核、应用镜像原始副本
0x20000000  .data         可写数据（当前为空）
0x200000xx  .bss          任务栈、TCB 表、邮箱、RAM 应用区
0x20010000  _estack       MSP 初值（RAM 顶部）
```

三个任务栈各 1 KB，RAM 应用镜像预留 128 B。所有内存静态分配。

### 3.3 任务与栈模型

- 任务 A：直接通过 `bx` 进入，首次异常时由硬件压入异常帧。
- 任务 B：启动前构造伪造异常帧，PendSV 首次恢复时直接异常返回。
- 任务 C：加载器把 `app_image` 搬到 `app_ram`，以 RAM 地址作为入口。
- MSP 只给异常/中断使用；任务全部运行在 PSP，形成内核栈/用户栈分离。

### 3.4 上下文切换

PendSV 只保存 AAPCS 的 callee-saved 寄存器：

```text
硬件自动保存：R0-R3, R12, LR, PC, xPSR
PendSV 保存：R4-R11
```

切换流程：

```text
SysTick/SVC -> 置 PENDSVSET
PendSV -> 保存当前 PSP 上下文
       -> 轮转 current_task
       -> 恢复下一个 PSP 上下文
       -> 0xFFFFFFFD 异常返回
```

## 4. 接口设计

| 符号 | 说明 |
|------|------|
| `Reset_Handler` | 复位入口，位于向量表第二项 |
| `os_main` | 启动初始化、加载器和调度器入口 |
| `os_start` | 配置 SysTick/PendSV，切换到 PSP 并启动任务 A |
| `os_shutdown` | 打印应用执行次数并以 0 退出 QEMU |
| `SVC_Handler` | 任务主动让出，触发 PendSV |
| `PendSV_Handler` | 上下文切换 |
| `SysTick_Handler` | 节拍递增、到期置退出标志、触发 PendSV |
| `loader_load_app` | 将应用镜像从 Flash 逐字节搬到 RAM |
| `uart_init/uart_putc/uart_puts` | 直接寄存器 UART0 控制台 |
| `app_image_start/app_image_end` | 可加载应用镜像边界 |

## 5. 关键流程与时序

```text
上电
  -> 读向量表初始 MSP
  -> Reset_Handler
  -> 拷贝 .data / 清零 .bss
  -> uart_init
  -> loader_load_app（Flash -> app_ram）
  -> os_init_tasks（建立 A/B/C 栈与异常帧）
  -> os_start
  -> 任务 A 运行
  -> SysTick/SVC -> PendSV -> A/B/C 轮转
  -> 第 100 个节拍置退出标志
  -> 任务打印 app_mailbox 后半主机退出
```

## 6. 设计决策与权衡

| 决策点 | 选择 | 备选 | 理由 |
|--------|------|------|------|
| 启动语言 | 全汇编 | 汇编+C | 去掉 C 运行时和编译器启动文件 |
| 控制台 | UART0 轮询 | 半主机输出 | 真正走硬件寄存器，便于观察裸机行为 |
| 退出 | 半主机 | 死循环 | CTest 可自动判定成功/失败 |
| 调度 | SysTick + PendSV | 纯协作 | 抢占与主动让出都覆盖 |
| 应用加载 | Flash -> RAM 执行 | 原地执行 | 验证加载器和 RAM 可执行路径 |
| 任务隔离 | 无 MPU | MPU 分区 | 当前只验证最小内核，隔离留作后续 |

## 7. 性能指标（KPI）

当前 QEMU Release 构建约：

```text
text ≈ 1.1 KB
data =    0 B
bss  ≈ 3.2 KB
```

精确值以构建时 `arm-none-eabi-size` 输出为准。

优化点：

- 无函数指针表、无系统调用分发、无 HAL 间接层。
- 上下文切换只保存 R4-R11，硬件负责其余寄存器。
- 任务栈静态分配，运行期零分配。
- UART 轮询发送，避免中断和队列开销。
- 链接使用 `--gc-sections`，未引用段被回收。

## 8. 可靠性设计

- HardFault 入口打印 `FAULT` 并以非 0 退出。
- 任务异常返回会进入 `task_exit` 并以非 0 退出。
- 所有任务栈 8 字节对齐，异常帧布局固定。
- 无堆、无锁、无动态生命周期，避免分配失败和锁死。
- QEMU 测试设置 15 秒超时，防止调度器死循环拖住 CI。

## 9. 安全设计

- 当前模型**没有** MPU/MMU 隔离，任务可访问全部地址空间。
- 不适用于不可信应用；生产环境应增加 MPU 分区、栈溢出检测和特权级隔离。
- 应用镜像加载器没有签名/CRC 校验，只验证执行路径。
- 向量表和启动代码位于 Flash 起始处，可配合 MPU 设为只读。

## 10. 测试与验证策略

```bash
cmake --preset arm-mcu
cmake --build --preset arm-mcu
ctest --test-dir build/arm-mcu -R boot_asm_os_run --output-on-failure
```

手工运行：

```bash
qemu-system-arm -M lm3s6965evb \
  -kernel build/arm-mcu/boot/asm-os/boot_asm_os.elf \
  -nographic -monitor none -semihosting
```

预期输出：

```text
[asm-os] boot: Cortex-M3 / lm3s6965evb
[asm-os] app image loaded to RAM
A
B
R
A
B
R
...
[asm-os] done, app ticks=xxxxxxxx
```

其中 `R` 来自被搬到 RAM 的应用镜像，`app ticks` 是 RAM 应用实际执行次数。

## 11. 集成与部署

- 顶层开关：`HPEC_BUILD_ASM_OS=ON`。
- 仅在 `HPEC_BUILD_FIRMWARE=ON` 且目标处理器为 ARM 时加入构建。
- 构建目标：`boot_asm_os`。
- QEMU 测试：`boot_asm_os_run`。
- 运行目标：`run_boot_asm_os`。
- 汇编源文件使用 `.S`；`.gitignore` 已为 `boot/asm-os/**/*.S` 增加例外。

## 12. 参考资料与关联模块

- ARMv7-M Architecture Reference Manual：异常模型、MSP/PSP、PendSV、SysTick。
- Stellaris LM3S6965 数据手册：UART0、GPIOA、系统节拍寄存器。
- QEMU `lm3s6965evb` 机器模型与 ARM 半主机调用。
- 关联模块：
  - `boot/startup`：启动流程与段初始化契约。
  - `driver/bit-register`：寄存器字段读写与 RMW 保护。
  - `concurrency/interrupt-critical`：中断临界区设计。
  - `verify/platforms/arm-cortex-m3`：C 固件的启动/链接支持。
  - `boot/asm-os/rk3588`：本模块的 RK3588 (AArch64/NEON) 推理内核加强版。
