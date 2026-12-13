/*
 * device-model —— 设备模型与 sysfs 接口
 * 对应文档: ../设备模型与sysfs.md
 * 职责: bus/device/driver 注册、compatible 匹配、probe/remove 生命周期、sysfs 属性。
 *
 * 设计约束：
 * 1. 注册/注销成对，probe/remove 生命周期对称。
 * 2. 匹配只依据 bus + compatible，禁止隐式 name 匹配。
 * 3. probe/remove 在锁外执行，锁只保护注册表状态。
 * 4. 静态注册表，无动态分配。
 */
#ifndef KERNEL_DEVICE_MODEL_H
#define KERNEL_DEVICE_MODEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_dev_status_t;
#define HPEC_DEV_OK HPEC_OK
#define HPEC_DEV_EINVAL HPEC_EINVAL
#define HPEC_DEV_EBUSY HPEC_EBUSY
#define HPEC_DEV_ENOENT HPEC_ENOENT
#define HPEC_DEV_ENOMEM HPEC_ENOMEM
#define HPEC_DEV_ESTATE HPEC_ESTATE
#define HPEC_DEV_ENOSYS HPEC_ENOSYS

#define HPEC_DEVICE_MAX 32u
#define HPEC_DRIVER_MAX 16u
#define HPEC_BUS_MAX 8u
#define HPEC_DEVICE_NAME_MAX 32u

typedef struct device device_t;
typedef struct device_driver device_driver_t;

typedef struct device_attribute {
    const char *name;
    /* buf 容量为 len 字节；show 必须遵守该上限，返回实际写入字节数 */
    ssize_t (*show)(device_t *dev, char *buf, size_t len);
    ssize_t (*store)(device_t *dev, const char *buf, size_t len);
} device_attribute_t;

struct device {
    const char *name;
    const char *bus_name;
    const char *compatible;
    void *of_node;
    void *driver_data;
    device_driver_t *driver;
    const device_attribute_t *attrs;
    size_t attr_count;
    bool registered;
    bool bound;
};

struct device_driver {
    const char *name;
    const char *bus_name;
    const char **compatible;
    int (*probe)(device_t *dev);
    void (*remove)(device_t *dev);
    bool registered;
};

/* ---- 生命周期 ---- */
void device_model_init(void);

/* ---- 总线 ---- */
int bus_register(const char *bus_name);
int bus_unregister(const char *bus_name);

/* ---- 设备/驱动注册 ---- */
int device_register(device_t *dev);
int device_unregister(device_t *dev);
int driver_register(device_driver_t *drv);
int driver_unregister(device_driver_t *drv);

/* 状态经返回值；是否匹配经 *matched 输出。 */
hpec_dev_status_t bus_match_driver(device_t *dev, device_driver_t *drv,
                                   bool *matched);

/* ---- sysfs ---- */
int sysfs_create_group(device_t *dev, const device_attribute_t *attrs,
                       size_t count);
void sysfs_remove_group(device_t *dev);
ssize_t sysfs_show(device_t *dev, const char *name, char *buf, size_t len);
ssize_t sysfs_store(device_t *dev, const char *name, const char *buf,
                    size_t len);

/* ---- uevent ---- */
int uevent_send(device_t *dev, const char *action);

/* ---- 平台钩子 ---- */
int hpec_uevent_send(device_t *dev, const char *action);
void hpec_device_fatal(const char *reason);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_DEVICE_MODEL_H */
