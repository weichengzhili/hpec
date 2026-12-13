/*
 * device_model.c —— 设备模型实现
 * 职责: 静态 bus/device/driver 注册表、compatible 匹配、probe/remove、sysfs。
 */

#include "device_model.h"

#include <stdint.h>

#include "lock.h"

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_DEV_WEAK __attribute__((weak))
#else
#define HPEC_DEV_WEAK
#endif

static const char *g_buses[HPEC_BUS_MAX];
static device_t *g_devices[HPEC_DEVICE_MAX];
static device_driver_t *g_drivers[HPEC_DRIVER_MAX];
static spinlock_t g_dev_lock;
static bool g_dev_inited;

static bool bus_name_equal(const char *a, const char *b);

static bool bus_exists_locked(const char *name)
{
    uint32_t i;

    if (name == NULL) {
        return false;
    }
    for (i = 0u; i < HPEC_BUS_MAX; i++) {
        if (g_buses[i] != NULL && bus_name_equal(g_buses[i], name)) {
            return true;
        }
    }
    return false;
}

static bool bus_name_equal(const char *a, const char *b)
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

static bool compatible_match(device_t *dev, device_driver_t *drv)
{
    uint32_t i;

    if (dev->compatible == NULL || drv->compatible == NULL) {
        return false;
    }
    for (i = 0u; drv->compatible[i] != NULL; i++) {
        if (bus_name_equal(dev->compatible, drv->compatible[i])) {
            return true;
        }
    }
    return false;
}

HPEC_DEV_WEAK int hpec_uevent_send(device_t *dev, const char *action)
{
    (void)dev;
    (void)action;
    return HPEC_DEV_ENOSYS;
}

HPEC_DEV_WEAK void hpec_device_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void device_model_init(void)
{
    uint32_t i;

    if (g_dev_inited) {
        return;
    }
    spin_lock_init(&g_dev_lock);
    for (i = 0u; i < HPEC_BUS_MAX; i++) {
        g_buses[i] = NULL;
    }
    for (i = 0u; i < HPEC_DEVICE_MAX; i++) {
        g_devices[i] = NULL;
    }
    for (i = 0u; i < HPEC_DRIVER_MAX; i++) {
        g_drivers[i] = NULL;
    }
    g_dev_inited = true;
    (void)bus_register("platform");
}

int bus_register(const char *bus_name)
{
    uint64_t flags;
    uint32_t i;

    if (bus_name == NULL) {
        return HPEC_DEV_EINVAL;
    }
    spin_lock_irqsave(&g_dev_lock, &flags);
    for (i = 0u; i < HPEC_BUS_MAX; i++) {
        if (g_buses[i] != NULL && bus_name_equal(g_buses[i], bus_name)) {
            spin_unlock_irqrestore(&g_dev_lock, flags);
            return HPEC_DEV_EBUSY;
        }
    }
    for (i = 0u; i < HPEC_BUS_MAX; i++) {
        if (g_buses[i] == NULL) {
            g_buses[i] = bus_name;
            spin_unlock_irqrestore(&g_dev_lock, flags);
            return HPEC_DEV_OK;
        }
    }
    spin_unlock_irqrestore(&g_dev_lock, flags);
    return HPEC_DEV_ENOMEM;
}

int bus_unregister(const char *bus_name)
{
    uint64_t flags;
    uint32_t i;

    if (bus_name == NULL) {
        return HPEC_DEV_EINVAL;
    }
    spin_lock_irqsave(&g_dev_lock, &flags);
    for (i = 0u; i < HPEC_DEVICE_MAX; i++) {
        if (g_devices[i] != NULL &&
            bus_name_equal(g_devices[i]->bus_name, bus_name)) {
            spin_unlock_irqrestore(&g_dev_lock, flags);
            return HPEC_DEV_EBUSY;
        }
    }
    for (i = 0u; i < HPEC_DRIVER_MAX; i++) {
        if (g_drivers[i] != NULL &&
            bus_name_equal(g_drivers[i]->bus_name, bus_name)) {
            spin_unlock_irqrestore(&g_dev_lock, flags);
            return HPEC_DEV_EBUSY;
        }
    }
    for (i = 0u; i < HPEC_BUS_MAX; i++) {
        if (g_buses[i] != NULL && bus_name_equal(g_buses[i], bus_name)) {
            g_buses[i] = NULL;
            spin_unlock_irqrestore(&g_dev_lock, flags);
            return HPEC_DEV_OK;
        }
    }
    spin_unlock_irqrestore(&g_dev_lock, flags);
    return HPEC_DEV_ENOENT;
}

