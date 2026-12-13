/*
 * kernel-arch —— 内核架构总览接口
 * 对应文档: ../内核架构总览.md
 * 职责: 内核模块生命周期、导出符号表、系统调用注册与分发、版本信息。
 *
 * 设计约束：
 * 1. 模块注册与启动分离：注册只登记，启动按注册顺序执行 init，失败即停。
 * 2. 模块名/符号名长度受限，重复注册显式返回 EBUSY。
 * 3. 系统调用号必须小于上限，未注册调用返回 ENOSYS，不落入空指针。
 * 4. 导出符号以整数地址保存，避免函数指针与对象指针的跨类型转换。
 */
#ifndef KERNEL_ARCH_H
#define KERNEL_ARCH_H

#include <stdbool.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_kernel_status_t;
#define HPEC_KERN_OK HPEC_OK
#define HPEC_KERN_EINVAL HPEC_EINVAL
#define HPEC_KERN_ENOMEM HPEC_ENOMEM
#define HPEC_KERN_ENOENT HPEC_ENOENT
#define HPEC_KERN_EBUSY HPEC_EBUSY
#define HPEC_KERN_EPERM HPEC_EPERM
#define HPEC_KERN_ENOSYS HPEC_ENOSYS

/* ---- 规模上限 ---- */
#define HPEC_KERNEL_MAX_MODULES 32u
#define HPEC_KERNEL_MAX_SYMBOLS 128u
#define HPEC_KERNEL_MAX_SYSCALLS 256u
#define HPEC_KERNEL_NAME_MAX 32u

typedef enum {
    HPEC_MODULE_REGISTERED = 0,
    HPEC_MODULE_RUNNING,
    HPEC_MODULE_FAILED,
    HPEC_MODULE_STOPPED
} hpec_module_state_t;

/* ---- 内核模块生命周期 ---- */
typedef int (*module_init_fn)(void);
typedef void (*module_exit_fn)(void);
typedef int (*kernel_syscall_fn)(uintptr_t a0, uintptr_t a1, uintptr_t a2,
                                 uintptr_t a3);

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
void hpec_kernel_fatal(const char *reason);

/* ---- 生命周期 ---- */
void kernel_init(void);

/* ---- 模块注册接口 ---- */
int kernel_module_register(const char *name, module_init_fn init,
                           module_exit_fn exit_fn);
int kernel_module_unregister(const char *name);
int kernel_modules_start(void);
int kernel_modules_stop(void);
int kernel_module_state(const char *name, hpec_module_state_t *state);
uint32_t kernel_module_count(void);
const char *kernel_last_failed_module(void);

/* ---- 导出符号（模块间接口） ---- */
int kernel_export_symbol(const char *name, uintptr_t addr);
uintptr_t kernel_symbol_lookup(const char *name);
uint32_t kernel_symbol_count(void);

/* ---- 内核版本与信息 ---- */
const char *kernel_version(void);
uint32_t kernel_api_version(void);

/* ---- 系统调用约定（用户态入口） ---- */
int kernel_syscall_register(uint32_t nr, kernel_syscall_fn handler);
int kernel_syscall_unregister(uint32_t nr);
int kernel_syscall_invoke(uint32_t nr, uintptr_t a0, uintptr_t a1,
                          uintptr_t a2, uintptr_t a3);
uint32_t kernel_syscall_count(void);

/* ---- 声明式注册辅助 ---- */
#if defined(__GNUC__) || defined(__clang__)
#define HPEC_KERNEL_UNUSED __attribute__((unused))
#else
#define HPEC_KERNEL_UNUSED
#endif

/* 在模块入口调用生成的 hpec_module_register_<name>() 完成登记。
 * 用法必须以分号结尾：KERNEL_MODULE_INIT(x, init, exit); */
#define KERNEL_MODULE_INIT(name, init_fn, exit_fn)                            \
    static int hpec_module_register_##name(void);                             \
    static int hpec_module_register_##name(void)                              \
    {                                                                         \
        return kernel_module_register(#name, (init_fn), (exit_fn));           \
    }                                                                         \
    HPEC_KERNEL_UNUSED static int (*const hpec_module_entry_##name)(void) =   \
        hpec_module_register_##name

/* 导出符号地址，供其他模块通过 kernel_symbol_lookup 获取。 */
#define KERNEL_EXPORT_SYMBOL(sym)                                             \
    kernel_export_symbol(#sym, (uintptr_t)&(sym))

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_ARCH_H */
