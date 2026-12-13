/*
 * debug.c —— 内核调试实现
 * 职责: 分级日志、dynamic debug 模式表、ftrace 状态、kprobe 表、panic/KASAN。
 */

#include "debug.h"
#include "lock.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_DBG_WEAK __attribute__((weak))
#else
#define HPEC_DBG_WEAK
#endif

typedef struct {
    char func[HPEC_DBG_PATTERN_MAX];
    kprobe_handler_t pre;
    kprobe_handler_t post;
    bool used;
    bool busy;      /* 平台安装/移除调用中，阻止并发注册争用 */
} kprobe_entry_t;

static char g_patterns[HPEC_DBG_MAX_PATTERNS][HPEC_DBG_PATTERN_MAX];
static bool g_pattern_used[HPEC_DBG_MAX_PATTERNS];
static kprobe_entry_t g_probes[HPEC_DBG_MAX_PROBES];
static char g_ftrace_func[HPEC_DBG_PATTERN_MAX];
static spinlock_t g_dbg_lock;
static bool g_ftrace_on;
static bool g_ftrace_busy;      /* 平台钩子调用中，阻止并发 start/stop */
static bool g_kasan_on;
static _Atomic bool g_panic_dumped;
static _Atomic uint64_t g_log_dropped;
static _Atomic uint64_t g_ftrace_dropped;
static _Atomic uint64_t g_oops_count;
static bool g_dbg_inited;

static bool copy_str(char *dst, size_t size, const char *src)
{
    size_t len;

    if (dst == NULL || size == 0u || src == NULL) {
        return false;
    }
    len = strlen(src);
    if (len >= size) {
        return false;
    }
    memcpy(dst, src, len + 1u);
    return true;
}

HPEC_DBG_WEAK void hpec_debug_console_write(const char *buf, size_t len)
{
    (void)buf;
    (void)len;
    (void)atomic_fetch_add_explicit(&g_log_dropped, 1u, memory_order_relaxed);
}

HPEC_DBG_WEAK int hpec_ftrace_enable(const char *func)
{
    (void)func;
    return HPEC_DBG_ENOSYS;
}

HPEC_DBG_WEAK void hpec_ftrace_disable(void)
{
}

HPEC_DBG_WEAK void hpec_ftrace_emit(const char *buf, size_t len)
{
    (void)buf;
    (void)len;
    (void)atomic_fetch_add_explicit(&g_ftrace_dropped, 1u,
                                    memory_order_relaxed);
}

HPEC_DBG_WEAK int hpec_kprobe_install(const char *func, kprobe_handler_t pre,
                                      kprobe_handler_t post)
{
    (void)func;
    (void)pre;
    (void)post;
    return HPEC_DBG_ENOSYS;
}

HPEC_DBG_WEAK void hpec_kprobe_remove(const char *func)
{
    (void)func;
}

HPEC_DBG_WEAK void hpec_debug_dump_registers(void)
{
}

HPEC_DBG_WEAK void hpec_debug_capture_stack(void)
{
}

HPEC_DBG_WEAK bool hpec_debug_kasan_supported(void)
{
    return false;
}

HPEC_DBG_WEAK int hpec_debug_kasan_check(uintptr_t addr, size_t size)
{
    (void)addr;
    (void)size;
    return HPEC_DBG_ENOSYS;
}

HPEC_DBG_WEAK void hpec_debug_oops(uintptr_t pc, uintptr_t lr)
{
    (void)pc;
    (void)lr;
}

HPEC_DBG_WEAK void hpec_debug_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void debug_init(void)
{
    uint32_t i;

    if (g_dbg_inited) {
        return;
    }
    spin_lock_init(&g_dbg_lock);
    for (i = 0u; i < HPEC_DBG_MAX_PATTERNS; i++) {
        g_patterns[i][0] = '\0';
        g_pattern_used[i] = false;
    }
    for (i = 0u; i < HPEC_DBG_MAX_PROBES; i++) {
        g_probes[i].func[0] = '\0';
        g_probes[i].pre = NULL;
        g_probes[i].post = NULL;
        g_probes[i].used = false;
        g_probes[i].busy = false;
    }
    g_ftrace_func[0] = '\0';
    g_ftrace_on = false;
    g_ftrace_busy = false;
    g_kasan_on = false;
    atomic_init(&g_panic_dumped, false);
    atomic_init(&g_log_dropped, 0u);
    atomic_init(&g_ftrace_dropped, 0u);
    atomic_init(&g_oops_count, 0u);
    g_dbg_inited = true;
}

