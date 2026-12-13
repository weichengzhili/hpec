/*
 * security.c —— 内核安全实现
 * 职责: 能力表、LSM 钩子表与强制检查、seccomp 白名单、ASLR/NX、审计计数。
 */

#include "security.h"
#include "lock.h"

#include <stdatomic.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_SEC_WEAK __attribute__((weak))
#else
#define HPEC_SEC_WEAK
#endif

typedef struct {
    uint32_t pid;
    capability_mask_t caps;
    bool used;
} sec_subject_t;

typedef struct {
    char name[HPEC_SEC_NAME_MAX];
    uint32_t op;
    lsm_hook_t hook;
    bool used;
} sec_hook_t;

typedef struct {
    uint32_t pid;
    uint32_t count;
    uint32_t syscalls[HPEC_SEC_MAX_SYSCALLS];
    bool used;
} sec_filter_t;

#define HPEC_SEC_MAX_NX_REGIONS 32u

static sec_subject_t g_subjects[HPEC_SEC_MAX_SUBJECTS];
static sec_hook_t g_hooks[HPEC_SEC_MAX_HOOKS];
static sec_filter_t g_filters[HPEC_SEC_MAX_FILTERS];
static char g_policy_name[HPEC_SEC_NAME_MAX];
static spinlock_t g_sec_lock;
static _Atomic uint64_t g_audit_count;
static bool g_enforcing;
static bool g_aslr;
static uintptr_t g_nx_region[HPEC_SEC_MAX_NX_REGIONS];
static uint32_t g_nx_count;
static bool g_sec_inited;

HPEC_SEC_WEAK int hpec_sec_set_aslr(bool enable)
{
    (void)enable;
    return HPEC_SEC_ENOSYS;
}

HPEC_SEC_WEAK int hpec_sec_set_nx(uintptr_t region, bool enable)
{
    (void)region;
    (void)enable;
    return HPEC_SEC_ENOSYS;
}

HPEC_SEC_WEAK void hpec_sec_audit(uint32_t event_id, uint32_t subject,
                                  uint32_t result)
{
    (void)event_id;
    (void)subject;
    (void)result;
}

HPEC_SEC_WEAK void hpec_sec_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void security_init(void)
{
    uint32_t i;

    if (g_sec_inited) {
        return;
    }
    spin_lock_init(&g_sec_lock);
    for (i = 0u; i < HPEC_SEC_MAX_SUBJECTS; i++) {
        g_subjects[i].pid = 0u;
        g_subjects[i].caps = 0u;
        g_subjects[i].used = false;
    }
    for (i = 0u; i < HPEC_SEC_MAX_HOOKS; i++) {
        g_hooks[i].name[0] = '\0';
        g_hooks[i].op = 0u;
        g_hooks[i].hook = NULL;
        g_hooks[i].used = false;
    }
    for (i = 0u; i < HPEC_SEC_MAX_FILTERS; i++) {
        g_filters[i].pid = 0u;
        g_filters[i].count = 0u;
        g_filters[i].used = false;
    }
    for (i = 0u; i < HPEC_SEC_MAX_NX_REGIONS; i++) {
        g_nx_region[i] = 0u;
    }
    g_policy_name[0] = '\0';
    atomic_init(&g_audit_count, 0u);
    g_enforcing = false;
    g_aslr = false;
    g_nx_count = 0u;
    g_sec_inited = true;
}

void security_audit_log(uint32_t event_id, uint32_t subject, uint32_t result)
{
    (void)atomic_fetch_add_explicit(&g_audit_count, 1u, memory_order_relaxed);
    hpec_sec_audit(event_id, subject, result);
}

uint64_t security_audit_count(void)
{
    return atomic_load_explicit(&g_audit_count, memory_order_relaxed);
}

static sec_subject_t *sec_lookup_subject_locked(uint32_t pid)
{
    uint32_t i;

    for (i = 0u; i < HPEC_SEC_MAX_SUBJECTS; i++) {
        if (g_subjects[i].used && g_subjects[i].pid == pid) {
            return &g_subjects[i];
        }
    }
    return NULL;
}

static sec_subject_t *alloc_subject_locked(uint32_t pid)
{
    uint32_t i;

    for (i = 0u; i < HPEC_SEC_MAX_SUBJECTS; i++) {
        if (!g_subjects[i].used) {
            g_subjects[i].used = true;
            g_subjects[i].pid = pid;
            g_subjects[i].caps = 0u;
            return &g_subjects[i];
        }
    }
    return NULL;
}

