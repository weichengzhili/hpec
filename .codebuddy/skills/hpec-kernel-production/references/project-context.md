# HPEC Kernel Context

Update this file after every completed functional batch. Keep it factual and compact.

## Implemented

### driver

- `driver/bit-register`: register field/RMW core, weak lock hooks, host tests.
- `driver/hal`: C ABI, GPIO/UART/SPI/I2C/ADC ops injection.
- `driver/pac-hal`: PAC bus, register/field access, RO/WO/W1C/RW, alias, RMW lock.

### kernel

- `kernel/lock`: ticket spinlock, irqsave hooks, atomic mutex, writer-priority rwlock, epoch RCU, atomics, completion.
- `kernel/irq`: static IRQ table, shared/threaded IRQ, `irq_set_threaded`, softirq, tasklet, counters, storm threshold.
- `kernel/workqueue`: system/dedicated static workqueues, delayed work, flush/cancel, worker run, kthread hooks.
- `kernel/mm`: buddy page allocator, size-class slab, kmalloc/kzalloc/kfree, vmalloc, mmap hooks, watermark/reclaim/OOM.
- `kernel/dma`: ops-injected coherent/streaming/sg/IOMMU, default ops backed by mm, cache hooks.
- `kernel/device-model`: static bus/device/driver registry, compatible match, probe/remove, sysfs attributes, uevent hook.
- `kernel/platform-driver`: static platform device/driver registry, compatible match, IRQ/MEM/CLOCK/PINCTRL resources, DT hooks.
- `kernel/char-device`: static cdev registry, major/minor allocation, open count, VFS dispatch, copy_to/from_user hooks, wait queue hooks.
- `kernel/block-device`: static blk-mq queue pool, gendisk registry, bio validation (op/range/buffer), single-shot completion, in-flight tracking, timeout abort, sector stats.
- `kernel/net-device`: static netdev registry, open/close state machine, NAPI enable/schedule/run/complete, xmit and receive validation, drop/error stats.
- `kernel/scheduler`: per-policy param validation, task policy table, affinity vs online/isolated mask, CPU isolation, priority ceiling table, deadline miss accounting.
- `kernel/realtime`: preempt model state gated by platform capability, threaded IRQ toggle, isolation delegation, hrtimer registry, latency budget/max/violations.
- `kernel/debug`: level printk with static buffers, dyndbg pattern table, ftrace state machine, kprobe table/dispatch, idempotent panic dump, KASAN gate.
- `kernel/security`: capability table with defined-bit whitelist, LSM hook table with fail-closed enforce, seccomp sorted whitelist with binary search, ASLR/NX, audit.
- `kernel/kernel-arch`: module register/start/stop lifecycle, export symbol table, syscall table/invoke, version info, `KERNEL_MODULE_INIT`/`KERNEL_EXPORT_SYMBOL` macros.

## Verified

- `kernel/lock` host test: 6/6 pass before integration.
- Unified kernel integration test: 19/19 pass (last confirmed before bug-fix batch).
- Test file: `kernel/tests/test_l1_kernel_integration.c`.
- Test covers lock + irq + workqueue + mm + dma + device-model + platform-driver + char-device + block-device + net-device + scheduler + realtime + debug + security + kernel-arch.
- Strict compile uses `-Werror`; see `validation.md`.
- IDE diagnostics: 0 errors after last batch.

## Bug-Fix Batch (2026-12-12, pending re-verification)

Deep review found and fixed 13 issues; recompile still pending command approval:

- `CMakeLists.txt`: `CMAKE_EXPORT_COMPILE_COMMANDS=ON` — root cause of IDE "many errors" (clangd had no include paths for kernel modules).
- `cmake/hpec.cmake`: new `hpec_discover_compile_db()` target covers every `include/src/*.c` in compile_commands.json.
- `kernel/irq`: `irq_dispatch()` now honors `HPEC_IRQ_FLAG_THREADED`; `irq_set_threaded()` validates all shared actions before applying (no half-switch); full pre-validation.
- `kernel/security`: NX regions tracked in a static table — no double-count on repeated enable.
- `kernel/kernel-arch`: `kernel_last_failed_module()` copies name into static buffer — no dangling pointer after unregister.
- `kernel/debug`: ftrace start/stop use busy flag (TOCTOU closed); kprobe register uses reserved-slot/busy to prevent concurrent destruction; dropped/oops counters atomic; panic dump idempotent via CAS.
- `kernel/scheduler`: `sched_priority_ceil/get` now under `g_sched_lock`.
- `kernel/realtime`: latency state under dedicated `g_latency_lock`; hrtimer rearm failure restores previous active state.
- `kernel/netdev`: `netdev_set_mac()` writes MAC under lock, driver callback outside lock.
- `kernel/block`: `block_abort_stale()` updates `completed`; `block_submit_bio()` rechecks `in_flight` under queue lock.
- `kernel/security`: removed dead `installed` flag in seccomp check.
- `kernel/kernel-arch`: removed unused local `name` in `kernel_modules_start()`.
- Tests: `test_realtime()` now verifies thread-wake behavior, not just return codes.

## Interface Compliance Fix Batch 1 (verified)

- Completed remediation group 1 (safety/memory) from the project-wide interface review:
  - `device_attribute_t.show()` now carries buffer length: `ssize_t (*show)(device_t *, char *, size_t)`; `device_model.c` forwards `len`; test callback and docs updated.
  - `driver/bit-register`: replaced UB-prone `1u << 32` / `>> 32` macros with checked `static inline` helpers (`hpec_bit`, `hpec_bit_mask`, `hpec_reg_field_mask/get/set`); added `field_valid()` in all reg paths; WO/W1C use `hpec_reg_field_set(0u, ...)`; added `extern "C"` + `<stdbool.h>`.
  - `kernel/security`: decision interfaces now return `hpec_sec_status_t` and write result via `bool *allowed` (`security_check_capability`, `lsm_check`, `seccomp_check_syscall`). NULL/invalid args return `HPEC_SEC_EINVAL` with fail-closed `*allowed = false`. Test wrappers + explicit contract assertions and docs added.
- Validation: `run_kernel_integration.ps1 -Strict` → `[SUMMARY] pass=19 fail=0`, exit 0. IDE diagnostics 0.
- Next: batch 2 (unified error codes), batch 3 (naming), batch 4 (C++ layer).

## Interface Compliance Fix Batch 2 (verified)

- Created `foundation/status/include/hpec_status.h`: single `hpec_status_t` enum (0=OK, negatives), `hpec_status_strerror()`; all 16 prior status types are now aliases or #define aliases to it with old symbol names preserved.
- Aliased all kernel module status types (`hpec_*_status_t`), HAL/MISRA/resource-scheduler status codes to `hpec_status_t`.
- Fixed bare `-1`/`1`/count-vs-status APIs: `dma_map_sg()` now returns `hpec_dma_status_t` with `int *mapped` output; iommu ops return `HPEC_ENOSYS`; `mm_watermark_check(bool *below)`; `sched_account_deadline(..., bool *missed)`; `bus_match_driver(..., bool *matched)`; security decision APIs (batch 1); cdev copy wrappers use `HPEC_EINVAL`.
- Integration script adds `-I foundation/status/include`. Docs updated (dma/mm/sched/device-model).
- Validation: `run_kernel_integration.ps1 -Strict` → pass=19 fail=0; standalone bit-register tests (6+5+4+4) and pac-hal test (8) pass.

## Interface Compliance Fix Batch 3 (verified)

- Added `HPEC_` canonical names for Linux-conflicting enums with old names kept as compatibility defines: `HPEC_DMA_TO_DEVICE/FROM_DEVICE/BIDIRECTIONAL`, `HPEC_SCHED_NORMAL/FIFO/RR/DEADLINE`, `HPEC_PREEMPT_NONE/VOLUNTARY/FULL/RT`, `HPEC_BIO_*`, `HPEC_RES_*`, `HPEC_BIT*` + `HPEC_REG_*`/`HPEC_REG_ACCESS_*`, `hpec_u8_t`..`hpec_addr_t`.
- Fixed real duplicate symbol: `platform/driver-dev` `driver_unregister(const char*)` → `rk3588_driver_unregister()` and `file_operations_t` → `rk3588_file_operations_t` (old names kept as alias where safe).
- Added project-wide C naming/namespace rules in `README.md` §1.1.
- Validation: `run_kernel_integration.ps1 -Strict` → pass=19 fail=0.

