/*
 * debug —— 内核调试接口
 * 对应文档: ../内核调试.md
 * 职责: printk 分级日志、dynamic debug、ftrace、kprobe、oops/panic、KASAN。
 *
 * 设计约束：
 * 1. 日志与追踪均使用静态缓冲区，不在内核路径动态分配。
 * 2. 未安装平台钩子时显式返回 ENOSYS 或计数丢弃，不静默成功。
 * 3. 生产内核关闭 dynamic debug / ftrace / kprobe / KASAN 时为零状态检查。
 * 4. panic 转储幂等，重复调用不递归。
 */
#ifndef KERNEL_DEBUG_H
#define KERNEL_DEBUG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_dbg_status_t;
#define HPEC_DBG_OK HPEC_OK
#define HPEC_DBG_EINVAL HPEC_EINVAL
#define HPEC_DBG_ENOMEM HPEC_ENOMEM
#define HPEC_DBG_ENOENT HPEC_ENOENT
#define HPEC_DBG_EBUSY HPEC_EBUSY
#define HPEC_DBG_ENOSYS HPEC_ENOSYS
#define HPEC_DBG_ESTATE HPEC_ESTATE

/* ---- 规模与分级 ---- */
#define HPEC_DBG_MAX_PATTERNS 16u
#define HPEC_DBG_PATTERN_MAX 64u
#define HPEC_DBG_MAX_PROBES 16u
#define HPEC_DBG_LINE_MAX 256u
#define HPEC_DBG_LEVEL_MIN 0
#define HPEC_DBG_LEVEL_MAX 7

typedef int (*kprobe_handler_t)(void *regs);

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
void hpec_debug_console_write(const char *buf, size_t len);
int hpec_ftrace_enable(const char *func);
void hpec_ftrace_disable(void);
void hpec_ftrace_emit(const char *buf, size_t len);
int hpec_kprobe_install(const char *func, kprobe_handler_t pre,
                        kprobe_handler_t post);
void hpec_kprobe_remove(const char *func);
void hpec_debug_dump_registers(void);
void hpec_debug_capture_stack(void);
bool hpec_debug_kasan_supported(void);
int hpec_debug_kasan_check(uintptr_t addr, size_t size);
void hpec_debug_oops(uintptr_t pc, uintptr_t lr);
void hpec_debug_fatal(const char *reason);

/* ---- 生命周期 ---- */
void debug_init(void);

/* ---- 日志（printk 分级 0..7） ---- */
void printk_log(int level, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

/* ---- dynamic debug（生产零状态检查） ---- */
int dynamic_debug_enable(const char *pattern);
int dynamic_debug_disable(const char *pattern);
bool dynamic_debug_enabled(const char *site);
uint32_t dynamic_debug_active_count(void);

/* ---- ftrace 追踪 ---- */
int ftrace_function_start(const char *func);
int ftrace_function_stop(void);
void ftrace_trace_printk(const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
bool ftrace_active(void);
uint64_t ftrace_dropped(void);

/* ---- kprobe 动态插桩 ---- */
int kprobe_register(const char *func, kprobe_handler_t pre,
                    kprobe_handler_t post);
int kprobe_unregister(const char *func);
int kprobe_dispatch(const char *func, void *regs, bool post);
uint32_t kprobe_count(void);

/* ---- panic/oops ---- */
void panic_dump_registers(void);
void panic_store_stack(void);
void kernel_oops_report(uintptr_t pc, uintptr_t lr);
uint64_t kernel_oops_count(void);

/* ---- 内存错误检测（KASAN，调试版） ---- */
int kasan_enable(bool enable);
int kasan_check_range(uintptr_t addr, size_t size);
bool kasan_enabled(void);

/* ---- 统计 ---- */
uint64_t debug_log_dropped(void);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_DEBUG_H */
