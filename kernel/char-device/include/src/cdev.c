/*
 * cdev.c —— 字符设备实现
 * 职责: 静态 cdev 注册表、open/release 计数、file_operations 分派、用户拷贝/等待钩子。
 */

#include "cdev.h"
#include "lock.h"

#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_CDEV_WEAK __attribute__((weak))
#else
#define HPEC_CDEV_WEAK
#endif

static cdev_t g_cdevs[HPEC_CDEV_MAX];
static spinlock_t g_cdev_lock;
static bool g_cdev_inited;

static bool str_equal(const char *a, const char *b)
{
    size_t i = 0u;

    if (a == NULL || b == NULL) {
        return false;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return false;
        }
        i++;
    }
    return a[i] == b[i];
}

HPEC_CDEV_WEAK int hpec_cdev_copy_to_user(void *to, const void *from,
                                          size_t len)
{
    if (to == NULL || from == NULL) {
        return HPEC_EINVAL;
    }
    memcpy(to, from, len);
    return 0;
}

HPEC_CDEV_WEAK int hpec_cdev_copy_from_user(void *to, const void *from,
                                            size_t len)
{
    if (to == NULL || from == NULL) {
        return HPEC_EINVAL;
    }
    memcpy(to, from, len);
    return 0;
}

HPEC_CDEV_WEAK void hpec_cdev_wait_sleep(void *wait)
{
    (void)wait;
    hpec_lock_cpu_relax();
}

HPEC_CDEV_WEAK void hpec_cdev_wait_wake(void *wait)
{
    (void)wait;
}

HPEC_CDEV_WEAK void hpec_cdev_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void cdev_init(void)
{
    uint32_t i;

    if (g_cdev_inited) {
        return;
    }
    spin_lock_init(&g_cdev_lock);
    for (i = 0u; i < HPEC_CDEV_MAX; i++) {
        g_cdevs[i].name = NULL;
        g_cdevs[i].ops = NULL;
        g_cdevs[i].major = 0u;
        g_cdevs[i].minor = 0u;
        g_cdevs[i].open_count = 0u;
        g_cdevs[i].registered = false;
    }
    g_cdev_inited = true;
}

static cdev_t *cdev_lookup_by_name(const char *name)
{
    uint32_t i;

    if (name == NULL) {
        return NULL;
    }
    for (i = 0u; i < HPEC_CDEV_MAX; i++) {
        if (g_cdevs[i].registered && str_equal(g_cdevs[i].name, name)) {
            return &g_cdevs[i];
        }
    }
    return NULL;
}

int cdev_register(const char *name, const cdev_ops_t *ops, uint32_t *major,
                  uint32_t *minor)
{
    uint64_t flags;
    uint32_t i;

    if (name == NULL || ops == NULL) {
        return HPEC_CDEV_EINVAL;
    }
    spin_lock_irqsave(&g_cdev_lock, &flags);
    if (cdev_lookup_by_name(name) != NULL) {
        spin_unlock_irqrestore(&g_cdev_lock, flags);
        return HPEC_CDEV_EBUSY;
    }
    for (i = 0u; i < HPEC_CDEV_MAX; i++) {
        if (!g_cdevs[i].registered) {
            g_cdevs[i].name = name;
            g_cdevs[i].ops = ops;
            g_cdevs[i].major = HPEC_CDEV_MAJOR_BASE + i;
            g_cdevs[i].minor = 0u;
            g_cdevs[i].open_count = 0u;
            g_cdevs[i].registered = true;
            if (major != NULL) {
                *major = g_cdevs[i].major;
            }
            if (minor != NULL) {
                *minor = g_cdevs[i].minor;
            }
            spin_unlock_irqrestore(&g_cdev_lock, flags);
            return HPEC_CDEV_OK;
        }
    }
    spin_unlock_irqrestore(&g_cdev_lock, flags);
    return HPEC_CDEV_ENOMEM;
}

int cdev_unregister(const char *name, uint32_t major, uint32_t minor)
{
    uint64_t flags;
    cdev_t *dev;

    if (name == NULL) {
        return HPEC_CDEV_EINVAL;
    }
    spin_lock_irqsave(&g_cdev_lock, &flags);
    dev = cdev_lookup_by_name(name);
    if (dev == NULL || dev->major != major || dev->minor != minor) {
        spin_unlock_irqrestore(&g_cdev_lock, flags);
        return HPEC_CDEV_ENOENT;
    }
    if (dev->open_count != 0u) {
        spin_unlock_irqrestore(&g_cdev_lock, flags);
        return HPEC_CDEV_EBUSY;
    }
    dev->registered = false;
    dev->name = NULL;
    dev->ops = NULL;
    dev->major = 0u;
    dev->minor = 0u;
    dev->open_count = 0u;
    spin_unlock_irqrestore(&g_cdev_lock, flags);
    return HPEC_CDEV_OK;
}

