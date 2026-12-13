/*
 * platform-driver —— 平台驱动与设备树接口
 * 对应文档: ../平台驱动与设备树.md
 * 职责: platform 设备/驱动注册、compatible 匹配、资源获取、DT 解析钩子。
 *
 * 设计约束：
 * 1. 设备与驱动必须同 bus、compatible 匹配后才 probe。
 * 2. probe/remove 在锁外执行；资源表由调用方静态提供。
 * 3. 资源按类型和 index 获取，越界显式失败。
 * 4. DT 解析由平台钩子提供，通用层不解析 DTB。
 */
#ifndef KERNEL_PLATFORM_H
#define KERNEL_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_platform_status_t;
#define HPEC_PLATFORM_OK HPEC_OK
#define HPEC_PLATFORM_EINVAL HPEC_EINVAL
#define HPEC_PLATFORM_EBUSY HPEC_EBUSY
#define HPEC_PLATFORM_ENOENT HPEC_ENOENT
#define HPEC_PLATFORM_ENOMEM HPEC_ENOMEM
#define HPEC_PLATFORM_ESTATE HPEC_ESTATE
#define HPEC_PLATFORM_ENOSYS HPEC_ENOSYS

#define HPEC_PLATFORM_MAX_DEVICES 32u
#define HPEC_PLATFORM_MAX_DRIVERS 16u

/* ---- 资源类型：HPEC_ 规范名；旧名保留为兼容别名 ---- */
typedef enum {
    HPEC_RES_IRQ = 0,
    HPEC_RES_MEM,
    HPEC_RES_CLOCK,
    HPEC_RES_PINCTRL
} resource_type_t;

#define RES_IRQ      HPEC_RES_IRQ
#define RES_MEM      HPEC_RES_MEM
#define RES_CLOCK    HPEC_RES_CLOCK
#define RES_PINCTRL  HPEC_RES_PINCTRL

typedef struct {
    resource_type_t type;
    uintptr_t base;
    size_t size;
    uint32_t irq;
    const char *state;
    void *ptr;
} platform_resource_t;

typedef struct platform_driver platform_driver_t;
typedef struct platform_device platform_device_t;

struct platform_device {
    const char *name;
    const char *compatible;
    void *of_node;
    platform_resource_t *resources;
    size_t resource_count;
    void *driver_data;
    platform_driver_t *driver;
    bool registered;
    bool bound;
};

struct platform_driver {
    const char *name;
    const char *bus_name;
    const char **of_match_table;
    int (*probe)(platform_device_t *dev);
    void (*remove)(platform_device_t *dev);
    bool registered;
};

/* ---- 生命周期 ---- */
void platform_driver_init(void);

/* ---- 注册/注销 ---- */
int platform_device_register(platform_device_t *dev);
int platform_device_unregister(platform_device_t *dev);
int platform_driver_register(platform_driver_t *drv);
int platform_driver_unregister(platform_driver_t *drv);

/* ---- 资源获取（devm 语义，由平台资源表提供） ---- */
int devm_get_irq(void *dev, uint32_t index, uint32_t *irq);
uintptr_t devm_get_mmio(void *dev, uint32_t index, size_t *size);
void *devm_get_clock(void *dev, uint32_t index);
void *devm_get_pinctrl(void *dev, const char *state);

/* ---- 设备树解析（平台钩子） ---- */
int of_device_is_available(void *node);
const void *of_get_property(void *node, const char *name, int *len);
uint32_t of_get_interrupt(void *node, uint32_t index);

/* ---- 平台钩子 ---- */
bool hpec_of_device_is_available(void *node);
const void *hpec_of_get_property(void *node, const char *name, int *len);
uint32_t hpec_of_get_interrupt(void *node, uint32_t index);
void hpec_platform_fatal(const char *reason);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_PLATFORM_H */