void printk_log(int level, const char *fmt, ...)
{
    char prefix[3];
    char line[HPEC_DBG_LINE_MAX];
    va_list ap;
    int written;

    if (fmt == NULL) {
        hpec_debug_fatal("printk_log: null format");
        return;
    }
    if (level < HPEC_DBG_LEVEL_MIN) {
        level = HPEC_DBG_LEVEL_MIN;
    }
    if (level > HPEC_DBG_LEVEL_MAX) {
        level = HPEC_DBG_LEVEL_MAX;
    }

    prefix[0] = '<';
    prefix[1] = (char)('0' + level);
    prefix[2] = '>';
    hpec_debug_console_write(prefix, sizeof(prefix));

    va_start(ap, fmt);
    written = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (written <= 0) {
        (void)atomic_fetch_add_explicit(&g_log_dropped, 1u,
                                        memory_order_relaxed);
        return;
    }
    hpec_debug_console_write(line, strlen(line));
}

int dynamic_debug_enable(const char *pattern)
{
    uint64_t flags;
    uint32_t i;

    if (pattern == NULL || pattern[0] == '\0' ||
        strlen(pattern) >= HPEC_DBG_PATTERN_MAX) {
        return HPEC_DBG_EINVAL;
    }
    spin_lock_irqsave(&g_dbg_lock, &flags);
    for (i = 0u; i < HPEC_DBG_MAX_PATTERNS; i++) {
        if (g_pattern_used[i] && strcmp(g_patterns[i], pattern) == 0) {
            spin_unlock_irqrestore(&g_dbg_lock, flags);
            return HPEC_DBG_EBUSY;
        }
    }
    for (i = 0u; i < HPEC_DBG_MAX_PATTERNS; i++) {
        if (!g_pattern_used[i]) {
            (void)copy_str(g_patterns[i], HPEC_DBG_PATTERN_MAX, pattern);
            g_pattern_used[i] = true;
            spin_unlock_irqrestore(&g_dbg_lock, flags);
            return HPEC_DBG_OK;
        }
    }
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    return HPEC_DBG_ENOMEM;
}

int dynamic_debug_disable(const char *pattern)
{
    uint64_t flags;
    uint32_t i;

    if (pattern == NULL || pattern[0] == '\0') {
        return HPEC_DBG_EINVAL;
    }
    spin_lock_irqsave(&g_dbg_lock, &flags);
    for (i = 0u; i < HPEC_DBG_MAX_PATTERNS; i++) {
        if (g_pattern_used[i] && strcmp(g_patterns[i], pattern) == 0) {
            g_patterns[i][0] = '\0';
            g_pattern_used[i] = false;
            spin_unlock_irqrestore(&g_dbg_lock, flags);
            return HPEC_DBG_OK;
        }
    }
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    return HPEC_DBG_ENOENT;
}

bool dynamic_debug_enabled(const char *site)
{
    uint64_t flags;
    uint32_t i;
    bool enabled = false;

    if (site == NULL) {
        return false;
    }
    spin_lock_irqsave(&g_dbg_lock, &flags);
    for (i = 0u; i < HPEC_DBG_MAX_PATTERNS; i++) {
        if (g_pattern_used[i] && strstr(site, g_patterns[i]) != NULL) {
            enabled = true;
            break;
        }
    }
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    return enabled;
}

uint32_t dynamic_debug_active_count(void)
{
    uint64_t flags;
    uint32_t i;
    uint32_t count = 0u;

    spin_lock_irqsave(&g_dbg_lock, &flags);
    for (i = 0u; i < HPEC_DBG_MAX_PATTERNS; i++) {
        if (g_pattern_used[i]) {
            count++;
        }
    }
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    return count;
}

