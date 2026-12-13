/*
 * block.c —— 块层实现
 * 职责: 静态请求队列池、gendisk 注册表、IO 校验/下发/完成、超时回收。
 */

#include "block.h"
#include "lock.h"

#include <stdatomic.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_BLK_WEAK __attribute__((weak))
#else
#define HPEC_BLK_WEAK
#endif

/* 请求队列：对调用方不透明，生命周期由静态池管理。 */
struct request_queue {
    uint32_t max_depth;
    uint32_t in_flight;
    uint32_t timeout_ms;
    uint64_t completed;
    uint32_t errors;
    uint32_t timeouts;
    bio_handler_t handler;
    void *handler_arg;
    bio_request_t *inflight_head;
    spinlock_t lock;
    bool in_use;
};

static request_queue_t g_queues[HPEC_BLK_MAX_QUEUES];
static gendisk_t *g_disks[HPEC_BLK_MAX_DISKS];
static spinlock_t g_registry_lock;
static _Atomic uint32_t g_seq;
static bool g_blk_inited;

static bool strings_equal(const char *lhs, const char *rhs)
{
    size_t i = 0u;

    if (lhs == NULL || rhs == NULL) {
        return false;
    }
    while (lhs[i] != '\0' && rhs[i] != '\0') {
        if (lhs[i] != rhs[i]) {
            return false;
        }
        i++;
    }
    return lhs[i] == rhs[i];
}

HPEC_BLK_WEAK uint64_t hpec_block_now_ms(void)
{
    return 0u;
}

HPEC_BLK_WEAK void hpec_block_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void block_init(void)
{
    uint32_t i;

    if (g_blk_inited) {
        return;
    }
    spin_lock_init(&g_registry_lock);
    for (i = 0u; i < HPEC_BLK_MAX_QUEUES; i++) {
        request_queue_t *req_queue = &g_queues[i];
        spin_lock_init(&req_queue->lock);
        req_queue->max_depth = 0u;
        req_queue->in_flight = 0u;
        req_queue->timeout_ms = 0u;
        req_queue->completed = 0u;
        req_queue->errors = 0u;
        req_queue->timeouts = 0u;
        req_queue->handler = NULL;
        req_queue->handler_arg = NULL;
        req_queue->inflight_head = NULL;
        req_queue->in_use = false;
    }
    for (i = 0u; i < HPEC_BLK_MAX_DISKS; i++) {
        g_disks[i] = NULL;
    }
    atomic_init(&g_seq, 0u);
    g_blk_inited = true;
}

request_queue_t *blk_mq_init_queue(uint32_t max_depth)
{
    uint64_t irq_flags;
    uint32_t i;
    request_queue_t *req_queue = NULL;

    if (!g_blk_inited || max_depth == 0u || max_depth > HPEC_BLK_MAX_DEPTH) {
        return NULL;
    }
    spin_lock_irqsave(&g_registry_lock, &irq_flags);
    for (i = 0u; i < HPEC_BLK_MAX_QUEUES; i++) {
        if (!g_queues[i].in_use) {
            req_queue = &g_queues[i];
            break;
        }
    }
    if (req_queue != NULL) {
        spin_lock(&req_queue->lock);
        req_queue->max_depth = max_depth;
        req_queue->in_flight = 0u;
        req_queue->timeout_ms = 0u;
        req_queue->completed = 0u;
        req_queue->errors = 0u;
        req_queue->timeouts = 0u;
        req_queue->handler = NULL;
        req_queue->handler_arg = NULL;
        req_queue->inflight_head = NULL;
        req_queue->in_use = true;
        spin_unlock(&req_queue->lock);
    }
    spin_unlock_irqrestore(&g_registry_lock, irq_flags);
    return req_queue;
}

int blk_mq_destroy_queue(request_queue_t *req_queue)
{
    uint64_t irq_flags;
    uint32_t i;

    if (req_queue == NULL) {
        return HPEC_BLK_EINVAL;
    }
    spin_lock_irqsave(&g_registry_lock, &irq_flags);
    spin_lock(&req_queue->lock);
    if (!req_queue->in_use) {
        spin_unlock(&req_queue->lock);
        spin_unlock_irqrestore(&g_registry_lock, irq_flags);
        return HPEC_BLK_ENOENT;
    }
    for (i = 0u; i < HPEC_BLK_MAX_DISKS; i++) {
        if (g_disks[i] != NULL && g_disks[i]->queue == req_queue) {
            spin_unlock(&req_queue->lock);
            spin_unlock_irqrestore(&g_registry_lock, irq_flags);
            return HPEC_BLK_EBUSY;
        }
    }
    if (req_queue->in_flight != 0u) {
        spin_unlock(&req_queue->lock);
        spin_unlock_irqrestore(&g_registry_lock, irq_flags);
        return HPEC_BLK_EBUSY;
    }
    req_queue->in_use = false;
    req_queue->max_depth = 0u;
    req_queue->timeout_ms = 0u;
    req_queue->handler = NULL;
    req_queue->handler_arg = NULL;
    req_queue->inflight_head = NULL;
    spin_unlock(&req_queue->lock);
    spin_unlock_irqrestore(&g_registry_lock, irq_flags);
    return HPEC_BLK_OK;
}

