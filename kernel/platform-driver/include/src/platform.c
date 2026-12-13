/*
 * platform.c —— 平台驱动实现
 * 职责: 静态 platform 设备/驱动注册表、compatible 匹配、资源获取、DT 钩子。
 */

#include "platform.h"

#include <stdint.h>

#include "lock.h"

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_PLATFORM_WEAK __attribute__((weak))
#else
#define HPEC_PLATFORM_WEAK
#endif

static platform_device_t *g_devices[HPEC_PLATFORM_MAX_DEVICES];
static platform_driver_t *g_drivers[HPEC_PLATFORM_MAX_DRIVERS];
static spinlock_t g_platform_lock;
static bool g_platform_inited;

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

static bool compatible_match(platform_device_t *dev, platform_driver_t *drv)
{
    uint32_t i;

    if (dev->compatible == NULL || drv->of_match_table == NULL) {
        return false;
    }
    for (i = 0u; drv->of_match_table[i] != NULL; i++) {
        if (str_equal(dev->compatible, drv->of_match_table[i])) {
            return true;
        }
    }
    return false;
}

HPEC_PLATFORM_WEAK bool hpec_of_device_is_available(void *node)
{
    (void)node;
    return false;
}

HPEC_PLATFORM_WEAK const void *hpec_of_get_property(void *node, const char *name,
                                                     int *len)
{
    (void)node;
    (void)name;
    if (len != NULL) {
        *len = 0;
    }
    return NULL;
}

HPEC_PLATFORM_WEAK uint32_t hpec_of_get_interrupt(void *node, uint32_t index)
{
    (void)node;
    (void)index;
    return 0u;
}

HPEC_PLATFORM_WEAK void hpec_platform_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void platform_driver_init(void)
{
    uint32_t i;

    if (g_platform_inited) {
        return;
    }
    spin_lock_init(&g_platform_lock);
    for (i = 0u; i < HPEC_PLATFORM_MAX_DEVICES; i++) {
        g_devices[i] = NULL;
    }
    for (i = 0u; i < HPEC_PLATFORM_MAX_DRIVERS; i++) {
        g_drivers[i] = NULL;
    }
    g_platform_inited = true;
}

static int probe_device(platform_device_t *dev, platform_driver_t *drv)
{
    int ret;

    dev->driver = drv;
    dev->bound = false;
    ret = drv->probe != NULL ? drv->probe(dev) : HPEC_PLATFORM_OK;
    if (ret == HPEC_PLATFORM_OK) {
        dev->bound = true;
    } else {
        dev->driver = NULL;
    }
    return ret;
}

int platform_device_register(platform_device_t *dev)
{
    uint64_t flags;
    uint32_t i;
    platform_driver_t *matched = NULL;
    int ret = HPEC_PLATFORM_OK;

    if (dev == NULL || dev->name == NULL || dev->compatible == NULL) {
        return HPEC_PLATFORM_EINVAL;
    }
    if (dev->resource_count != 0u && dev->resources == NULL) {
        return HPEC_PLATFORM_EINVAL;
    }
    spin_lock_irqsave(&g_platform_lock, &flags);
    if (dev->registered) {
        spin_unlock_irqrestore(&g_platform_lock, flags);
        return HPEC_PLATFORM_EBUSY;
    }
    for (i = 0u; i < HPEC_PLATFORM_MAX_DEVICES; i++) {
        if (g_devices[i] == NULL) {
            g_devices[i] = dev;
            dev->registered = true;
            dev->bound = false;
            dev->driver = NULL;
            break;
        }
    }
    if (i == HPEC_PLATFORM_MAX_DEVICES) {
        spin_unlock_irqrestore(&g_platform_lock, flags);
        return HPEC_PLATFORM_ENOMEM;
    }
    for (i = 0u; i < HPEC_PLATFORM_MAX_DRIVERS; i++) {
        if (g_drivers[i] != NULL && compatible_match(dev, g_drivers[i])) {
            matched = g_drivers[i];
            break;
        }
    }
    spin_unlock_irqrestore(&g_platform_lock, flags);

    if (matched != NULL) {
        ret = probe_device(dev, matched);
    }
    return ret;
}

int platform_device_unregister(platform_device_t *dev)
{
    uint64_t flags;
    platform_driver_t *drv;
    uint32_t i;

    if (dev == NULL || !dev->registered) {
        return HPEC_PLATFORM_EINVAL;
    }
    spin_lock_irqsave(&g_platform_lock, &flags);
    drv = dev->bound ? dev->driver : NULL;
    dev->bound = false;
    dev->driver = NULL;
    for (i = 0u; i < HPEC_PLATFORM_MAX_DEVICES; i++) {
        if (g_devices[i] == dev) {
            g_devices[i] = NULL;
            break;
        }
    }
    dev->registered = false;
    spin_unlock_irqrestore(&g_platform_lock, flags);

    if (drv != NULL && drv->remove != NULL) {
        drv->remove(dev);
    }
    return HPEC_PLATFORM_OK;
}