hpec_sec_status_t security_check_capability(uint32_t pid, capability_mask_t cap,
                                            bool *allowed)
{
    uint64_t irq_flags;
    sec_subject_t *subject;

    if (allowed == NULL) {
        return HPEC_SEC_EINVAL;
    }
    *allowed = false;
    if (cap == 0u || (cap & ~HPEC_SEC_CAP_ALL) != 0u) {
        return HPEC_SEC_EINVAL;
    }
    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    subject = sec_lookup_subject_locked(pid);
    if (subject != NULL && (subject->caps & cap) == cap) {
        *allowed = true;
    }
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);

    if (!*allowed) {
        security_audit_log(HPEC_SEC_EVENT_CAP_DENY, pid, (uint32_t)cap);
    }
    return HPEC_SEC_OK;
}

int security_set_capability(uint32_t pid, capability_mask_t cap)
{
    uint64_t irq_flags;
    sec_subject_t *subject;

    if (cap == 0u || (cap & ~HPEC_SEC_CAP_ALL) != 0u) {
        return HPEC_SEC_EINVAL;
    }
    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    subject = sec_lookup_subject_locked(pid);
    if (subject == NULL) {
        subject = alloc_subject_locked(pid);
        if (subject == NULL) {
            spin_unlock_irqrestore(&g_sec_lock, irq_flags);
            return HPEC_SEC_ENOMEM;
        }
    }
    subject->caps |= cap;
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return HPEC_SEC_OK;
}

int security_drop_capability(uint32_t pid, capability_mask_t cap)
{
    uint64_t irq_flags;
    sec_subject_t *subject;

    if (cap == 0u || (cap & ~HPEC_SEC_CAP_ALL) != 0u) {
        return HPEC_SEC_EINVAL;
    }
    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    subject = sec_lookup_subject_locked(pid);
    if (subject == NULL) {
        spin_unlock_irqrestore(&g_sec_lock, irq_flags);
        return HPEC_SEC_ENOENT;
    }
    subject->caps &= ~cap;
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return HPEC_SEC_OK;
}

capability_mask_t security_get_capability(uint32_t pid)
{
    uint64_t irq_flags;
    sec_subject_t *subject;
    capability_mask_t caps;

    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    subject = sec_lookup_subject_locked(pid);
    caps = subject != NULL ? subject->caps : 0u;
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return caps;
}

static sec_hook_t *sec_lookup_hook_locked(const char *name, uint32_t op)
{
    uint32_t i;

    for (i = 0u; i < HPEC_SEC_MAX_HOOKS; i++) {
        if (g_hooks[i].used && g_hooks[i].op == op &&
            strcmp(g_hooks[i].name, name) == 0) {
            return &g_hooks[i];
        }
    }
    return NULL;
}

int lsm_register_hook(const char *name, uint32_t op, lsm_hook_t hook)
{
    uint64_t irq_flags;
    uint32_t i;
    uint32_t slot = HPEC_SEC_MAX_HOOKS;
    size_t len;

    if (name == NULL || hook == NULL) {
        return HPEC_SEC_EINVAL;
    }
    if (op == 0u || (op & ~HPEC_LSM_OP_ALL) != 0u) {
        return HPEC_SEC_EINVAL;
    }
    len = strlen(name);
    if (len == 0u || len >= HPEC_SEC_NAME_MAX) {
        return HPEC_SEC_EINVAL;
    }

    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    if (sec_lookup_hook_locked(name, op) != NULL) {
        spin_unlock_irqrestore(&g_sec_lock, irq_flags);
        return HPEC_SEC_EBUSY;
    }
    for (i = 0u; i < HPEC_SEC_MAX_HOOKS; i++) {
        if (!g_hooks[i].used) {
            slot = i;
            break;
        }
    }
    if (slot == HPEC_SEC_MAX_HOOKS) {
        spin_unlock_irqrestore(&g_sec_lock, irq_flags);
        return HPEC_SEC_ENOMEM;
    }
    memcpy(g_hooks[slot].name, name, len + 1u);
    g_hooks[slot].op = op;
    g_hooks[slot].hook = hook;
    g_hooks[slot].used = true;
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return HPEC_SEC_OK;
}