int blk_mq_set_timeout(request_queue_t *req_queue, uint32_t timeout_ms)
{
    uint64_t irq_flags;

    if (req_queue == NULL) {
        return HPEC_BLK_EINVAL;
    }
    spin_lock_irqsave(&req_queue->lock, &irq_flags);
    if (!req_queue->in_use) {
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
        return HPEC_BLK_ENOENT;
    }
    req_queue->timeout_ms = timeout_ms;
    spin_unlock_irqrestore(&req_queue->lock, irq_flags);
    return HPEC_BLK_OK;
}

int blk_mq_depth(const request_queue_t *req_queue)
{
    if (req_queue == NULL) {
        return 0;
    }
    return (int)req_queue->max_depth;
}

uint32_t blk_mq_in_flight(const request_queue_t *req_queue)
{
    return req_queue != NULL ? req_queue->in_flight : 0u;
}

uint64_t blk_mq_completed(const request_queue_t *req_queue)
{
    return req_queue != NULL ? req_queue->completed : 0u;
}

uint32_t blk_mq_errors(const request_queue_t *req_queue)
{
    return req_queue != NULL ? req_queue->errors : 0u;
}

uint32_t blk_mq_timeouts(const request_queue_t *req_queue)
{
    return req_queue != NULL ? req_queue->timeouts : 0u;
}

static bool range_valid(const gendisk_t *disk, uint64_t sector,
                        uint32_t sector_count)
{
    if (sector > disk->capacity_sectors) {
        return false;
    }
    return (uint64_t)sector_count <= disk->capacity_sectors - sector;
}

int block_device_register(gendisk_t *disk)
{
    uint64_t irq_flags;
    uint32_t i;
    uint32_t slot = HPEC_BLK_MAX_DISKS;
    uint32_t major;
    bool queue_ready;
    bool handler_ready;

    if (disk == NULL || disk->name == NULL || disk->name[0] == '\0') {
        return HPEC_BLK_EINVAL;
    }
    if (disk->sector_size < HPEC_BLK_MIN_SECTOR_SIZE ||
        disk->sector_size > HPEC_BLK_MAX_SECTOR_SIZE ||
        (disk->sector_size & (disk->sector_size - 1u)) != 0u) {
        return HPEC_BLK_EINVAL;
    }
    if (disk->capacity_sectors == 0u || disk->queue == NULL) {
        return HPEC_BLK_EINVAL;
    }
    if (disk->registered) {
        return HPEC_BLK_EBUSY;
    }

    spin_lock_irqsave(&disk->queue->lock, &irq_flags);
    queue_ready = disk->queue->in_use;
    handler_ready = disk->queue->handler != NULL;
    spin_unlock_irqrestore(&disk->queue->lock, irq_flags);
    if (!queue_ready) {
        return HPEC_BLK_EINVAL;
    }
    if (!handler_ready) {
        return HPEC_BLK_ENOSYS;
    }

    spin_lock_irqsave(&g_registry_lock, &irq_flags);
    for (i = 0u; i < HPEC_BLK_MAX_DISKS; i++) {
        if (g_disks[i] == NULL) {
            if (slot == HPEC_BLK_MAX_DISKS) {
                slot = i;
            }
            continue;
        }
        if (strings_equal(g_disks[i]->name, disk->name)) {
            spin_unlock_irqrestore(&g_registry_lock, irq_flags);
            return HPEC_BLK_EBUSY;
        }
        if (disk->major != 0u && g_disks[i]->major == disk->major) {
            spin_unlock_irqrestore(&g_registry_lock, irq_flags);
            return HPEC_BLK_EBUSY;
        }
    }
    if (slot == HPEC_BLK_MAX_DISKS) {
        spin_unlock_irqrestore(&g_registry_lock, irq_flags);
        return HPEC_BLK_ENOMEM;
    }

    major = disk->major;
    if (major == 0u) {
        major = HPEC_BLK_MAJOR_BASE + slot;
        for (i = 0u; i < HPEC_BLK_MAX_DISKS; i++) {
            if (g_disks[i] != NULL && g_disks[i]->major == major) {
                spin_unlock_irqrestore(&g_registry_lock, irq_flags);
                return HPEC_BLK_EBUSY;
            }
        }
    }

    disk->major = major;
    disk->first_minor = 0u;
    disk->registered = true;
    disk->read_sectors = 0u;
    disk->write_sectors = 0u;
    disk->io_errors = 0u;
    g_disks[slot] = disk;
    spin_unlock_irqrestore(&g_registry_lock, irq_flags);
    return HPEC_BLK_OK;
}