int platform_driver_register(platform_driver_t *drv)
{
    uint64_t flags;
    uint32_t i;
    int ret = HPEC_PLATFORM_OK;

    if (drv == NULL || drv->name == NULL || drv->of_match_table == NULL) {
        return HPEC_PLATFORM_EINVAL;
    }
    spin_lock_irqsave(&g_platform_lock, &flags);
    if (drv->registered) {
        spin_unlock_irqrestore(&g_platform_lock, flags);
        return HPEC_PLATFORM_EBUSY;
    }
    for (i = 0u; i < HPEC_PLATFORM_MAX_DRIVERS; i++) {
        if (g_drivers[i] == NULL) {
            g_drivers[i] = drv;
            drv->registered = true;
            break;
        }
    }
    if (i == HPEC_PLATFORM_MAX_DRIVERS) {
        spin_unlock_irqrestore(&g_platform_lock, flags);
        return HPEC_PLATFORM_ENOMEM;
    }
    spin_unlock_irqrestore(&g_platform_lock, flags);

    for (i = 0u; i < HPEC_PLATFORM_MAX_DEVICES; i++) {
        platform_device_t *dev;
        spin_lock_irqsave(&g_platform_lock, &flags);
        dev = g_devices[i];
        if (dev != NULL && !dev->bound && dev->driver == NULL &&
            compatible_match(dev, drv)) {
            dev->driver = drv;
            spin_unlock_irqrestore(&g_platform_lock, flags);
            ret = probe_device(dev, drv);
            if (ret != HPEC_PLATFORM_OK) {
                break;
            }
        } else {
            spin_unlock_irqrestore(&g_platform_lock, flags);
        }
    }
    return ret;
}

int platform_driver_unregister(platform_driver_t *drv)
{
    uint64_t flags;
    uint32_t i;

    if (drv == NULL || !drv->registered) {
        return HPEC_PLATFORM_EINVAL;
    }
    spin_lock_irqsave(&g_platform_lock, &flags);
    for (i = 0u; i < HPEC_PLATFORM_MAX_DEVICES; i++) {
        if (g_devices[i] != NULL && g_devices[i]->driver == drv) {
            spin_unlock_irqrestore(&g_platform_lock, flags);
            return HPEC_PLATFORM_EBUSY;
        }
    }
    for (i = 0u; i < HPEC_PLATFORM_MAX_DRIVERS; i++) {
        if (g_drivers[i] == drv) {
            g_drivers[i] = NULL;
            drv->registered = false;
            spin_unlock_irqrestore(&g_platform_lock, flags);
            return HPEC_PLATFORM_OK;
        }
    }
    spin_unlock_irqrestore(&g_platform_lock, flags);
    return HPEC_PLATFORM_ENOENT;
}

int devm_get_irq(void *dev, uint32_t index, uint32_t *irq)
{
    platform_device_t *pdev = (platform_device_t *)dev;
    uint32_t seen = 0u;
    size_t i;

    if (pdev == NULL || irq == NULL || !pdev->registered) {
        return HPEC_PLATFORM_EINVAL;
    }
    for (i = 0u; i < pdev->resource_count; i++) {
        if (pdev->resources[i].type != RES_IRQ) {
            continue;
        }
        if (seen == index) {
            *irq = pdev->resources[i].irq;
            return HPEC_PLATFORM_OK;
        }
        seen++;
    }
    return HPEC_PLATFORM_ENOENT;
}

uintptr_t devm_get_mmio(void *dev, uint32_t index, size_t *size)
{
    platform_device_t *pdev = (platform_device_t *)dev;
    uint32_t seen = 0u;
    size_t i;

    if (pdev == NULL || size == NULL || !pdev->registered) {
        return 0u;
    }
    for (i = 0u; i < pdev->resource_count; i++) {
        if (pdev->resources[i].type != RES_MEM) {
            continue;
        }
        if (seen == index) {
            *size = pdev->resources[i].size;
            return pdev->resources[i].base;
        }
        seen++;
    }
    return 0u;
}

void *devm_get_clock(void *dev, uint32_t index)
{
    platform_device_t *pdev = (platform_device_t *)dev;
    uint32_t seen = 0u;
    size_t i;

    if (pdev == NULL || !pdev->registered) {
        return NULL;
    }
    for (i = 0u; i < pdev->resource_count; i++) {
        if (pdev->resources[i].type != RES_CLOCK) {
            continue;
        }
        if (seen == index) {
            return pdev->resources[i].ptr;
        }
        seen++;
    }
    return NULL;
}

void *devm_get_pinctrl(void *dev, const char *state)
{
    platform_device_t *pdev = (platform_device_t *)dev;
    size_t i;

    if (pdev == NULL || state == NULL || !pdev->registered) {
        return NULL;
    }
    for (i = 0u; i < pdev->resource_count; i++) {
        if (pdev->resources[i].type == RES_PINCTRL &&
            str_equal(pdev->resources[i].state, state)) {
            return pdev->resources[i].ptr;
        }
    }
    return NULL;
}

int of_device_is_available(void *node)
{
    return hpec_of_device_is_available(node) ? 1 : 0;
}

const void *of_get_property(void *node, const char *name, int *len)
{
    if (node == NULL || name == NULL) {
        return NULL;
    }
    return hpec_of_get_property(node, name, len);
}

uint32_t of_get_interrupt(void *node, uint32_t index)
{
    if (node == NULL) {
        return 0u;
    }
    return hpec_of_get_interrupt(node, index);
}