int lsm_unregister_hook(const char *name, uint32_t op)
{
    uint64_t irq_flags;
    sec_hook_t *hook;

    if (name == NULL) {
        return HPEC_SEC_EINVAL;
    }
    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    hook = sec_lookup_hook_locked(name, op);
    if (hook == NULL) {
        spin_unlock_irqrestore(&g_sec_lock, irq_flags);
        return HPEC_SEC_ENOENT;
    }
    hook->used = false;
    hook->name[0] = '\0';
    hook->op = 0u;
    hook->hook = NULL;
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return HPEC_SEC_OK;
}

int lsm_enforce(const char *policy_name)
{
    uint64_t irq_flags;
    uint32_t i;
    uint32_t hooks = 0u;
    size_t len;

    if (policy_name == NULL) {
        return HPEC_SEC_EINVAL;
    }
    len = strlen(policy_name);
    if (len == 0u || len >= HPEC_SEC_NAME_MAX) {
        return HPEC_SEC_EINVAL;
    }

    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    for (i = 0u; i < HPEC_SEC_MAX_HOOKS; i++) {
        if (g_hooks[i].used) {
            hooks++;
        }
    }
    if (hooks == 0u) {
        /* 空策略强制等于全拒绝，属于配置错误，必须显式失败。 */
        spin_unlock_irqrestore(&g_sec_lock, irq_flags);
        return HPEC_SEC_EBUSY;
    }
    memcpy(g_policy_name, policy_name, len + 1u);
    g_enforcing = true;
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return HPEC_SEC_OK;
}

int lsm_disable(void)
{
    uint64_t irq_flags;

    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    g_enforcing = false;
    g_policy_name[0] = '\0';
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return HPEC_SEC_OK;
}

bool lsm_enforcing(void)
{
    return g_enforcing;
}

hpec_sec_status_t lsm_check(void *subject, void *object, uint32_t op,
                            bool *allowed)
{
    uint64_t irq_flags;
    lsm_hook_t local[HPEC_SEC_MAX_HOOKS];
    uint32_t count = 0u;
    uint32_t i;
    bool enforcing;
    bool denied = false;

    if (allowed == NULL) {
        return HPEC_SEC_EINVAL;
    }
    *allowed = false;
    if (op == 0u || (op & ~HPEC_LSM_OP_ALL) != 0u) {
        return HPEC_SEC_EINVAL;
    }
    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    enforcing = g_enforcing;
    if (enforcing) {
        for (i = 0u; i < HPEC_SEC_MAX_HOOKS; i++) {
            if (g_hooks[i].used && (g_hooks[i].op & op) != 0u) {
                local[count] = g_hooks[i].hook;
                count++;
            }
        }
    }
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);

    if (!enforcing) {
        *allowed = true;
        return HPEC_SEC_OK;
    }
    if (count == 0u) {
        /* 失败关闭：无策略覆盖即拒绝。 */
        security_audit_log(HPEC_SEC_EVENT_LSM_DENY, 0u, op);
        return HPEC_SEC_OK;
    }
    for (i = 0u; i < count; i++) {
        if (local[i] != NULL && local[i](subject, object, op) != 0) {
            denied = true;
            break;
        }
    }
    if (denied) {
        security_audit_log(HPEC_SEC_EVENT_LSM_DENY, 0u, op);
    } else {
        *allowed = true;
    }
    return HPEC_SEC_OK;
}

static sec_filter_t *sec_lookup_filter_locked(uint32_t pid)
{
    uint32_t i;

    for (i = 0u; i < HPEC_SEC_MAX_FILTERS; i++) {
        if (g_filters[i].used && g_filters[i].pid == pid) {
            return &g_filters[i];
        }
    }
    return NULL;
}

