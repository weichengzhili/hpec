/*
 * kernel_arch.c —— 内核架构实现
 * 职责: 模块注册/启动/停止、导出符号表、系统调用表、版本信息。
 */

#include <stdint.h>

#include "kernel.h"
#include "lock.h"

#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_KERN_WEAK __attribute__((weak))
#else
#define HPEC_KERN_WEAK
#endif

typedef struct {
    char name[HPEC_KERNEL_NAME_MAX];
    module_init_fn init;
    module_exit_fn exit_fn;
    hpec_module_state_t state;
    bool used;
} kernel_module_t;

typedef struct {
    char name[HPEC_KERNEL_NAME_MAX];
    uintptr_t addr;
    bool used;
} kernel_symbol_t;

static kernel_module_t g_modules[HPEC_KERNEL_MAX_MODULES];
static kernel_symbol_t g_symbols[HPEC_KERNEL_MAX_SYMBOLS];
static kernel_syscall_fn g_syscalls[HPEC_KERNEL_MAX_SYSCALLS];
static spinlock_t g_kernel_lock;
static char g_last_failed[HPEC_KERNEL_NAME_MAX];
static bool g_kernel_inited;

HPEC_KERN_WEAK void hpec_kernel_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void kernel_init(void)
{
    uint32_t i;

    if (g_kernel_inited) {
        return;
    }
    spin_lock_init(&g_kernel_lock);
    for (i = 0u; i < HPEC_KERNEL_MAX_MODULES; i++) {
        g_modules[i].name[0] = '\0';
        g_modules[i].init = NULL;
        g_modules[i].exit_fn = NULL;
        g_modules[i].state = HPEC_MODULE_REGISTERED;
        g_modules[i].used = false;
    }
    for (i = 0u; i < HPEC_KERNEL_MAX_SYMBOLS; i++) {
        g_symbols[i].name[0] = '\0';
        g_symbols[i].addr = 0u;
        g_symbols[i].used = false;
    }
    for (i = 0u; i < HPEC_KERNEL_MAX_SYSCALLS; i++) {
        g_syscalls[i] = NULL;
    }
    g_last_failed[0] = '\0';
    g_kernel_inited = true;
}

static kernel_module_t *module_lookup_by_name_locked(const char *name)
{
    uint32_t i;

    for (i = 0u; i < HPEC_KERNEL_MAX_MODULES; i++) {
        if (g_modules[i].used && strcmp(g_modules[i].name, name) == 0) {
            return &g_modules[i];
        }
    }
    return NULL;
}

int kernel_module_register(const char *name, module_init_fn init,
                           module_exit_fn exit_fn)
{
    uint64_t flags;
    uint32_t i;
    size_t len;

    if (name == NULL || init == NULL) {
        return HPEC_KERN_EINVAL;
    }
    len = strlen(name);
    if (len == 0u || len >= HPEC_KERNEL_NAME_MAX) {
        return HPEC_KERN_EINVAL;
    }

    spin_lock_irqsave(&g_kernel_lock, &flags);
    if (module_lookup_by_name_locked(name) != NULL) {
        spin_unlock_irqrestore(&g_kernel_lock, flags);
        return HPEC_KERN_EBUSY;
    }
    for (i = 0u; i < HPEC_KERNEL_MAX_MODULES; i++) {
        if (g_modules[i].used) {
            continue;
        }
        memcpy(g_modules[i].name, name, len + 1u);
        g_modules[i].init = init;
        g_modules[i].exit_fn = exit_fn;
        g_modules[i].state = HPEC_MODULE_REGISTERED;
        g_modules[i].used = true;
        spin_unlock_irqrestore(&g_kernel_lock, flags);
        return HPEC_KERN_OK;
    }
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return HPEC_KERN_ENOMEM;
}

int kernel_module_unregister(const char *name)
{
    uint64_t flags;
    kernel_module_t *module;

    if (name == NULL) {
        return HPEC_KERN_EINVAL;
    }
    spin_lock_irqsave(&g_kernel_lock, &flags);
    module = module_lookup_by_name_locked(name);
    if (module == NULL) {
        spin_unlock_irqrestore(&g_kernel_lock, flags);
        return HPEC_KERN_ENOENT;
    }
    if (module->state == HPEC_MODULE_RUNNING) {
        spin_unlock_irqrestore(&g_kernel_lock, flags);
        return HPEC_KERN_EBUSY;
    }
    module->used = false;
    module->name[0] = '\0';
    module->init = NULL;
    module->exit_fn = NULL;
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return HPEC_KERN_OK;
}