int cdev_open(const char *name, void *inode, void *file)
{
    uint64_t flags;
    cdev_t *dev;
    const cdev_ops_t *ops;
    int status = HPEC_CDEV_OK;

    if (name == NULL) {
        return HPEC_CDEV_EINVAL;
    }
    spin_lock_irqsave(&g_cdev_lock, &flags);
    dev = cdev_lookup_by_name(name);
    if (dev == NULL) {
        spin_unlock_irqrestore(&g_cdev_lock, flags);
        return HPEC_CDEV_ENOENT;
    }
    dev->open_count++;
    ops = dev->ops;
    spin_unlock_irqrestore(&g_cdev_lock, flags);

    if (ops->open != NULL) {
        status = ops->open(inode, file);
        if (status != HPEC_CDEV_OK) {
            spin_lock_irqsave(&g_cdev_lock, &flags);
            dev->open_count--;
            spin_unlock_irqrestore(&g_cdev_lock, flags);
        }
    }
    return status;
}

int cdev_release(const char *name, void *inode, void *file)
{
    uint64_t flags;
    cdev_t *dev;
    const cdev_ops_t *ops;
    int status = HPEC_CDEV_OK;

    if (name == NULL) {
        return HPEC_CDEV_EINVAL;
    }
    spin_lock_irqsave(&g_cdev_lock, &flags);
    dev = cdev_lookup_by_name(name);
    if (dev == NULL || dev->open_count == 0u) {
        spin_unlock_irqrestore(&g_cdev_lock, flags);
        return HPEC_CDEV_ENOENT;
    }
    ops = dev->ops;
    spin_unlock_irqrestore(&g_cdev_lock, flags);

    if (ops->release != NULL) {
        status = ops->release(inode, file);
    }
    spin_lock_irqsave(&g_cdev_lock, &flags);
    if (dev->open_count != 0u) {
        dev->open_count--;
    }
    spin_unlock_irqrestore(&g_cdev_lock, flags);
    return status;
}

static const cdev_ops_t *find_ops(const char *name)
{
    uint64_t flags;
    cdev_t *dev;
    const cdev_ops_t *ops;

    spin_lock_irqsave(&g_cdev_lock, &flags);
    dev = cdev_lookup_by_name(name);
    ops = dev != NULL ? dev->ops : NULL;
    spin_unlock_irqrestore(&g_cdev_lock, flags);
    return ops;
}

ssize_t cdev_read(const char *name, void *file, char *buf, size_t len,
                  uint64_t off)
{
    const cdev_ops_t *ops = find_ops(name);

    if (ops == NULL || ops->read == NULL || (buf == NULL && len != 0u)) {
        return HPEC_EINVAL;
    }
    return ops->read(file, buf, len, off);
}

ssize_t cdev_write(const char *name, void *file, const char *buf, size_t len,
                   uint64_t off)
{
    const cdev_ops_t *ops = find_ops(name);

    if (ops == NULL || ops->write == NULL || (buf == NULL && len != 0u)) {
        return HPEC_EINVAL;
    }
    return ops->write(file, buf, len, off);
}

int cdev_ioctl(const char *name, void *file, uint32_t cmd, uintptr_t arg)
{
    const cdev_ops_t *ops = find_ops(name);

    if (ops == NULL || ops->ioctl == NULL) {
        return HPEC_CDEV_ENOSYS;
    }
    return ops->ioctl(file, cmd, arg);
}

int cdev_mmap(const char *name, void *file, void *vma)
{
    const cdev_ops_t *ops = find_ops(name);

    if (ops == NULL || ops->mmap == NULL) {
        return HPEC_CDEV_ENOSYS;
    }
    return ops->mmap(file, vma);
}

unsigned int cdev_poll(const char *name, void *file, void *wait)
{
    const cdev_ops_t *ops = find_ops(name);

    if (ops == NULL || ops->poll == NULL) {
        return 0u;
    }
    return ops->poll(file, wait);
}

int copy_to_user(void *to, const void *from, size_t len)
{
    if (len == 0u) {
        return 0;
    }
    if (to == NULL || from == NULL) {
        return HPEC_EINVAL;
    }
    return hpec_cdev_copy_to_user(to, from, len);
}

int copy_from_user(void *to, const void *from, size_t len)
{
    if (len == 0u) {
        return 0;
    }
    if (to == NULL || from == NULL) {
        return HPEC_EINVAL;
    }
    return hpec_cdev_copy_from_user(to, from, len);
}

void wait_queue_sleep(void *wait)
{
    if (wait == NULL) {
        hpec_cdev_fatal("wait_queue_sleep: null");
        return;
    }
    hpec_cdev_wait_sleep(wait);
}

void wait_queue_wake(void *wait)
{
    if (wait == NULL) {
        hpec_cdev_fatal("wait_queue_wake: null");
        return;
    }
    hpec_cdev_wait_wake(wait);
}