int ftrace_function_start(const char *func)
{
    uint64_t flags;
    int status;

    if (func == NULL || func[0] == '\0' ||
        strlen(func) >= HPEC_DBG_PATTERN_MAX) {
        return HPEC_DBG_EINVAL;
    }
    spin_lock_irqsave(&g_dbg_lock, &flags);
    if (g_ftrace_on || g_ftrace_busy) {
        spin_unlock_irqrestore(&g_dbg_lock, flags);
        return HPEC_DBG_EBUSY;
    }
    g_ftrace_busy = true;
    spin_unlock_irqrestore(&g_dbg_lock, flags);

    status = hpec_ftrace_enable(func);

    spin_lock_irqsave(&g_dbg_lock, &flags);
    g_ftrace_busy = false;
    if (status == HPEC_DBG_OK) {
        (void)copy_str(g_ftrace_func, HPEC_DBG_PATTERN_MAX, func);
        g_ftrace_on = true;
    }
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    return status;
}

int ftrace_function_stop(void)
{
    uint64_t flags;

    spin_lock_irqsave(&g_dbg_lock, &flags);
    if (!g_ftrace_on) {
        spin_unlock_irqrestore(&g_dbg_lock, flags);
        return HPEC_DBG_ENOENT;
    }
    if (g_ftrace_busy) {
        spin_unlock_irqrestore(&g_dbg_lock, flags);
        return HPEC_DBG_EBUSY;
    }
    g_ftrace_on = false;
    g_ftrace_busy = true;
    g_ftrace_func[0] = '\0';
    spin_unlock_irqrestore(&g_dbg_lock, flags);

    hpec_ftrace_disable();

    spin_lock_irqsave(&g_dbg_lock, &flags);
    g_ftrace_busy = false;
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    return HPEC_DBG_OK;
}

void ftrace_trace_printk(const char *fmt, ...)
{
    char line[HPEC_DBG_LINE_MAX];
    va_list ap;
    int written;

    if (fmt == NULL) {
        (void)atomic_fetch_add_explicit(&g_ftrace_dropped, 1u,
                                        memory_order_relaxed);
        return;
    }
    if (!g_ftrace_on) {
        (void)atomic_fetch_add_explicit(&g_ftrace_dropped, 1u,
                                        memory_order_relaxed);
        return;
    }
    va_start(ap, fmt);
    written = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (written <= 0) {
        (void)atomic_fetch_add_explicit(&g_ftrace_dropped, 1u,
                                        memory_order_relaxed);
        return;
    }
    hpec_ftrace_emit(line, strlen(line));
}

bool ftrace_active(void)
{
    return g_ftrace_on;
}

uint64_t ftrace_dropped(void)
{
    return atomic_load_explicit(&g_ftrace_dropped, memory_order_relaxed);
}

static kprobe_entry_t *kprobe_lookup_locked(const char *func)
{
    uint32_t i;

    for (i = 0u; i < HPEC_DBG_MAX_PROBES; i++) {
        if (g_probes[i].used && strcmp(g_probes[i].func, func) == 0) {
            return &g_probes[i];
        }
    }
    return NULL;
}

int kprobe_register(const char *func, kprobe_handler_t pre,
                    kprobe_handler_t post)
{
    uint64_t flags;
    uint32_t i;
    uint32_t slot = HPEC_DBG_MAX_PROBES;
    int status;

    if (func == NULL || func[0] == '\0' ||
        strlen(func) >= HPEC_DBG_PATTERN_MAX) {
        return HPEC_DBG_EINVAL;
    }
    if (pre == NULL && post == NULL) {
        return HPEC_DBG_EINVAL;
    }

    spin_lock_irqsave(&g_dbg_lock, &flags);
    if (kprobe_lookup_locked(func) != NULL) {
        spin_unlock_irqrestore(&g_dbg_lock, flags);
        return HPEC_DBG_EBUSY;
    }
    for (i = 0u; i < HPEC_DBG_MAX_PROBES; i++) {
        if (!g_probes[i].used && !g_probes[i].busy) {
            slot = i;
            g_probes[i].busy = true;   /* 预留槽位 */
            break;
        }
    }
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    if (slot == HPEC_DBG_MAX_PROBES) {
        return HPEC_DBG_ENOMEM;
    }

    status = hpec_kprobe_install(func, pre, post);

    spin_lock_irqsave(&g_dbg_lock, &flags);
    g_probes[slot].busy = false;
    if (status == HPEC_DBG_OK) {
        (void)copy_str(g_probes[slot].func, HPEC_DBG_PATTERN_MAX, func);
        g_probes[slot].pre = pre;
        g_probes[slot].post = post;
        g_probes[slot].used = true;
    }
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    return status;
}