int kernel_modules_start(void)
{
    uint32_t i;
    int status;

    for (i = 0u; i < HPEC_KERNEL_MAX_MODULES; i++) {
        module_init_fn init;
        uint64_t flags;

        spin_lock_irqsave(&g_kernel_lock, &flags);
        if (!g_modules[i].used || g_modules[i].state != HPEC_MODULE_REGISTERED) {
            spin_unlock_irqrestore(&g_kernel_lock, flags);
            continue;
        }
        init = g_modules[i].init;
        spin_unlock_irqrestore(&g_kernel_lock, flags);

        status = init();
        if (status != HPEC_KERN_OK) {
            spin_lock_irqsave(&g_kernel_lock, &flags);
            g_modules[i].state = HPEC_MODULE_FAILED;
            memcpy(g_last_failed, g_modules[i].name,
                   sizeof(g_last_failed));
            spin_unlock_irqrestore(&g_kernel_lock, flags);
            return status;
        }

        spin_lock_irqsave(&g_kernel_lock, &flags);
        g_modules[i].state = HPEC_MODULE_RUNNING;
        spin_unlock_irqrestore(&g_kernel_lock, flags);
    }
    return HPEC_KERN_OK;
}

int kernel_modules_stop(void)
{
    uint32_t i;

    for (i = HPEC_KERNEL_MAX_MODULES; i > 0u; i--) {
        module_exit_fn exit_fn = NULL;
        uint64_t flags;

        spin_lock_irqsave(&g_kernel_lock, &flags);
        if (g_modules[i - 1u].used &&
            g_modules[i - 1u].state == HPEC_MODULE_RUNNING) {
            exit_fn = g_modules[i - 1u].exit_fn;
        }
        spin_unlock_irqrestore(&g_kernel_lock, flags);
        if (exit_fn != NULL) {
            exit_fn();
        }
        if (g_modules[i - 1u].used) {
            spin_lock_irqsave(&g_kernel_lock, &flags);
            if (g_modules[i - 1u].state == HPEC_MODULE_RUNNING) {
                g_modules[i - 1u].state = HPEC_MODULE_STOPPED;
            }
            spin_unlock_irqrestore(&g_kernel_lock, flags);
        }
    }
    return HPEC_KERN_OK;
}

int kernel_module_state(const char *name, hpec_module_state_t *state)
{
    uint64_t flags;
    kernel_module_t *module;

    if (name == NULL || state == NULL) {
        return HPEC_KERN_EINVAL;
    }
    spin_lock_irqsave(&g_kernel_lock, &flags);
    module = module_lookup_by_name_locked(name);
    if (module == NULL) {
        spin_unlock_irqrestore(&g_kernel_lock, flags);
        return HPEC_KERN_ENOENT;
    }
    *state = module->state;
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return HPEC_KERN_OK;
}

uint32_t kernel_module_count(void)
{
    uint64_t flags;
    uint32_t i;
    uint32_t count = 0u;

    spin_lock_irqsave(&g_kernel_lock, &flags);
    for (i = 0u; i < HPEC_KERNEL_MAX_MODULES; i++) {
        if (g_modules[i].used) {
            count++;
        }
    }
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return count;
}

const char *kernel_last_failed_module(void)
{
    return g_last_failed[0] != '\0' ? g_last_failed : NULL;
}

