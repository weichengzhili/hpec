# HPEC Kernel Validation

## Strict Compile Flags

Use the same warning surface as the project:

```text
-std=c11
-Wall -Wextra -Wpedantic
-Wshadow -Wundef
-Wcast-qual -Wcast-align
-Wpointer-arith -Wwrite-strings
-Wstrict-prototypes -Wmissing-prototypes
-Wold-style-definition -Wvla
-Werror
```

## Unified Kernel Integration Test

Run once per completed batch, after all module implementations and docs are updated:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass `
  -File .codebuddy/skills/hpec-kernel-production/scripts/run_kernel_integration.ps1
```

Add `-Strict` to also enable `-Wconversion -Wsign-conversion -Wdouble-promotion -Wformat=2 -Wnull-dereference`,
matching the `host-release` preset (`HPEC_STRICT_WARNINGS=ON`). Last known strict result is also `pass=19 fail=0`.

## IDE / clangd Setup

`CMakeLists.txt` now sets `CMAKE_EXPORT_COMPILE_COMMANDS=ON`. After configuring any
preset, point clangd at `<build-dir>/compile_commands.json`. The
`hpec_compile_db_probe` target (registered by `hpec_discover_compile_db()`)
ensures every `include/src/*.c` is present in the database with correct include
paths. Without this, IDEs show spurious errors in kernel module files because
cross-directory headers such as `lock.h` cannot be resolved.

The script compiles:

```text
kernel/lock/include/src/lock.c
kernel/irq/include/src/irq.c
kernel/workqueue/include/src/workqueue.c
kernel/mm/include/src/mm.c
kernel/dma/include/src/dma.c
kernel/device-model/include/src/device_model.c
kernel/platform-driver/include/src/platform.c
kernel/char-device/include/src/cdev.c
kernel/block-device/include/src/block.c
kernel/net-device/include/src/netdev.c
kernel/scheduler/include/src/sched.c
kernel/realtime/include/src/realtime.c
kernel/debug/include/src/debug.c
kernel/security/include/src/security.c
kernel/kernel-arch/include/src/kernel_arch.c
kernel/tests/test_l1_kernel_integration.c
```

Expected last known result:

```text
[SUMMARY] pass=19 fail=0
```

## C++ Header Validation

The C++ layer is header-only (no `.cpp` in repo). A g++ -std=c++17 probe is used to confirm
the modified `.hpp` files compile and their templates instantiate:

```powershell
g++ -std=c++17 -Wall -Wextra -I . -I foundation/status/include -I driver/hal/include `
  <probe.cpp> -o <probe.exe>
```

The probe must include `hpec_status.h`, `types.hpp`, `result.hpp`, `move_buffer.hpp`,
`raii.hpp`, `hal.hpp`, `ai_pipeline.hpp`, `tensor.hpp`, `bit_register.h`,
`misra_safety.h`, `memory_pool.hpp`, and instantiate `result::map`, `buffer::clone`,
`fixed_pool` move ops, `tensor_reshape`. Expected: compile clean and run exit 0.

## Module Auto Tests

CMake auto discovery builds module tests matching:

```text
<domain>/<module>/include/src/*.c
<domain>/<module>/tests/test_*.c
```

Target naming:

```text
test_<domain>_<module>_<stem>
```

CTest name:

```text
<domain>_<module>_<stem>
```

Use presets:

```text
host-debug
host-asan
host-release
host-atomic
host-hw
host-critical
```

## Reporting Rules

- Report exact pass/fail counts.
- If a command is rejected, timed out, or not run, say so explicitly.
- Do not convert a compile-only result into a runtime-pass claim.
- Do not claim target production readiness without board-level hooks and measurements.