int block_device_unregister(gendisk_t *disk)
{
    uint64_t irq_flags;
    uint32_t i;

    if (disk == NULL) {
        return HPEC_BLK_EINVAL;
    }
    spin_lock_irqsave(&g_registry_lock, &irq_flags);
    for (i = 0u; i < HPEC_BLK_MAX_DISKS; i++) {
        if (g_disks[i] != disk) {
            continue;
        }
        if (disk->queue != NULL) {
            spin_lock(&disk->queue->lock);
            if (disk->queue->in_flight != 0u) {
                spin_unlock(&disk->queue->lock);
                spin_unlock_irqrestore(&g_registry_lock, irq_flags);
                return HPEC_BLK_EBUSY;
            }
            spin_unlock(&disk->queue->lock);
        }
        g_disks[i] = NULL;
        disk->registered = false;
        spin_unlock_irqrestore(&g_registry_lock, irq_flags);
        return HPEC_BLK_OK;
    }
    spin_unlock_irqrestore(&g_registry_lock, irq_flags);
    return HPEC_BLK_ENOENT;
}

int block_queue_request_handler(request_queue_t *req_queue, bio_handler_t handler,
                                void *arg)
{
    uint64_t irq_flags;

    if (req_queue == NULL || handler == NULL) {
        return HPEC_BLK_EINVAL;
    }
    spin_lock_irqsave(&req_queue->lock, &irq_flags);
    if (!req_queue->in_use) {
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
        return HPEC_BLK_ENOENT;
    }
    if (req_queue->handler != NULL && req_queue->handler != handler) {
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
        return HPEC_BLK_EBUSY;
    }
    req_queue->handler = handler;
    req_queue->handler_arg = arg;
    spin_unlock_irqrestore(&req_queue->lock, irq_flags);
    return HPEC_BLK_OK;
}

static int validate_bio(const gendisk_t *disk, const bio_request_t *req)
{
    uint64_t bytes;

    if (req->in_flight) {
        return HPEC_BLK_EBUSY;
    }
    if (req->buffer_len != 0u && req->buffer == NULL) {
        return HPEC_BLK_EINVAL;
    }
    switch (req->op) {
    case BIO_READ:
    case BIO_WRITE:
        if (req->sector_count == 0u || req->buffer == NULL) {
            return HPEC_BLK_EINVAL;
        }
        bytes = (uint64_t)req->sector_count * (uint64_t)disk->sector_size;
        if (bytes > (uint64_t)SIZE_MAX) {
            return HPEC_BLK_EOVERFLOW;
        }
        if ((uint64_t)req->buffer_len < bytes) {
            return HPEC_BLK_EINVAL;
        }
        if (!range_valid(disk, req->sector, req->sector_count)) {
            return HPEC_BLK_EINVAL;
        }
        break;
    case BIO_DISCARD:
        if (req->sector_count == 0u) {
            return HPEC_BLK_EINVAL;
        }
        if (!range_valid(disk, req->sector, req->sector_count)) {
            return HPEC_BLK_EINVAL;
        }
        break;
    case BIO_FLUSH:
        if (req->sector_count != 0u) {
            return HPEC_BLK_EINVAL;
        }
        break;
    default:
        return HPEC_BLK_EINVAL;
    }
    return HPEC_BLK_OK;
}