hpec_dev_status_t bus_match_driver(device_t *dev, device_driver_t *drv,
                                   bool *matched)
{
    uint64_t flags;

    if (matched == NULL) {
        return HPEC_DEV_EINVAL;
    }
    *matched = false;
    if (dev == NULL || drv == NULL) {
        return HPEC_DEV_EINVAL;
    }
    spin_lock_irqsave(&g_dev_lock, &flags);
    *matched = (bus_name_equal(dev->bus_name, drv->bus_name) &&
                compatible_match(dev, drv));
    spin_unlock_irqrestore(&g_dev_lock, flags);
    return HPEC_DEV_OK;
}

static int probe_device(device_t *dev, device_driver_t *drv)
{
    int status;

    dev->driver = drv;
    dev->bound = false;
    status = drv->probe != NULL ? drv->probe(dev) : HPEC_DEV_OK;
    if (status == HPEC_DEV_OK) {
        dev->bound = true;
    } else {
        dev->driver = NULL;
    }
    return status;
}

int device_register(device_t *dev)
{
    uint64_t flags;
    uint32_t i;
    device_driver_t *matched = NULL;
    int status = HPEC_DEV_OK;

    if (dev == NULL || dev->name == NULL || dev->bus_name == NULL ||
        dev->compatible == NULL) {
        return HPEC_DEV_EINVAL;
    }
    spin_lock_irqsave(&g_dev_lock, &flags);
    if (dev->registered) {
        spin_unlock_irqrestore(&g_dev_lock, flags);
        return HPEC_DEV_EBUSY;
    }
    if (!bus_exists_locked(dev->bus_name)) {
        spin_unlock_irqrestore(&g_dev_lock, flags);
        return HPEC_DEV_ENOENT;
    }
    for (i = 0u; i < HPEC_DEVICE_MAX; i++) {
        if (g_devices[i] == NULL) {
            g_devices[i] = dev;
            dev->registered = true;
            dev->bound = false;
            dev->driver = NULL;
            break;
        }
    }
    if (i == HPEC_DEVICE_MAX) {
        spin_unlock_irqrestore(&g_dev_lock, flags);
        return HPEC_DEV_ENOMEM;
    }
    for (i = 0u; i < HPEC_DRIVER_MAX; i++) {
        if (g_drivers[i] != NULL &&
            bus_name_equal(dev->bus_name, g_drivers[i]->bus_name) &&
            compatible_match(dev, g_drivers[i])) {
            matched = g_drivers[i];
            break;
        }
    }
    spin_unlock_irqrestore(&g_dev_lock, flags);

    if (matched != NULL) {
        status = probe_device(dev, matched);
    }
    return status;
}

int device_unregister(device_t *dev)
{
    uint64_t flags;
    device_driver_t *drv;
    uint32_t i;

    if (dev == NULL || !dev->registered) {
        return HPEC_DEV_EINVAL;
    }
    spin_lock_irqsave(&g_dev_lock, &flags);
    drv = dev->bound ? dev->driver : NULL;
    dev->bound = false;
    dev->driver = NULL;
    for (i = 0u; i < HPEC_DEVICE_MAX; i++) {
        if (g_devices[i] == dev) {
            g_devices[i] = NULL;
            break;
        }
    }
    dev->registered = false;
    spin_unlock_irqrestore(&g_dev_lock, flags);

    if (drv != NULL && drv->remove != NULL) {
        drv->remove(dev);
    }
    return HPEC_DEV_OK;
}

