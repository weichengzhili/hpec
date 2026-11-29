# 验证工具链（verify）

集中存放**跨模块复用**的验证基础设施，功能模块只保留自己的测试用例。

## 目录

```text
verify/
├── README.md
└── platforms/
    └── arm-cortex-m3/          # Cortex-M3 目标适配层（QEMU lm3s6965evb）
        ├── startup.c           # 向量表 + 复位入口
        ├── linker.ld           # FLASH/RAM 布局
        └── semihosting.h       # 字符串输出 + 带退出码结束
```

## 与功能模块的分工

| 位置 | 内容 |
|------|------|
| `verify/platforms/<arch>/` | 启动代码、链接脚本、目标运行时封装（通用） |
| `<module>/tests/` | 该模块的 L0/L1 用例、L3 固件业务逻辑 |
| `cmake/` | 工具链文件、构建引导与编译选项模块 |
| `scripts/` | 环境自检、分层测试、L2 检查脚本 |

## 新增目标架构

1. 建 `verify/platforms/<arch>/`，放入该架构的 `startup`、`linker.ld`、运行时封装。
2. 在 `cmake/` 增加对应 toolchain 文件，并设置：
   - `HPEC_TARGET_SUPPORT_DIR`：指向该平台适配目录
   - `HPEC_QEMU_EMULATOR` / `HPEC_QEMU_MACHINE`：模拟器命令与机器型号

顶层 `CMakeLists.txt` 无需改动，项目级引导会自动发现并构建。

## 模块如何复用

模块的 L3 固件只需实现业务断言，输出与退出统一调用：

```c
#include "semihosting.h"

int main(void)
{
    hpec_sh_puts("[QEMU] my module\n");
    if (/* 断言失败 */) {
        hpec_sh_exit(1);
    }
    hpec_sh_exit(0);
}
```

启动代码与链接脚本由 `verify/platforms/arm-cortex-m3/` 提供，模块不再各自维护。