int kernel_export_symbol(const char *name, uintptr_t addr)
{
    uint64_t flags;
    uint32_t i;
    size_t len;

    if (name == NULL || addr == 0u) {
        return HPEC_KERN_EINVAL;
    }
    len = strlen(name);
    if (len == 0u || len >= HPEC_KERNEL_NAME_MAX) {
        return HPEC_KERN_EINVAL;
    }

    spin_lock_irqsave(&g_kernel_lock, &flags);
    for (i = 0u; i < HPEC_KERNEL_MAX_SYMBOLS; i++) {
        if (!g_symbols[i].used) {
            continue;
        }
        if (strcmp(g_symbols[i].name, name) == 0) {
            bool same = g_symbols[i].addr == addr;
            spin_unlock_irqrestore(&g_kernel_lock, flags);
            return same ? HPEC_KERN_OK : HPEC_KERN_EBUSY;
        }
    }
    for (i = 0u; i < HPEC_KERNEL_MAX_SYMBOLS; i++) {
        if (g_symbols[i].used) {
            continue;
        }
        memcpy(g_symbols[i].name, name, len + 1u);
        g_symbols[i].addr = addr;
        g_symbols[i].used = true;
        spin_unlock_irqrestore(&g_kernel_lock, flags);
        return HPEC_KERN_OK;
    }
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return HPEC_KERN_ENOMEM;
}

uintptr_t kernel_symbol_lookup(const char *name)
{
    uint64_t flags;
    uint32_t i;
    uintptr_t addr = 0u;

    if (name == NULL) {
        return 0u;
    }
    spin_lock_irqsave(&g_kernel_lock, &flags);
    for (i = 0u; i < HPEC_KERNEL_MAX_SYMBOLS; i++) {
        if (g_symbols[i].used && strcmp(g_symbols[i].name, name) == 0) {
            addr = g_symbols[i].addr;
            break;
        }
    }
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return addr;
}

uint32_t kernel_symbol_count(void)
{
    uint64_t flags;
    uint32_t i;
    uint32_t count = 0u;

    spin_lock_irqsave(&g_kernel_lock, &flags);
    for (i = 0u; i < HPEC_KERNEL_MAX_SYMBOLS; i++) {
        if (g_symbols[i].used) {
            count++;
        }
    }
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return count;
}

const char *kernel_version(void)
{
    return "hpec-0.1.0";
}

uint32_t kernel_api_version(void)
{
    return (0u << 16) | 1u;
}

int kernel_syscall_register(uint32_t nr, kernel_syscall_fn handler)
{
    uint64_t flags;

    if (nr >= HPEC_KERNEL_MAX_SYSCALLS || handler == NULL) {
        return HPEC_KERN_EINVAL;
    }
    spin_lock_irqsave(&g_kernel_lock, &flags);
    if (g_syscalls[nr] != NULL) {
        spin_unlock_irqrestore(&g_kernel_lock, flags);
        return HPEC_KERN_EBUSY;
    }
    g_syscalls[nr] = handler;
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return HPEC_KERN_OK;
}

int kernel_syscall_unregister(uint32_t nr)
{
    uint64_t flags;

    if (nr >= HPEC_KERNEL_MAX_SYSCALLS) {
        return HPEC_KERN_EINVAL;
    }
    spin_lock_irqsave(&g_kernel_lock, &flags);
    if (g_syscalls[nr] == NULL) {
        spin_unlock_irqrestore(&g_kernel_lock, flags);
        return HPEC_KERN_ENOENT;
    }
    g_syscalls[nr] = NULL;
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return HPEC_KERN_OK;
}

int kernel_syscall_invoke(uint32_t nr, uintptr_t a0, uintptr_t a1,
                          uintptr_t a2, uintptr_t a3)
{
    uint64_t flags;
    kernel_syscall_fn handler;

    if (nr >= HPEC_KERNEL_MAX_SYSCALLS) {
        return HPEC_KERN_EINVAL;
    }
    spin_lock_irqsave(&g_kernel_lock, &flags);
    handler = g_syscalls[nr];
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    if (handler == NULL) {
        return HPEC_KERN_ENOSYS;
    }
    return handler(a0, a1, a2, a3);
}

uint32_t kernel_syscall_count(void)
{
    uint64_t flags;
    uint32_t i;
    uint32_t count = 0u;

    spin_lock_irqsave(&g_kernel_lock, &flags);
    for (i = 0u; i < HPEC_KERNEL_MAX_SYSCALLS; i++) {
        if (g_syscalls[i] != NULL) {
            count++;
        }
    }
    spin_unlock_irqrestore(&g_kernel_lock, flags);
    return count;
}