int block_submit_bio(gendisk_t *disk, bio_request_t *req)
{
    uint64_t irq_flags;
    request_queue_t *req_queue;
    bio_handler_t handler;
    void *handler_arg;
    uint64_t now_ms;
    int status;

    if (disk == NULL || req == NULL) {
        return HPEC_BLK_EINVAL;
    }
    if (!disk->registered || disk->queue == NULL) {
        return HPEC_BLK_ENOENT;
    }
    req_queue = disk->queue;
    status = validate_bio(disk, req);
    if (status != HPEC_BLK_OK) {
        return status;
    }
    now_ms = hpec_block_now_ms();

    spin_lock_irqsave(&req_queue->lock, &irq_flags);
    if (!req_queue->in_use) {
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
        return HPEC_BLK_ENOENT;
    }
    handler = req_queue->handler;
    handler_arg = req_queue->handler_arg;
    if (handler == NULL) {
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
        return HPEC_BLK_ENOSYS;
    }
    if (req_queue->in_flight >= req_queue->max_depth) {
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
        return HPEC_BLK_EBUSY;
    }
    /* 锁内复核，防止两个提交者并发使用同一 bio_request_t。 */
    if (req->in_flight) {
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
        return HPEC_BLK_EBUSY;
    }

    req->queue = req_queue;
    req->disk = disk;
    req->seq = atomic_fetch_add_explicit(&g_seq, 1u, memory_order_relaxed);
    req->result = 0;
    req->in_flight = true;
    req->next_inflight = req_queue->inflight_head;
    req_queue->inflight_head = req;
    req_queue->in_flight++;
    if (req_queue->timeout_ms != 0u) {
        req->deadline_ms = now_ms + (uint64_t)req_queue->timeout_ms;
        if (req->deadline_ms < now_ms) {
            req->deadline_ms = UINT64_MAX;
        }
    } else {
        req->deadline_ms = 0u;
    }
    spin_unlock_irqrestore(&req_queue->lock, irq_flags);

    handler(req, handler_arg);
    return HPEC_BLK_OK;
}

int block_complete_request(bio_request_t *req, int error)
{
    uint64_t irq_flags;
    request_queue_t *req_queue;
    bio_request_t **pp;
    bio_request_t *cur;
    bool found = false;

    if (req == NULL) {
        return HPEC_BLK_EINVAL;
    }
    req_queue = req->queue;
    if (req_queue == NULL) {
        return HPEC_BLK_EINVAL;
    }

    spin_lock_irqsave(&req_queue->lock, &irq_flags);
    if (!req->in_flight) {
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
        return HPEC_BLK_EINVAL;
    }
    pp = &req_queue->inflight_head;
    cur = req_queue->inflight_head;
    while (cur != NULL) {
        if (cur == req) {
            *pp = cur->next_inflight;
            found = true;
            break;
        }
        pp = &cur->next_inflight;
        cur = cur->next_inflight;
    }
    if (!found) {
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
        hpec_block_fatal("block_complete_request: request not tracked");
        return HPEC_BLK_ESTATE;
    }

    req->in_flight = false;
    req->next_inflight = NULL;
    req->result = error;
    if (req_queue->in_flight != 0u) {
        req_queue->in_flight--;
    }
    req_queue->completed++;
    if (error != 0) {
        req_queue->errors++;
    }
    if (req->disk != NULL) {
        if (error != 0) {
            req->disk->io_errors++;
        } else if (req->op == BIO_READ) {
            req->disk->read_sectors += req->sector_count;
        } else if (req->op == BIO_WRITE) {
            req->disk->write_sectors += req->sector_count;
        } else {
            /* FLUSH / DISCARD 不计入扇区吞吐 */
        }
    }
    spin_unlock_irqrestore(&req_queue->lock, irq_flags);
    return HPEC_BLK_OK;
}

uint32_t block_abort_stale(uint64_t now_ms)
{
    uint32_t aborted = 0u;
    uint32_t i;

    for (i = 0u; i < HPEC_BLK_MAX_QUEUES; i++) {
        request_queue_t *req_queue = &g_queues[i];
        uint64_t irq_flags;
        bio_request_t **pp;
        bio_request_t *cur;

        spin_lock_irqsave(&req_queue->lock, &irq_flags);
        pp = &req_queue->inflight_head;
        cur = req_queue->inflight_head;
        while (cur != NULL) {
            bio_request_t *next = cur->next_inflight;

            if (cur->deadline_ms != 0u && now_ms >= cur->deadline_ms) {
                *pp = next;
                cur->in_flight = false;
                cur->next_inflight = NULL;
                cur->result = HPEC_BLK_EIO;
                if (req_queue->in_flight != 0u) {
                    req_queue->in_flight--;
                }
                req_queue->completed++;
                req_queue->errors++;
                req_queue->timeouts++;
                if (cur->disk != NULL) {
                    cur->disk->io_errors++;
                }
                aborted++;
            } else {
                pp = &cur->next_inflight;
            }
            cur = next;
        }
        spin_unlock_irqrestore(&req_queue->lock, irq_flags);
    }
    return aborted;
}

uint64_t block_read_sectors(const gendisk_t *disk)
{
    return disk != NULL ? disk->read_sectors : 0u;
}

uint64_t block_write_sectors(const gendisk_t *disk)
{
    return disk != NULL ? disk->write_sectors : 0u;
}

uint32_t block_io_errors(const gendisk_t *disk)
{
    return disk != NULL ? disk->io_errors : 0u;
}