int driver_register(device_driver_t *drv)
{
    uint64_t flags;
    uint32_t i;
    int status = HPEC_DEV_OK;

    if (drv == NULL || drv->name == NULL || drv->bus_name == NULL ||
        drv->compatible == NULL) {
        return HPEC_DEV_EINVAL;
    }
    spin_lock_irqsave(&g_dev_lock, &flags);
    if (drv->registered) {
        spin_unlock_irqrestore(&g_dev_lock, flags);
        return HPEC_DEV_EBUSY;
    }
    if (!bus_exists_locked(drv->bus_name)) {
        spin_unlock_irqrestore(&g_dev_lock, flags);
        return HPEC_DEV_ENOENT;
    }
    for (i = 0u; i < HPEC_DRIVER_MAX; i++) {
        if (g_drivers[i] == NULL) {
            g_drivers[i] = drv;
            drv->registered = true;
            break;
        }
    }
    if (i == HPEC_DRIVER_MAX) {
        spin_unlock_irqrestore(&g_dev_lock, flags);
        return HPEC_DEV_ENOMEM;
    }
    spin_unlock_irqrestore(&g_dev_lock, flags);

    for (i = 0u; i < HPEC_DEVICE_MAX; i++) {
        device_t *dev;
        spin_lock_irqsave(&g_dev_lock, &flags);
        dev = g_devices[i];
        if (dev != NULL && !dev->bound && dev->driver == NULL &&
            bus_name_equal(dev->bus_name, drv->bus_name) &&
            compatible_match(dev, drv)) {
            dev->driver = drv;
            spin_unlock_irqrestore(&g_dev_lock, flags);
            status = probe_device(dev, drv);
            if (status != HPEC_DEV_OK) {
                break;
            }
        } else {
            spin_unlock_irqrestore(&g_dev_lock, flags);
        }
    }
    return status;
}

int driver_unregister(device_driver_t *drv)
{
    uint64_t flags;
    uint32_t i;

    if (drv == NULL || !drv->registered) {
        return HPEC_DEV_EINVAL;
    }
    spin_lock_irqsave(&g_dev_lock, &flags);
    for (i = 0u; i < HPEC_DEVICE_MAX; i++) {
        if (g_devices[i] != NULL && g_devices[i]->driver == drv) {
            spin_unlock_irqrestore(&g_dev_lock, flags);
            return HPEC_DEV_EBUSY;
        }
    }
    for (i = 0u; i < HPEC_DRIVER_MAX; i++) {
        if (g_drivers[i] == drv) {
            g_drivers[i] = NULL;
            drv->registered = false;
            spin_unlock_irqrestore(&g_dev_lock, flags);
            return HPEC_DEV_OK;
        }
    }
    spin_unlock_irqrestore(&g_dev_lock, flags);
    return HPEC_DEV_ENOENT;
}

int sysfs_create_group(device_t *dev, const device_attribute_t *attrs,
                       size_t count)
{
    uint64_t flags;
    size_t i;

    if (dev == NULL || !dev->registered || (attrs == NULL && count != 0u)) {
        return HPEC_DEV_EINVAL;
    }
    for (i = 0u; i < count; i++) {
        if (attrs[i].name == NULL) {
            return HPEC_DEV_EINVAL;
        }
    }
    spin_lock_irqsave(&g_dev_lock, &flags);
    dev->attrs = attrs;
    dev->attr_count = count;
    spin_unlock_irqrestore(&g_dev_lock, flags);
    return HPEC_DEV_OK;
}

void sysfs_remove_group(device_t *dev)
{
    uint64_t flags;

    if (dev == NULL) {
        return;
    }
    spin_lock_irqsave(&g_dev_lock, &flags);
    dev->attrs = NULL;
    dev->attr_count = 0u;
    spin_unlock_irqrestore(&g_dev_lock, flags);
}

static const device_attribute_t *sysfs_lookup_attribute(device_t *dev, const char *name)
{
    size_t i;

    if (dev == NULL || name == NULL) {
        return NULL;
    }
    for (i = 0u; i < dev->attr_count; i++) {
        if (dev->attrs[i].name != NULL &&
            bus_name_equal(dev->attrs[i].name, name)) {
            return &dev->attrs[i];
        }
    }
    return NULL;
}

ssize_t sysfs_show(device_t *dev, const char *name, char *buf, size_t len)
{
    const device_attribute_t *attr = sysfs_lookup_attribute(dev, name);

    if (attr == NULL || attr->show == NULL || buf == NULL || len == 0u) {
        return HPEC_EINVAL;
    }
    return attr->show(dev, buf, len);
}

ssize_t sysfs_store(device_t *dev, const char *name, const char *buf,
                    size_t len)
{
    const device_attribute_t *attr = sysfs_lookup_attribute(dev, name);

    if (attr == NULL || attr->store == NULL || buf == NULL) {
        return HPEC_EINVAL;
    }
    return attr->store(dev, buf, len);
}

int uevent_send(device_t *dev, const char *action)
{
    if (dev == NULL || action == NULL) {
        return HPEC_DEV_EINVAL;
    }
    return hpec_uevent_send(dev, action);
}