## Interface Compliance Fix Batch 4 (verified)

- Top-level CMake now `project(hpec LANGUAGES C CXX)` with `CMAKE_CXX_STANDARD 17`.
- `result.hpp`: `cppu::error_code = hpec_status_t`, fixed `error_t`/`error()` name collision via `error_tag`, complete rule-of-five, defined `and_then`/`map`, `explicit` ctor, `value_or`, safe `value()/error()`.
- `types.hpp`: `cppstd::status` = `hpec_status_t` alias + constants, `CPPSTD_HAS_EXCEPTIONS` macro → `inline constexpr bool has_exceptions`.
- `hal.hpp`: C++ interfaces now return `hpec_hal_status_t`, outputs via pointers (`bool *level`, `size_t *written/read_count`, `uint32_t *value`); explicit delete copy/move on interfaces, `noexcept` on pure virtuals; CRTP uses status returns.
- `ai_pipeline.hpp`: `ai::status` = `hpec_status_t`; factory returns status with `pipeline **out`; `memory_pool.hpp`: `explicit` ctor + inline move ops; `tensor.hpp`: renamed shadowing member `layout`→`layout_kind`, inline definitions, const-correct view.
- `move_buffer.hpp`: inline definitions for buffer ctor/dtor/clone/swap/reset; `raii.hpp`: `scope_exit` move ctor + `cancel()`/`active()`.
- Validation: g++ -std=c++17 probe including all modified headers + template instantiation compiled and ran with exit 0.

## Important Facts

- C11 is the primary build language; top-level CMake is `LANGUAGES C`.
- Module convention: `include/<name>.h`, `include/src/<name>.c`, `tests/test_*.c`.
- Auto tests compile only the module's own `include/src/*.c`; cross-module integration tests are not auto-discovered.
- Integration test is intentionally under `kernel/tests/` and compiled manually with all module sources.
- MinGW weak symbols can remain unresolved; integration test provides strong hooks for every module.
- `mm_free_pages(void*, uint32_t)` is allocation free; statistics use `mm_free_page_count(void)`.
- `platform/dma-engine/include/dma_engine.h` includes `kernel/dma.h`; do not reintroduce `dma_dir_t` or DMA API duplicates.
- Boot-time init: `irq_init`, `workqueue_init`, `mm_init`, `dma_init`, `device_model_init`, `platform_driver_init`, `cdev_init`, `block_init`, `netdev_init`, `sched_init`, `realtime_init`, `debug_init`, `security_init`, `kernel_init`.
- `mm_init(NULL, pages)` uses a small default arena; production must pass a real physical arena.
- `dma_init()` installs default identity-mapped ops; production must install real `hpec_dma_ops_t` and cache hooks.
- `hpec_sched_online_mask()` returning 0 makes affinity/isolation fail with `ENOSYS`; platform must provide it.
- `KERNEL_MODULE_INIT(name, init, exit);` requires the trailing semicolon; it defines `hpec_module_register_<name>()`.
- Default weak hooks are host-test stubs, not production hardware behavior.

## Remaining Kernel Modules

All `kernel/*` modules listed in `kernel/README.md` now have implementations.

Next candidates are platform integration and validation work:

1. RK3588 GIC / SMMU / MMU hooks behind the existing weak-symbol contract.
2. DTB parsing behind `hpec_of_*` hooks.
3. Real VFS/sysfs nodes behind cdev and device-model.
4. CMake/CTest target for the cross-module integration suite.

## Production Gaps

- No RK3588 target integration for GIC, SMMU/IOMMU, cache maintenance, MMU page tables.
- No board-level interrupt latency/jitter measurement.
- No memory fragmentation/OOM stress test.
- No lockdep-style deadlock detection.
- No CMake/CTest target yet for the cross-module integration test.
- No hardware-backed kthread implementation in workqueue; platform hook only.
- No real block storage controller, NIC, or DMA engine behind the new block/netdev hooks.
