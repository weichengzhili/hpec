/*
 * char-device —— 字符设备驱动接口
 * 对应文档: ../字符设备驱动.md
 * 职责: 静态字符设备注册表、file_operations 分派、用户态拷贝、等待队列钩子。
 *
 * 设计约束：
 * 1. 设备号唯一，注册/注销对称。
 * 2. open 计数阻止在用时注销。
 * 3. 用户态拷贝与等待队列由平台钩子实现，通用层不直接访问用户地址。
 */
#ifndef KERNEL_CDEV_H
#define KERNEL_CDEV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_cdev_status_t;
#define HPEC_CDEV_OK HPEC_OK
#define HPEC_CDEV_EINVAL HPEC_EINVAL
#define HPEC_CDEV_EBUSY HPEC_EBUSY
#define HPEC_CDEV_ENOENT HPEC_ENOENT
#define HPEC_CDEV_ENOMEM HPEC_ENOMEM
#define HPEC_CDEV_ENOSYS HPEC_ENOSYS

#define HPEC_CDEV_MAX 16u
#define HPEC_CDEV_MAJOR_BASE 240u

/* ---- 字符设备操作 ---- */
typedef struct {
    int (*open)(void *inode, void *file);
    int (*release)(void *inode, void *file);
    ssize_t (*read)(void *file, char *buf, size_t len, uint64_t off);
    ssize_t (*write)(void *file, const char *buf, size_t len, uint64_t off);
    int (*ioctl)(void *file, uint32_t cmd, uintptr_t arg);
    int (*mmap)(void *file, void *vma);
    unsigned int (*poll)(void *file, void *wait);
} cdev_ops_t;

typedef struct cdev {
    const char *name;
    const cdev_ops_t *ops;
    uint32_t major;
    uint32_t minor;
    uint32_t open_count;
    bool registered;
} cdev_t;

/* ---- 生命周期 ---- */
void cdev_init(void);

/* ---- 注册/注销 ---- */
int cdev_register(const char *name, const cdev_ops_t *ops, uint32_t *major,
                  uint32_t *minor);
int cdev_unregister(const char *name, uint32_t major, uint32_t minor);

/* ---- VFS 分派入口 ---- */
int cdev_open(const char *name, void *inode, void *file);
int cdev_release(const char *name, void *inode, void *file);
ssize_t cdev_read(const char *name, void *file, char *buf, size_t len,
                  uint64_t off);
ssize_t cdev_write(const char *name, void *file, const char *buf, size_t len,
                   uint64_t off);
int cdev_ioctl(const char *name, void *file, uint32_t cmd, uintptr_t arg);
int cdev_mmap(const char *name, void *file, void *vma);
unsigned int cdev_poll(const char *name, void *file, void *wait);

/* ---- 用户态数据拷贝 ---- */
int copy_to_user(void *to, const void *from, size_t len);
int copy_from_user(void *to, const void *from, size_t len);

/* ---- 等待队列 ---- */
void wait_queue_sleep(void *wait);
void wait_queue_wake(void *wait);

/* ---- 平台钩子 ---- */
int hpec_cdev_copy_to_user(void *to, const void *from, size_t len);
int hpec_cdev_copy_from_user(void *to, const void *from, size_t len);
void hpec_cdev_wait_sleep(void *wait);
void hpec_cdev_wait_wake(void *wait);
void hpec_cdev_fatal(const char *reason);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_CDEV_H */