int seccomp_install_filter(uint32_t pid, const uint32_t *allowed_syscalls,
                           uint32_t count)
{
    uint64_t irq_flags;
    sec_filter_t *filter;
    uint32_t i;
    uint32_t slot = HPEC_SEC_MAX_FILTERS;

    if (allowed_syscalls == NULL || count == 0u ||
        count > HPEC_SEC_MAX_SYSCALLS) {
        return HPEC_SEC_EINVAL;
    }
    for (i = 1u; i < count; i++) {
        if (allowed_syscalls[i] <= allowed_syscalls[i - 1u]) {
            /* 必须严格递增：保证唯一且可二分查找。 */
            return HPEC_SEC_EINVAL;
        }
    }

    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    filter = sec_lookup_filter_locked(pid);
    if (filter == NULL) {
        for (i = 0u; i < HPEC_SEC_MAX_FILTERS; i++) {
            if (!g_filters[i].used) {
                slot = i;
                break;
            }
        }
        if (slot == HPEC_SEC_MAX_FILTERS) {
            spin_unlock_irqrestore(&g_sec_lock, irq_flags);
            return HPEC_SEC_ENOMEM;
        }
        filter = &g_filters[slot];
        filter->used = true;
        filter->pid = pid;
    }
    memcpy(filter->syscalls, allowed_syscalls,
           (size_t)count * sizeof(allowed_syscalls[0]));
    filter->count = count;
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return HPEC_SEC_OK;
}

int seccomp_remove_filter(uint32_t pid)
{
    uint64_t irq_flags;
    sec_filter_t *filter;

    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    filter = sec_lookup_filter_locked(pid);
    if (filter == NULL) {
        spin_unlock_irqrestore(&g_sec_lock, irq_flags);
        return HPEC_SEC_ENOENT;
    }
    filter->used = false;
    filter->pid = 0u;
    filter->count = 0u;
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return HPEC_SEC_OK;
}

hpec_sec_status_t seccomp_check_syscall(uint32_t pid, uint32_t nr,
                                        bool *allowed)
{
    uint64_t irq_flags;
    sec_filter_t *filter;
    uint32_t lo;
    uint32_t hi;
    bool found = false;

    if (allowed == NULL) {
        return HPEC_SEC_EINVAL;
    }
    *allowed = false;
    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    filter = sec_lookup_filter_locked(pid);
    if (filter == NULL) {
        /* 无过滤器：默认允许，与既有语义一致。 */
        spin_unlock_irqrestore(&g_sec_lock, irq_flags);
        *allowed = true;
        return HPEC_SEC_OK;
    }
    lo = 0u;
    hi = filter->count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (filter->syscalls[mid] == nr) {
            found = true;
            break;
        }
        if (filter->syscalls[mid] < nr) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);

    if (!found) {
        security_audit_log(HPEC_SEC_EVENT_SECCOMP_DENY, pid, nr);
    } else {
        *allowed = true;
    }
    return HPEC_SEC_OK;
}

int security_set_aslr(bool enable)
{
    int ret = hpec_sec_set_aslr(enable);

    if (ret != HPEC_SEC_OK) {
        return ret;
    }
    g_aslr = enable;
    return HPEC_SEC_OK;
}

bool security_aslr_enabled(void)
{
    return g_aslr;
}

int security_set_nx(uintptr_t region, bool enable)
{
    uint64_t irq_flags;
    uint32_t i;
    uint32_t slot = HPEC_SEC_MAX_NX_REGIONS;
    int ret;

    if (region == 0u || (region & (HPEC_SEC_PAGE_SIZE - 1u)) != 0u) {
        return HPEC_SEC_EINVAL;
    }
    ret = hpec_sec_set_nx(region, enable);
    if (ret != HPEC_SEC_OK) {
        return ret;
    }

    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    for (i = 0u; i < g_nx_count; i++) {
        if (g_nx_region[i] == region) {
            slot = i;
            break;
        }
    }
    if (enable) {
        if (slot == HPEC_SEC_MAX_NX_REGIONS) {
            if (g_nx_count >= HPEC_SEC_MAX_NX_REGIONS) {
                spin_unlock_irqrestore(&g_sec_lock, irq_flags);
                return HPEC_SEC_ENOMEM;
            }
            g_nx_region[g_nx_count] = region;
            g_nx_count++;
        }
        /* 已登记则幂等，不重复计数 */
    } else if (slot != HPEC_SEC_MAX_NX_REGIONS) {
        g_nx_region[slot] = g_nx_region[g_nx_count - 1u];
        g_nx_region[g_nx_count - 1u] = 0u;
        g_nx_count--;
    }
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return HPEC_SEC_OK;
}

uint32_t security_nx_regions(void)
{
    uint64_t irq_flags;
    uint32_t count;

    spin_lock_irqsave(&g_sec_lock, &irq_flags);
    count = g_nx_count;
    spin_unlock_irqrestore(&g_sec_lock, irq_flags);
    return count;
}
