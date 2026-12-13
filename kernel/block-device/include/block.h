/*
 * block-device —— 块设备驱动接口
 * 对应文档: ../块设备驱动.md
 * 职责: blk-mq 请求队列、gendisk 注册、IO 提交/完成、超时回收。
 *
 * 设计约束：
 * 1. 队列与设备均为静态池，无隐藏动态分配；容量上限显式可查。
 * 2. 提交前校验操作码、扇区范围、缓冲区长度，越界一律拒绝。
 * 3. 请求完成采用单次语义，重复完成返回 EINVAL，不允许静默双完成。
 * 4. 驱动回调在队列锁外执行，允许阻塞；平台钩子不得在锁内调用睡眠接口。
 */
#ifndef KERNEL_BLOCK_H
#define KERNEL_BLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_blk_status_t;
#define HPEC_BLK_OK HPEC_OK
#define HPEC_BLK_EINVAL HPEC_EINVAL
#define HPEC_BLK_ENOMEM HPEC_ENOMEM
#define HPEC_BLK_ENOENT HPEC_ENOENT
#define HPEC_BLK_EBUSY HPEC_EBUSY
#define HPEC_BLK_EIO HPEC_EIO
#define HPEC_BLK_ENOSPC HPEC_ENOSPC
#define HPEC_BLK_ENOSYS HPEC_ENOSYS
#define HPEC_BLK_EOVERFLOW HPEC_EOVERFLOW
#define HPEC_BLK_ESTATE HPEC_ESTATE

/* ---- 规模上限（静态池，无动态分配） ---- */
#define HPEC_BLK_MAX_QUEUES 8u
#define HPEC_BLK_MAX_DISKS 16u
#define HPEC_BLK_MAX_DEPTH 1024u
#define HPEC_BLK_MIN_SECTOR_SIZE 512u
#define HPEC_BLK_MAX_SECTOR_SIZE 4096u
#define HPEC_BLK_MAJOR_BASE 200u
#define HPEC_BLK_DEFAULT_TIMEOUT_MS 30000u

/* ---- IO 请求：HPEC_ 规范名；旧名保留为兼容别名 ---- */
typedef enum {
    HPEC_BIO_READ = 0,
    HPEC_BIO_WRITE,
    HPEC_BIO_FLUSH,
    HPEC_BIO_DISCARD
} bio_op_t;

#define BIO_READ    HPEC_BIO_READ
#define BIO_WRITE   HPEC_BIO_WRITE
#define BIO_FLUSH   HPEC_BIO_FLUSH
#define BIO_DISCARD HPEC_BIO_DISCARD

typedef struct request_queue request_queue_t;
typedef struct gendisk gendisk_t;

typedef struct bio_request {
    /* 调用方填写 */
    bio_op_t op;
    uint64_t sector;
    uint32_t sector_count;
    void *buffer;
    size_t buffer_len;      /* 缓冲区可用字节数，读/写必须 >= 扇区数 * 扇区大小 */
    void *private_data;     /* 驱动私有，核心层不解释 */

    /* 核心层维护，调用方不得修改 */
    request_queue_t *queue;
    gendisk_t *disk;
    struct bio_request *next_inflight;
    uint32_t seq;
    uint64_t deadline_ms;
    int32_t result;
    bool in_flight;
} bio_request_t;

struct gendisk {
    /* 驱动填写 */
    const char *name;       /* 生命周期必须覆盖注册期 */
    uint32_t major;         /* 0 表示由核心层动态分配 */
    uint32_t first_minor;
    uint64_t capacity_sectors;
    uint32_t sector_size;   /* 512 / 1024 / 2048 / 4096 */
    request_queue_t *queue;
    void *private_data;

    /* 核心层维护 */
    bool registered;
    uint64_t read_sectors;
    uint64_t write_sectors;
    uint32_t io_errors;
};

typedef void (*bio_handler_t)(bio_request_t *req, void *arg);

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
uint64_t hpec_block_now_ms(void);
void hpec_block_fatal(const char *reason);

/* ---- 生命周期 ---- */
void block_init(void);

/* ---- 请求队列 ---- */
request_queue_t *blk_mq_init_queue(uint32_t max_depth);
int blk_mq_destroy_queue(request_queue_t *q);
int blk_mq_set_timeout(request_queue_t *q, uint32_t timeout_ms);
int blk_mq_depth(const request_queue_t *q);
uint32_t blk_mq_in_flight(const request_queue_t *q);
uint64_t blk_mq_completed(const request_queue_t *q);
uint32_t blk_mq_errors(const request_queue_t *q);
uint32_t blk_mq_timeouts(const request_queue_t *q);

/* ---- 块设备注册 ---- */
int block_device_register(gendisk_t *disk);
int block_device_unregister(gendisk_t *disk);

/* ---- 请求处理 ---- */
int block_queue_request_handler(request_queue_t *q, bio_handler_t handler,
                                void *arg);
int block_submit_bio(gendisk_t *disk, bio_request_t *req);
int block_complete_request(bio_request_t *req, int error);
uint32_t block_abort_stale(uint64_t now_ms);

/* ---- 统计（无锁快照） ---- */
uint64_t block_read_sectors(const gendisk_t *disk);
uint64_t block_write_sectors(const gendisk_t *disk);
uint32_t block_io_errors(const gendisk_t *disk);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_BLOCK_H */