int kprobe_unregister(const char *func)
{
    uint64_t flags;
    kprobe_entry_t *probe;

    if (func == NULL || func[0] == '\0') {
        return HPEC_DBG_EINVAL;
    }
    spin_lock_irqsave(&g_dbg_lock, &flags);
    probe = kprobe_lookup_locked(func);
    if (probe == NULL) {
        spin_unlock_irqrestore(&g_dbg_lock, flags);
        return HPEC_DBG_ENOENT;
    }
    if (probe->busy) {
        spin_unlock_irqrestore(&g_dbg_lock, flags);
        return HPEC_DBG_EBUSY;
    }
    probe->busy = true;
    probe->used = false;
    probe->pre = NULL;
    probe->post = NULL;
    probe->func[0] = '\0';
    spin_unlock_irqrestore(&g_dbg_lock, flags);

    hpec_kprobe_remove(func);

    spin_lock_irqsave(&g_dbg_lock, &flags);
    probe->busy = false;
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    return HPEC_DBG_OK;
}

int kprobe_dispatch(const char *func, void *regs, bool post)
{
    uint64_t flags;
    kprobe_entry_t *probe;
    kprobe_handler_t handler;

    if (func == NULL) {
        return HPEC_DBG_EINVAL;
    }
    spin_lock_irqsave(&g_dbg_lock, &flags);
    probe = kprobe_lookup_locked(func);
    if (probe == NULL) {
        spin_unlock_irqrestore(&g_dbg_lock, flags);
        return HPEC_DBG_ENOENT;
    }
    handler = post ? probe->post : probe->pre;
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    if (handler == NULL) {
        return HPEC_DBG_OK;
    }
    return handler(regs);
}

uint32_t kprobe_count(void)
{
    uint64_t flags;
    uint32_t i;
    uint32_t count = 0u;

    spin_lock_irqsave(&g_dbg_lock, &flags);
    for (i = 0u; i < HPEC_DBG_MAX_PROBES; i++) {
        if (g_probes[i].used) {
            count++;
        }
    }
    spin_unlock_irqrestore(&g_dbg_lock, flags);
    return count;
}

void panic_dump_registers(void)
{
    bool expected = false;

    /* CAS 保证并发调用只有一次真正转储，防止递归与重复输出。 */
    if (!atomic_compare_exchange_strong_explicit(&g_panic_dumped, &expected,
                                                  true, memory_order_acq_rel,
                                                  memory_order_acquire)) {
        return;
    }
    hpec_debug_dump_registers();
}

void panic_store_stack(void)
{
    hpec_debug_capture_stack();
}

void kernel_oops_report(uintptr_t pc, uintptr_t lr)
{
    (void)atomic_fetch_add_explicit(&g_oops_count, 1u, memory_order_relaxed);
    printk_log(2, "oops: pc=%lx lr=%lx", (unsigned long)pc,
               (unsigned long)lr);
    hpec_debug_oops(pc, lr);
}

uint64_t kernel_oops_count(void)
{
    return atomic_load_explicit(&g_oops_count, memory_order_relaxed);
}

int kasan_enable(bool enable)
{
    if (enable && !hpec_debug_kasan_supported()) {
        return HPEC_DBG_ENOSYS;
    }
    g_kasan_on = enable;
    return HPEC_DBG_OK;
}

bool kasan_enabled(void)
{
    return g_kasan_on;
}

int kasan_check_range(uintptr_t addr, size_t size)
{
    if (!g_kasan_on) {
        return HPEC_DBG_OK;
    }
    if (addr == 0u) {
        return HPEC_DBG_EINVAL;
    }
    if (size == 0u) {
        return HPEC_DBG_OK;
    }
    if (addr + size < addr) {
        return HPEC_DBG_EINVAL;
    }
    return hpec_debug_kasan_check(addr, size);
}

uint64_t debug_log_dropped(void)
{
    return atomic_load_explicit(&g_log_dropped, memory_order_relaxed);
}
