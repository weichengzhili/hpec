/*
 * test_l1_kernel_integration.c —— kernel/lock + kernel/irq + kernel/workqueue 综合测试
 *
 * 该文件位于 kernel/tests/，不参与单模块自动发现；由综合测试命令同时编译：
 *   kernel/lock/include/src/lock.c
 *   kernel/irq/include/src/irq.c
 *   kernel/workqueue/include/src/workqueue.c
 *   kernel/tests/test_l1_kernel_integration.c
 *
 * 覆盖：中断注册/分发/线程化、softirq、tasklet、系统/专用 workqueue、延迟工作、
 *       cancel/flush、IRQ -> workqueue 下放链路、kthread 平台钩子。
 */

#include <stdint.h>
#include <string.h>

#include "test_harness.h"
#include "lock.h"
#include "irq.h"
#include "workqueue.h"
#include "mm.h"
#include "dma.h"
#include "device_model.h"
#include "platform.h"
#include "cdev.h"
#include "block.h"
#include "netdev.h"
#include "sched.h"
#include "realtime.h"
#include "debug.h"
#include "security.h"
#include "kernel.h"

static char g_task;
static char g_fake_thread;
static uint32_t g_irq_saves;
static uint32_t g_irq_restores;
static uint32_t g_fatal_count;
static uint32_t g_thread_wakes;
static uint32_t g_softirq_wakes;
static uint32_t g_tasklet_wakes;
static uint32_t g_storm_notifies;
static uint32_t g_wq_wakes;
static uint32_t g_kthread_creates;
static uint32_t g_kthread_stops;

static uint32_t g_irq_hits;
static uint32_t g_thread_hits;
static uint32_t g_softirq_hits;
static uint32_t g_tasklet_hits;
static uint32_t g_work_hits;
static uint32_t g_irq_work_hits;

static work_struct_t g_irq_work;

static uint32_t g_uevent_count;
static uint32_t g_dev_probe_count;
static uint32_t g_dev_remove_count;
static uint32_t g_platform_probe_count;
static uint32_t g_platform_remove_count;
static uint32_t g_cdev_open_count;
static uint32_t g_cdev_release_count;
static uint32_t g_cdev_wait_sleep_count;
static uint32_t g_cdev_wait_wake_count;

/* ---- platform hooks: lock ---- */
bool hpec_lock_arch_ready(void)
{
    return true;
}

uint64_t hpec_lock_irq_save(void)
{
    g_irq_saves++;
    return 0x12345678u;
}

void hpec_lock_irq_restore(uint64_t flags)
{
    g_irq_restores++;
    if (flags != 0x12345678u) {
        g_fatal_count++;
    }
}

void *hpec_lock_current_task(void)
{
    return &g_task;
}

void hpec_lock_cpu_relax(void)
{
    atomic_signal_fence(memory_order_seq_cst);
}

void hpec_lock_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

/* ---- platform hooks: irq ---- */
bool hpec_irq_controller_ready(void)
{
    return true;
}

int hpec_irq_controller_enable(uint32_t irq)
{
    (void)irq;
    return 0;
}

int hpec_irq_controller_disable(uint32_t irq)
{
    (void)irq;
    return 0;
}

int hpec_irq_controller_set_affinity(uint32_t irq, uint64_t cpu_mask)
{
    (void)irq;
    (void)cpu_mask;
    return 0;
}

void hpec_irq_thread_wake(uint32_t irq, void *dev_id)
{
    (void)irq;
    (void)dev_id;
    g_thread_wakes++;
}

void hpec_irq_softirq_wake(void)
{
    g_softirq_wakes++;
}

void hpec_irq_tasklet_wake(void)
{
    g_tasklet_wakes++;
}

void hpec_irq_storm_notify(uint32_t irq, uint64_t count)
{
    (void)irq;
    (void)count;
    g_storm_notifies++;
}

void hpec_irq_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

/* ---- platform hooks: workqueue / kthread ---- */
void hpec_wq_wake(workqueue_t *wq)
{
    (void)wq;
    g_wq_wakes++;
}

void hpec_wq_wait(work_struct_t *work)
{
    (void)work;
    hpec_lock_cpu_relax();
}

void hpec_wq_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

void *hpec_kthread_create(thread_fn_t fn, void *arg, const char *name)
{
    (void)fn;
    (void)arg;
    (void)name;
    g_kthread_creates++;
    return &g_fake_thread;
}

int hpec_kthread_stop(void *thread)
{
    if (thread != &g_fake_thread) {
        return HPEC_WQ_EINVAL;
    }
    g_kthread_stops++;
    return HPEC_WQ_OK;
}

bool hpec_kthread_should_stop(void)
{
    return false;
}

/* ---- platform hooks: mm ---- */
void *hpec_mm_map_phys(uintptr_t phys, size_t size)
{
    (void)size;
    return (void *)(uintptr_t)phys;
}

void hpec_mm_unmap_phys(void *virt, size_t size)
{
    (void)virt;
    (void)size;
}

void hpec_mm_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

/* ---- platform hooks: device model / platform driver / cdev ---- */
int hpec_uevent_send(device_t *dev, const char *action)
{
    (void)dev;
    (void)action;
    g_uevent_count++;
    return HPEC_DEV_OK;
}

bool hpec_of_device_is_available(void *node)
{
    return node != NULL;
}

const void *hpec_of_get_property(void *node, const char *name, int *len)
{
    static const char value[] = "ok";

    (void)node;
    (void)name;
    if (len != NULL) {
        *len = (int)(sizeof(value) - 1u);
    }
    return value;
}

uint32_t hpec_of_get_interrupt(void *node, uint32_t index)
{
    (void)node;
    return index == 0u ? 99u : 0u;
}

void hpec_device_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

void hpec_platform_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

void hpec_cdev_wait_sleep(void *wait)
{
    (void)wait;
    g_cdev_wait_sleep_count++;
}

void hpec_cdev_wait_wake(void *wait)
{
    (void)wait;
    g_cdev_wait_wake_count++;
}

void hpec_cdev_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

/* ---- block / netdev / sched / realtime / debug / security / kernel ---- */
static uint64_t g_fake_now_ms;
static uint32_t g_blk_complete_hits;
static uint32_t g_blk_stall_hits;
static int g_netdev_open_calls;
static int g_netdev_stop_calls;
static int g_netdev_xmit_calls;
static int g_netdev_set_mac_calls;
static int g_netdev_xmit_fail;
static int g_napi_poll_calls;
static int g_netif_delivered;
static int g_netif_tx_wakes;
static int g_link_up_calls;
static int g_link_down_calls;
static uint64_t g_online_mask = 0xFu;
static int g_sched_apply_calls;
static int g_sched_affinity_calls;
static int g_deadline_miss_calls;
static uint64_t g_rt_now_ns;
static int g_rt_program_calls;
static int g_rt_cancel_calls;
static int g_rt_violation_calls;
static bool g_rt_supported = true;
static char g_dbg_buf[512];
static size_t g_dbg_len;
static int g_ftrace_enable_calls;
static int g_ftrace_disable_calls;
static int g_ftrace_emit_calls;
static int g_kprobe_install_calls;
static int g_kprobe_remove_calls;
static int g_kprobe_pre_hits;
static int g_kprobe_post_hits;
static int g_dump_regs_calls;
static int g_capture_stack_calls;
static int g_oops_hook_calls;
static int g_kasan_checks;
static int g_aslr_calls;
static int g_nx_calls;
static int g_sec_audit_calls;
static int g_mod_init_calls;
static int g_mod_exit_calls;
static int g_mod_init_fail;

uint64_t hpec_block_now_ms(void)
{
    return g_fake_now_ms;
}

void hpec_block_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

int hpec_netif_deliver(net_device_t *dev, const void *data, size_t len)
{
    (void)dev;
    if (data == NULL || len == 0u) {
        return HPEC_NETDEV_EINVAL;
    }
    g_netif_delivered++;
    return HPEC_NETDEV_OK;
}

void hpec_netif_tx_wake(net_device_t *dev)
{
    (void)dev;
    g_netif_tx_wakes++;
}

void hpec_netdev_link_notify(net_device_t *dev, bool up)
{
    (void)dev;
    if (up) {
        g_link_up_calls++;
    } else {
        g_link_down_calls++;
    }
}

void hpec_netdev_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

int hpec_sched_apply(uint32_t tid, const sched_param_t *param)
{
    (void)tid;
    (void)param;
    g_sched_apply_calls++;
    return HPEC_SCHED_OK;
}

int hpec_sched_apply_affinity(uint32_t tid, uint64_t cpu_mask)
{
    (void)tid;
    (void)cpu_mask;
    g_sched_affinity_calls++;
    return HPEC_SCHED_OK;
}

uint64_t hpec_sched_online_mask(void)
{
    return g_online_mask;
}

void hpec_sched_deadline_miss(uint32_t tid, uint64_t runtime_ns,
                              uint64_t deadline_ns)
{
    (void)tid;
    (void)runtime_ns;
    (void)deadline_ns;
    g_deadline_miss_calls++;
}

void hpec_sched_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

bool hpec_rt_kernel_supports_rt(void)
{
    return g_rt_supported;
}

uint64_t hpec_rt_now_ns(void)
{
    return g_rt_now_ns;
}

int hpec_rt_hrtimer_program(uint64_t *timer, uint64_t expires_ns)
{
    (void)timer;
    (void)expires_ns;
    g_rt_program_calls++;
    return HPEC_RT_OK;
}

int hpec_rt_hrtimer_cancel(uint64_t *timer)
{
    (void)timer;
    g_rt_cancel_calls++;
    return HPEC_RT_OK;
}

void hpec_rt_latency_violation(uint64_t observed_ns, uint64_t budget_ns)
{
    (void)observed_ns;
    (void)budget_ns;
    g_rt_violation_calls++;
}

void hpec_rt_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

void hpec_debug_console_write(const char *buf, size_t len)
{
    size_t space;

    if (buf == NULL || g_dbg_len + 1u >= sizeof(g_dbg_buf)) {
        return;
    }
    space = sizeof(g_dbg_buf) - 1u - g_dbg_len;
    if (len > space) {
        len = space;
    }
    memcpy(g_dbg_buf + g_dbg_len, buf, len);
    g_dbg_len += len;
    g_dbg_buf[g_dbg_len] = '\0';
}

int hpec_ftrace_enable(const char *func)
{
    (void)func;
    g_ftrace_enable_calls++;
    return HPEC_DBG_OK;
}

void hpec_ftrace_disable(void)
{
    g_ftrace_disable_calls++;
}

void hpec_ftrace_emit(const char *buf, size_t len)
{
    (void)buf;
    (void)len;
    g_ftrace_emit_calls++;
}

int hpec_kprobe_install(const char *func, kprobe_handler_t pre,
                        kprobe_handler_t post)
{
    (void)func;
    (void)pre;
    (void)post;
    g_kprobe_install_calls++;
    return HPEC_DBG_OK;
}

void hpec_kprobe_remove(const char *func)
{
    (void)func;
    g_kprobe_remove_calls++;
}

void hpec_debug_dump_registers(void)
{
    g_dump_regs_calls++;
}

void hpec_debug_capture_stack(void)
{
    g_capture_stack_calls++;
}

bool hpec_debug_kasan_supported(void)
{
    return true;
}

int hpec_debug_kasan_check(uintptr_t addr, size_t size)
{
    (void)addr;
    (void)size;
    g_kasan_checks++;
    return HPEC_DBG_OK;
}

void hpec_debug_oops(uintptr_t pc, uintptr_t lr)
{
    (void)pc;
    (void)lr;
    g_oops_hook_calls++;
}

void hpec_debug_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

int hpec_sec_set_aslr(bool enable)
{
    (void)enable;
    g_aslr_calls++;
    return HPEC_SEC_OK;
}

int hpec_sec_set_nx(uintptr_t region, bool enable)
{
    (void)region;
    (void)enable;
    g_nx_calls++;
    return HPEC_SEC_OK;
}

void hpec_sec_audit(uint32_t event_id, uint32_t subject, uint32_t result)
{
    (void)event_id;
    (void)subject;
    (void)result;
    g_sec_audit_calls++;
}

void hpec_sec_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

void hpec_kernel_fatal(const char *reason)
{
    (void)reason;
    g_fatal_count++;
}

/* ---- test callbacks ---- */
static uint32_t test_irq_handler(uint32_t irq, void *dev_id)
{
    (void)irq;
    (void)dev_id;
    g_irq_hits++;
    return HPEC_IRQ_HANDLED;
}

static uint32_t test_irq_thread(uint32_t irq, void *dev_id)
{
    (void)irq;
    (void)dev_id;
    g_thread_hits++;
    return HPEC_IRQ_HANDLED;
}

static void test_softirq_fn(void *arg)
{
    (void)arg;
    g_softirq_hits++;
}

static void test_tasklet_fn(uintptr_t data)
{
    (void)data;
    g_tasklet_hits++;
}

static void test_work_fn(void *arg)
{
    (void)arg;
    g_work_hits++;
}

static void test_irq_work_fn(void *arg)
{
    (void)arg;
    g_irq_work_hits++;
}

static int test_kthread_fn(void *arg)
{
    (void)arg;
    return 0;
}

static uint32_t test_irq_schedule_work(uint32_t irq, void *dev_id)
{
    (void)irq;
    (void)dev_id;
    (void)schedule_work(&g_irq_work);
    return HPEC_IRQ_HANDLED;
}

static int test_device_probe(device_t *dev)
{
    g_dev_probe_count++;
    return dev->driver_data != NULL ? HPEC_DEV_OK : HPEC_DEV_EINVAL;
}

static void test_device_remove(device_t *dev)
{
    (void)dev;
    g_dev_remove_count++;
}

static ssize_t test_attr_show(device_t *dev, char *buf, size_t len)
{
    (void)dev;
    if (len == 0u) {
        return 0;
    }
    buf[0] = 'A';
    return 1;
}

static ssize_t test_attr_store(device_t *dev, const char *buf, size_t len)
{
    (void)dev;
    (void)buf;
    return (ssize_t)len;
}

static const device_attribute_t g_device_attrs[] = {
    { "value", test_attr_show, test_attr_store }
};

static const char *g_device_compat[] = { "hpec,test-device", NULL };

static int test_platform_probe(platform_device_t *dev)
{
    uint32_t irq = 0u;
    size_t size = 0u;
    void *clock;
    void *pinctrl;

    if (devm_get_irq(dev, 0u, &irq) != HPEC_PLATFORM_OK || irq != 32u) {
        return HPEC_PLATFORM_EINVAL;
    }
    if (devm_get_mmio(dev, 0u, &size) != 0x1000u || size != 0x100u) {
        return HPEC_PLATFORM_EINVAL;
    }
    clock = devm_get_clock(dev, 0u);
    pinctrl = devm_get_pinctrl(dev, "default");
    if (clock == NULL || pinctrl == NULL) {
        return HPEC_PLATFORM_EINVAL;
    }
    g_platform_probe_count++;
    return HPEC_PLATFORM_OK;
}

static void test_platform_remove(platform_device_t *dev)
{
    (void)dev;
    g_platform_remove_count++;
}

static const char *g_platform_compat[] = { "hpec,platform-device", NULL };

static int test_cdev_open(void *inode, void *file)
{
    (void)inode;
    (void)file;
    g_cdev_open_count++;
    return HPEC_CDEV_OK;
}

static int test_cdev_release(void *inode, void *file)
{
    (void)inode;
    (void)file;
    g_cdev_release_count++;
    return HPEC_CDEV_OK;
}

static ssize_t test_cdev_read(void *file, char *buf, size_t len, uint64_t off)
{
    (void)file;
    (void)off;
    if (len == 0u) {
        return 0;
    }
    buf[0] = 'R';
    return 1;
}

static ssize_t test_cdev_write(void *file, const char *buf, size_t len,
                               uint64_t off)
{
    (void)file;
    (void)buf;
    (void)off;
    return (ssize_t)len;
}

static int test_cdev_ioctl(void *file, uint32_t cmd, uintptr_t arg)
{
    (void)file;
    (void)cmd;
    (void)arg;
    return HPEC_CDEV_OK;
}

static const cdev_ops_t g_cdev_ops = {
    test_cdev_open,
    test_cdev_release,
    test_cdev_read,
    test_cdev_write,
    test_cdev_ioctl,
    NULL,
    NULL
};

static void reset_counters(void)
{
    g_irq_saves = 0u;
    g_irq_restores = 0u;
    g_fatal_count = 0u;
    g_thread_wakes = 0u;
    g_softirq_wakes = 0u;
    g_tasklet_wakes = 0u;
    g_storm_notifies = 0u;
    g_wq_wakes = 0u;
    g_kthread_creates = 0u;
    g_kthread_stops = 0u;
    g_irq_hits = 0u;
    g_thread_hits = 0u;
    g_softirq_hits = 0u;
    g_tasklet_hits = 0u;
    g_work_hits = 0u;
    g_irq_work_hits = 0u;
    g_uevent_count = 0u;
    g_dev_probe_count = 0u;
    g_dev_remove_count = 0u;
    g_platform_probe_count = 0u;
    g_platform_remove_count = 0u;
    g_cdev_open_count = 0u;
    g_cdev_release_count = 0u;
    g_cdev_wait_sleep_count = 0u;
    g_cdev_wait_wake_count = 0u;
}

static void test_irq_registration_and_dispatch(void)
{
    static int dev1;
    static int dev2;

    TEST_ASSERT_EQ(irq_request(42u, test_irq_handler, 0u, "irq42", &dev1),
                   HPEC_IRQ_OK, "irq request");
    TEST_ASSERT_EQ(irq_dispatch(42u), HPEC_IRQ_OK, "irq dispatch");
    TEST_ASSERT_EQ(g_irq_hits, 1u, "irq hit");
    TEST_ASSERT_EQ(irq_count(42u), 1u, "irq count");
    TEST_ASSERT_EQ(irq_free(42u, &dev1), HPEC_IRQ_OK, "irq free");

    TEST_ASSERT_EQ(irq_request_threaded(43u, test_irq_handler,
                                        test_irq_thread, 0u, "irq43", &dev2),
                   HPEC_IRQ_OK, "threaded irq request");
    TEST_ASSERT_EQ(irq_dispatch(43u), HPEC_IRQ_OK, "threaded irq dispatch");
    TEST_ASSERT_EQ(g_thread_wakes, 1u, "thread wake");
    TEST_ASSERT_EQ(irq_thread_dispatch(43u, &dev2), HPEC_IRQ_OK,
                   "thread dispatch");
    TEST_ASSERT_EQ(g_thread_hits, 1u, "thread hit");
    TEST_ASSERT_EQ(irq_free(43u, &dev2), HPEC_IRQ_OK, "threaded irq free");
}

static void test_irq_storm(void)
{
    static int dev;

    irq_set_storm_limit(2u);
    TEST_ASSERT_EQ(irq_request(44u, test_irq_handler, 0u, "storm", &dev),
                   HPEC_IRQ_OK, "storm irq request");
    (void)irq_dispatch(44u);
    (void)irq_dispatch(44u);
    TEST_ASSERT(g_storm_notifies >= 1u, "storm notify");
    TEST_ASSERT_EQ(irq_free(44u, &dev), HPEC_IRQ_OK, "storm irq free");
    irq_set_storm_limit(0u);
}

static void test_softirq_and_tasklet(void)
{
    TEST_ASSERT_EQ(softirq_register(3u, test_softirq_fn, NULL),
                   HPEC_IRQ_OK, "softirq register");
    TEST_ASSERT_EQ(softirq_raise(3u), HPEC_IRQ_OK, "softirq raise");
    TEST_ASSERT_EQ(softirq_run(1u), 1, "softirq run");
    TEST_ASSERT_EQ(g_softirq_hits, 1u, "softirq hit");
    TEST_ASSERT_EQ(g_softirq_wakes, 1u, "softirq wake");
    TEST_ASSERT_EQ(softirq_unregister(3u), HPEC_IRQ_OK, "softirq unregister");

    TEST_ASSERT_EQ(tasklet_schedule(test_tasklet_fn, 0x1234u), HPEC_IRQ_OK,
                   "tasklet schedule");
    TEST_ASSERT_EQ(tasklet_run(1u), 1, "tasklet run");
    TEST_ASSERT_EQ(g_tasklet_hits, 1u, "tasklet hit");
    TEST_ASSERT_EQ(g_tasklet_wakes, 1u, "tasklet wake");
}

static void test_workqueue_system_and_delayed(void)
{
    work_struct_t work;
    work_struct_t delayed;

    workqueue_init();
    work_init(&work, test_work_fn, NULL);
    TEST_ASSERT_EQ(schedule_work(&work), HPEC_WQ_OK, "schedule work");
    TEST_ASSERT_EQ(atomic_load(&work.state), HPEC_WORK_QUEUED,
                   "work queued state");
    TEST_ASSERT_EQ(workqueue_run_system(1u), 1, "system run");
    TEST_ASSERT_EQ(g_work_hits, 1u, "work hit");
    TEST_ASSERT(flush_work(&work), "flush work");
    TEST_ASSERT_EQ(atomic_load(&work.state), HPEC_WORK_IDLE,
                   "work idle state");

    work_init(&delayed, test_work_fn, NULL);
    TEST_ASSERT_EQ(schedule_delayed_work(&delayed, 10u), HPEC_WQ_OK,
                   "schedule delayed");
    workqueue_tick(5u);
    TEST_ASSERT_EQ(atomic_load(&delayed.state), HPEC_WORK_DELAYED,
                   "delayed still delayed");
    TEST_ASSERT_EQ(workqueue_run_system(1u), 0, "no early run");
    workqueue_tick(6u);
    TEST_ASSERT_EQ(atomic_load(&delayed.state), HPEC_WORK_QUEUED,
                   "delayed due");
    TEST_ASSERT_EQ(workqueue_run_system(1u), 1, "delayed run");
}

static void test_workqueue_dedicated_and_cancel(void)
{
    workqueue_t *wq;
    work_struct_t work;
    work_struct_t cancelled;

    g_work_hits = 0u;
    wq = alloc_workqueue("test-wq", 0u, 0);
    TEST_ASSERT(wq != NULL, "alloc workqueue");
    work_init(&work, test_work_fn, NULL);
    TEST_ASSERT_EQ(queue_work(wq, &work), HPEC_WQ_OK, "queue work");
    TEST_ASSERT_EQ(workqueue_run(wq, 1u), 1, "dedicated run");
    TEST_ASSERT_EQ(g_work_hits, 1u, "dedicated hit");

    work_init(&cancelled, test_work_fn, NULL);
    TEST_ASSERT_EQ(queue_work(wq, &cancelled), HPEC_WQ_OK, "queue cancel work");
    TEST_ASSERT(cancel_work(&cancelled), "cancel queued work");
    TEST_ASSERT_EQ(workqueue_run(wq, 1u), 0, "cancel prevents run");
    destroy_workqueue(wq);
}

static void test_irq_to_workqueue_and_kthread(void)
{
    static int dev;
    void *thread;

    work_init(&g_irq_work, test_irq_work_fn, NULL);
    TEST_ASSERT_EQ(irq_request(45u, test_irq_schedule_work, 0u, "irq-work",
                               &dev),
                   HPEC_IRQ_OK, "irq work request");
    TEST_ASSERT_EQ(irq_dispatch(45u), HPEC_IRQ_OK, "irq work dispatch");
    TEST_ASSERT_EQ(atomic_load(&g_irq_work.state), HPEC_WORK_QUEUED,
                   "irq queued work");
    TEST_ASSERT_EQ(workqueue_run_system(1u), 1, "irq work run");
    TEST_ASSERT_EQ(g_irq_work_hits, 1u, "irq work hit");
    TEST_ASSERT_EQ(irq_free(45u, &dev), HPEC_IRQ_OK, "irq work free");

    thread = kthread_run(test_kthread_fn, NULL, "kthread");
    TEST_ASSERT(thread == &g_fake_thread, "kthread create");
    TEST_ASSERT_EQ(kthread_stop(thread), HPEC_WQ_OK, "kthread stop");
    TEST_ASSERT_EQ(g_kthread_creates, 1u, "kthread create count");
    TEST_ASSERT_EQ(g_kthread_stops, 1u, "kthread stop count");
}

static void test_mm_buddy_and_slab(void)
{
    uint64_t base;
    void *page;
    void *small;
    void *zero;
    void *big;
    void *vmem;
    bool below;

    mm_init(NULL, HPEC_MM_DEFAULT_PAGES);
    base = mm_free_page_count();
    TEST_ASSERT(base == HPEC_MM_DEFAULT_PAGES, "mm initial free");

    page = mm_alloc_pages(0u);
    TEST_ASSERT(page != NULL, "mm alloc page");
    TEST_ASSERT_EQ(mm_free_page_count(), base - 1u, "mm page count down");
    mm_free_pages(page, 0u);
    TEST_ASSERT_EQ(mm_free_page_count(), base, "mm page count restored");

    small = mm_kmalloc(100u);
    TEST_ASSERT(small != NULL, "mm kmalloc small");
    mm_kfree(small);

    zero = mm_kzalloc(64u);
    TEST_ASSERT(zero != NULL, "mm kzalloc");
    TEST_ASSERT_EQ(((uint8_t *)zero)[0], 0u, "mm kzalloc zero");
    mm_kfree(zero);

    big = mm_kmalloc(5000u);
    TEST_ASSERT(big != NULL, "mm kmalloc big");
    mm_kfree(big);

    vmem = mm_vmalloc(8192u);
    TEST_ASSERT(vmem != NULL, "mm vmalloc");
    mm_vfree(vmem);

    mm_set_watermark(base + 1u);
    TEST_ASSERT_EQ(mm_watermark_check(&below), HPEC_OK, "mm watermark status");
    TEST_ASSERT(below, "mm watermark");
    mm_set_watermark(0u);
    TEST_ASSERT_EQ(mm_watermark_check(&below), HPEC_OK, "mm watermark clear status");
    TEST_ASSERT(!below, "mm watermark clear");
    TEST_ASSERT_EQ(mm_watermark_check(NULL), HPEC_EINVAL, "mm watermark null out");
}

static void test_dma_coherent_and_streaming(void)
{
    uintptr_t handle = 0u;
    void *coherent;
    dma_sg_t sg[2];
    int mapped;

    dma_init();
    TEST_ASSERT(hpec_dma_ready(), "dma ready");

    coherent = dma_alloc_coherent(NULL, 4096u, &handle);
    TEST_ASSERT(coherent != NULL, "dma coherent");
    TEST_ASSERT_EQ(handle, (uintptr_t)coherent, "dma handle");

    handle = dma_map_single(NULL, coherent, 1024u, DMA_TO_DEVICE);
    TEST_ASSERT_EQ(handle, (uintptr_t)coherent, "dma map single");
    dma_sync_for_device(NULL, handle, 1024u, DMA_TO_DEVICE);
    dma_sync_for_cpu(NULL, handle, 1024u, DMA_TO_DEVICE);
    dma_unmap_single(NULL, handle, 1024u, DMA_TO_DEVICE);

    sg[0].addr = (uintptr_t)coherent;
    sg[0].len = 512u;
    sg[1].addr = (uintptr_t)coherent + 512u;
    sg[1].len = 512u;
    mapped = -1;
    TEST_ASSERT_EQ(dma_map_sg(NULL, sg, 2, DMA_BIDIRECTIONAL, &mapped), HPEC_OK,
                   "dma map sg status");
    TEST_ASSERT_EQ(mapped, 2, "dma map sg count");
    dma_unmap_sg(NULL, sg, 2, DMA_BIDIRECTIONAL);
    TEST_ASSERT_EQ(dma_map_sg(NULL, sg, 2, DMA_BIDIRECTIONAL, NULL),
                   HPEC_EINVAL, "dma map sg null out");

    dma_free_coherent(NULL, 4096u, coherent, handle);
    TEST_ASSERT_EQ(iommu_attach_device(NULL, NULL), HPEC_ENOSYS,
                   "iommu default");
}

static void test_device_model(void)
{
    int marker = 1;
    device_t dev;
    device_driver_t drv;
    char buf[8];

    memset(&dev, 0, sizeof(dev));
    memset(&drv, 0, sizeof(drv));
    dev.name = "dev0";
    dev.bus_name = "platform";
    dev.compatible = "hpec,test-device";
    dev.driver_data = &marker;
    drv.name = "drv0";
    drv.bus_name = "platform";
    drv.compatible = g_device_compat;
    drv.probe = test_device_probe;
    drv.remove = test_device_remove;

    device_model_init();
    TEST_ASSERT_EQ(device_register(&dev), HPEC_DEV_OK, "device register");
    TEST_ASSERT_EQ(driver_register(&drv), HPEC_DEV_OK, "driver register");
    TEST_ASSERT(dev.bound, "device bound");
    TEST_ASSERT(dev.driver == &drv, "device driver");
    TEST_ASSERT_EQ(g_dev_probe_count, 1u, "device probe count");

    TEST_ASSERT_EQ(sysfs_create_group(&dev, g_device_attrs, 1u), HPEC_DEV_OK,
                   "sysfs create");
    TEST_ASSERT_EQ(sysfs_show(&dev, "value", buf, sizeof(buf)), 1,
                   "sysfs show");
    TEST_ASSERT_EQ(buf[0], 'A', "sysfs value");
    TEST_ASSERT_EQ(sysfs_store(&dev, "value", "xyz", 3u), 3,
                   "sysfs store");
    TEST_ASSERT_EQ(uevent_send(&dev, "add"), HPEC_DEV_OK, "uevent");
    TEST_ASSERT_EQ(g_uevent_count, 1u, "uevent count");
    sysfs_remove_group(&dev);

    TEST_ASSERT_EQ(device_unregister(&dev), HPEC_DEV_OK, "device unregister");
    TEST_ASSERT_EQ(g_dev_remove_count, 1u, "device remove count");
    TEST_ASSERT_EQ(driver_unregister(&drv), HPEC_DEV_OK, "driver unregister");
}

static void test_platform_driver(void)
{
    static int clock_obj;
    static int pinctrl_obj;
    platform_resource_t resources[] = {
        { RES_IRQ, 0u, 0u, 32u, NULL, NULL },
        { RES_MEM, 0x1000u, 0x100u, 0u, NULL, NULL },
        { RES_CLOCK, 0u, 0u, 0u, NULL, &clock_obj },
        { RES_PINCTRL, 0u, 0u, 0u, "default", &pinctrl_obj }
    };
    platform_device_t pdev;
    platform_driver_t pdrv;
    uint32_t irq = 0u;
    size_t size = 0u;
    int len = 0;
    const void *prop;

    memset(&pdev, 0, sizeof(pdev));
    memset(&pdrv, 0, sizeof(pdrv));
    pdev.name = "pdev0";
    pdev.compatible = "hpec,platform-device";
    pdev.resources = resources;
    pdev.resource_count = sizeof(resources) / sizeof(resources[0]);
    pdrv.name = "pdrv0";
    pdrv.bus_name = "platform";
    pdrv.of_match_table = g_platform_compat;
    pdrv.probe = test_platform_probe;
    pdrv.remove = test_platform_remove;

    platform_driver_init();
    TEST_ASSERT_EQ(platform_device_register(&pdev), HPEC_PLATFORM_OK,
                   "platform device register");
    TEST_ASSERT_EQ(platform_driver_register(&pdrv), HPEC_PLATFORM_OK,
                   "platform driver register");
    TEST_ASSERT(pdev.bound, "platform bound");
    TEST_ASSERT_EQ(g_platform_probe_count, 1u, "platform probe count");

    TEST_ASSERT_EQ(devm_get_irq(&pdev, 0u, &irq), HPEC_PLATFORM_OK,
                   "platform irq");
    TEST_ASSERT_EQ(irq, 32u, "platform irq value");
    TEST_ASSERT_EQ(devm_get_mmio(&pdev, 0u, &size), 0x1000u, "platform mmio");
    TEST_ASSERT_EQ(size, 0x100u, "platform mmio size");
    TEST_ASSERT(devm_get_clock(&pdev, 0u) == &clock_obj, "platform clock");
    TEST_ASSERT(devm_get_pinctrl(&pdev, "default") == &pinctrl_obj,
                "platform pinctrl");
    TEST_ASSERT_EQ(of_device_is_available(&pdev), 1, "of available");
    prop = of_get_property(&pdev, "status", &len);
    TEST_ASSERT(prop != NULL && len == 2, "of property");
    TEST_ASSERT_EQ(of_get_interrupt(&pdev, 0u), 99u, "of interrupt");

    TEST_ASSERT_EQ(platform_device_unregister(&pdev), HPEC_PLATFORM_OK,
                   "platform device unregister");
    TEST_ASSERT_EQ(g_platform_remove_count, 1u, "platform remove count");
    TEST_ASSERT_EQ(platform_driver_unregister(&pdrv), HPEC_PLATFORM_OK,
                   "platform driver unregister");
}

static void test_char_device(void)
{
    uint32_t major = 0u;
    uint32_t minor = 0u;
    int file = 0;
    int wait_token = 0;
    char buf[8];
    char src[4] = { 'a', 'b', 'c', '\0' };
    char dst[4] = { 0, 0, 0, 0 };

    cdev_init();
    TEST_ASSERT_EQ(cdev_register("hpec-cdev", &g_cdev_ops, &major, &minor),
                   HPEC_CDEV_OK, "cdev register");
    TEST_ASSERT(major >= HPEC_CDEV_MAJOR_BASE, "cdev major");
    TEST_ASSERT_EQ(cdev_open("hpec-cdev", NULL, &file), HPEC_CDEV_OK,
                   "cdev open");
    TEST_ASSERT_EQ(g_cdev_open_count, 1u, "cdev open count");
    TEST_ASSERT_EQ(cdev_unregister("hpec-cdev", major, minor),
                   HPEC_CDEV_EBUSY, "cdev unregister busy");
    TEST_ASSERT_EQ(cdev_read("hpec-cdev", &file, buf, sizeof(buf), 0u), 1,
                   "cdev read");
    TEST_ASSERT_EQ(buf[0], 'R', "cdev read value");
    TEST_ASSERT_EQ(cdev_write("hpec-cdev", &file, src, 3u, 0u), 3,
                   "cdev write");
    TEST_ASSERT_EQ(cdev_ioctl("hpec-cdev", &file, 1u, 0u), HPEC_CDEV_OK,
                   "cdev ioctl");
    TEST_ASSERT_EQ(copy_to_user(dst, src, 3u), 0, "copy to user");
    TEST_ASSERT(memcmp(dst, src, 3u) == 0, "copy to user value");
    memset(dst, 0, sizeof(dst));
    TEST_ASSERT_EQ(copy_from_user(dst, src, 3u), 0, "copy from user");
    TEST_ASSERT(memcmp(dst, src, 3u) == 0, "copy from user value");
    wait_queue_sleep(&wait_token);
    wait_queue_wake(&wait_token);
    TEST_ASSERT_EQ(g_cdev_wait_sleep_count, 1u, "cdev wait sleep");
    TEST_ASSERT_EQ(g_cdev_wait_wake_count, 1u, "cdev wait wake");
    TEST_ASSERT_EQ(cdev_release("hpec-cdev", NULL, &file), HPEC_CDEV_OK,
                   "cdev release");
    TEST_ASSERT_EQ(g_cdev_release_count, 1u, "cdev release count");
    TEST_ASSERT_EQ(cdev_unregister("hpec-cdev", major, minor), HPEC_CDEV_OK,
                   "cdev unregister");
}

/* ---- block ---- */
static void test_blk_handler(bio_request_t *req, void *arg)
{
    (void)arg;
    g_blk_complete_hits++;
    (void)block_complete_request(req, 0);
}

static void test_blk_stall_handler(bio_request_t *req, void *arg)
{
    (void)req;
    (void)arg;
    g_blk_stall_hits++;
}

static void test_block_device(void)
{
    request_queue_t *q;
    request_queue_t *q2;
    gendisk_t disk;
    gendisk_t disk2;
    bio_request_t req;
    uint8_t buf[1024];

    g_blk_complete_hits = 0u;
    g_blk_stall_hits = 0u;
    g_fake_now_ms = 0u;
    block_init();

    q = blk_mq_init_queue(2u);
    TEST_ASSERT(q != NULL, "blk queue init");
    TEST_ASSERT_EQ(blk_mq_depth(q), 2, "blk depth");
    TEST_ASSERT_EQ(block_queue_request_handler(q, test_blk_handler, NULL),
                   HPEC_BLK_OK, "blk handler install");

    memset(&disk, 0, sizeof(disk));
    disk.name = "hpecblk0";
    disk.capacity_sectors = 2048u;
    disk.sector_size = 512u;
    disk.queue = q;

    TEST_ASSERT_EQ(block_device_register(&disk), HPEC_BLK_OK, "blk register");
    TEST_ASSERT(disk.major >= HPEC_BLK_MAJOR_BASE, "blk major");
    TEST_ASSERT_EQ(block_device_register(&disk), HPEC_BLK_EBUSY,
                   "blk double register");

    memset(&req, 0, sizeof(req));
    req.op = BIO_READ;
    req.sector = 0u;
    req.sector_count = 4u;
    req.buffer = buf;
    req.buffer_len = 512u;
    TEST_ASSERT_EQ(block_submit_bio(&disk, &req), HPEC_BLK_EINVAL,
                   "blk short buffer");

    req.buffer_len = sizeof(buf);
    req.sector_count = 2u;
    TEST_ASSERT_EQ(block_submit_bio(&disk, &req), HPEC_BLK_OK, "blk read submit");
    TEST_ASSERT_EQ(g_blk_complete_hits, 1u, "blk handler hits");
    TEST_ASSERT_EQ(blk_mq_completed(q), 1u, "blk completed");
    TEST_ASSERT_EQ(blk_mq_in_flight(q), 0u, "blk in flight");
    TEST_ASSERT_EQ(block_read_sectors(&disk), 2u, "blk read sectors");
    TEST_ASSERT_EQ(block_complete_request(&req, 0), HPEC_BLK_EINVAL,
                   "blk double complete");

    req.sector = 2047u;
    req.sector_count = 2u;
    TEST_ASSERT_EQ(block_submit_bio(&disk, &req), HPEC_BLK_EINVAL, "blk range");

    req.op = BIO_WRITE;
    req.sector = 8u;
    req.sector_count = 2u;
    TEST_ASSERT_EQ(block_submit_bio(&disk, &req), HPEC_BLK_OK, "blk write submit");
    TEST_ASSERT_EQ(block_write_sectors(&disk), 2u, "blk write sectors");

    q2 = blk_mq_init_queue(4u);
    TEST_ASSERT(q2 != NULL, "blk queue2 init");
    TEST_ASSERT_EQ(block_queue_request_handler(q2, test_blk_stall_handler, NULL),
                   HPEC_BLK_OK, "blk stall handler");
    TEST_ASSERT_EQ(blk_mq_set_timeout(q2, 100u), HPEC_BLK_OK, "blk timeout set");

    memset(&disk2, 0, sizeof(disk2));
    disk2.name = "hpecblk1";
    disk2.capacity_sectors = 1024u;
    disk2.sector_size = 512u;
    disk2.queue = q2;
    TEST_ASSERT_EQ(block_device_register(&disk2), HPEC_BLK_OK, "blk2 register");
    TEST_ASSERT_EQ(blk_mq_destroy_queue(q2), HPEC_BLK_EBUSY, "blk destroy busy");

    memset(&req, 0, sizeof(req));
    req.op = BIO_READ;
    req.sector = 0u;
    req.sector_count = 1u;
    req.buffer = buf;
    req.buffer_len = 512u;
    g_fake_now_ms = 1000u;
    TEST_ASSERT_EQ(block_submit_bio(&disk2, &req), HPEC_BLK_OK, "blk2 submit");
    TEST_ASSERT_EQ(g_blk_stall_hits, 1u, "blk stall hits");
    TEST_ASSERT_EQ(blk_mq_in_flight(q2), 1u, "blk2 in flight");
    TEST_ASSERT_EQ(block_device_unregister(&disk2), HPEC_BLK_EBUSY,
                   "blk2 busy unregister");
    TEST_ASSERT_EQ(block_abort_stale(1099u), 0u, "blk no stale");
    TEST_ASSERT_EQ(block_abort_stale(1100u), 1u, "blk stale abort");
    TEST_ASSERT_EQ(blk_mq_timeouts(q2), 1u, "blk timeouts");
    TEST_ASSERT_EQ(blk_mq_in_flight(q2), 0u, "blk2 drained");
    TEST_ASSERT_EQ(block_complete_request(&req, 0), HPEC_BLK_EINVAL,
                   "blk aborted cannot complete");
    TEST_ASSERT_EQ(block_device_unregister(&disk2), HPEC_BLK_OK,
                   "blk2 unregister");
    TEST_ASSERT_EQ(blk_mq_destroy_queue(q2), HPEC_BLK_OK, "blk2 destroy");

    TEST_ASSERT_EQ(block_device_unregister(&disk), HPEC_BLK_OK, "blk unregister");
    TEST_ASSERT_EQ(blk_mq_destroy_queue(q), HPEC_BLK_OK, "blk destroy");
}

/* ---- netdev ---- */
static int test_netdev_open(net_device_t *dev)
{
    (void)dev;
    g_netdev_open_calls++;
    return HPEC_NETDEV_OK;
}

static int test_netdev_stop(net_device_t *dev)
{
    (void)dev;
    g_netdev_stop_calls++;
    return HPEC_NETDEV_OK;
}

static int test_netdev_xmit(net_device_t *dev, const void *skb, size_t len)
{
    (void)dev;
    (void)skb;
    (void)len;
    g_netdev_xmit_calls++;
    return g_netdev_xmit_fail != 0 ? -1 : HPEC_NETDEV_OK;
}

static int test_netdev_set_mac(net_device_t *dev, const uint8_t *mac)
{
    (void)dev;
    (void)mac;
    g_netdev_set_mac_calls++;
    return HPEC_NETDEV_OK;
}

static const netdev_ops_t g_netdev_ops = {
    test_netdev_open,
    test_netdev_stop,
    test_netdev_xmit,
    test_netdev_set_mac
};

static int test_napi_poll(net_device_t *dev, int budget)
{
    (void)dev;
    g_napi_poll_calls++;
    return budget > 1 ? 1 : budget;
}

static void test_net_device(void)
{
    net_device_t dev;
    uint8_t zero_mac[6] = { 0u, 0u, 0u, 0u, 0u, 0u };
    uint8_t good_mac[6] = { 0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u };
    uint8_t new_mac[6] = { 0x02u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu };
    uint8_t frame[64];

    g_netdev_open_calls = 0;
    g_netdev_stop_calls = 0;
    g_netdev_xmit_calls = 0;
    g_netdev_set_mac_calls = 0;
    g_netdev_xmit_fail = 0;
    g_napi_poll_calls = 0;
    g_netif_delivered = 0;
    g_netif_tx_wakes = 0;
    g_link_up_calls = 0;
    g_link_down_calls = 0;

    memset(&dev, 0, sizeof(dev));
    memset(frame, 0x5A, sizeof(frame));
    netdev_init();

    dev.name = "eth-test";
    memcpy(dev.mac, zero_mac, sizeof(dev.mac));
    dev.mtu = 1500u;
    TEST_ASSERT_EQ(netdev_register(&dev, &g_netdev_ops), HPEC_NETDEV_EINVAL,
                   "netdev bad mac");

    memcpy(dev.mac, good_mac, sizeof(dev.mac));
    TEST_ASSERT_EQ(netdev_register(&dev, &g_netdev_ops), HPEC_NETDEV_OK,
                   "netdev register");
    TEST_ASSERT_EQ(netdev_register(&dev, &g_netdev_ops), HPEC_NETDEV_EBUSY,
                   "netdev double register");
    TEST_ASSERT_EQ(netdev_xmit(&dev, frame, sizeof(frame)), HPEC_NETDEV_EDOWN,
                   "netdev xmit down");
    TEST_ASSERT_EQ(netdev_open(&dev), HPEC_NETDEV_OK, "netdev open");
    TEST_ASSERT_EQ(g_link_up_calls, 1, "netdev link up");
    TEST_ASSERT_EQ(netdev_open(&dev), HPEC_NETDEV_EBUSY, "netdev double open");

    TEST_ASSERT_EQ(napi_enable(&dev, test_napi_poll), HPEC_NETDEV_OK,
                   "napi enable");
    TEST_ASSERT_EQ(napi_schedule(&dev), HPEC_NETDEV_OK, "napi schedule");
    TEST_ASSERT_EQ(napi_run(&dev, 16), 1, "napi run");
    TEST_ASSERT_EQ(napi_run(&dev, 16), 0, "napi idle");
    TEST_ASSERT_EQ(g_napi_poll_calls, 1, "napi poll calls");

    TEST_ASSERT_EQ(netif_receive(&dev, frame, sizeof(frame)), HPEC_NETDEV_OK,
                   "netif receive");
    TEST_ASSERT_EQ(g_netif_delivered, 1, "netif delivered");
    TEST_ASSERT_EQ(netdev_rx_packets(&dev), 1u, "netdev rx packets");

    TEST_ASSERT_EQ(netdev_xmit(&dev, frame, sizeof(frame)), HPEC_NETDEV_OK,
                   "netdev xmit");
    TEST_ASSERT_EQ(netdev_tx_packets(&dev), 1u, "netdev tx packets");
    TEST_ASSERT_EQ(netdev_xmit(&dev, frame, 4u), HPEC_NETDEV_EMSGSIZE,
                   "netdev short frame");

    netif_stop_queue(&dev);
    TEST_ASSERT_EQ(netdev_xmit(&dev, frame, sizeof(frame)), HPEC_NETDEV_EAGAIN,
                   "netdev tx stopped");
    TEST_ASSERT_EQ(netdev_tx_dropped(&dev), 1u, "netdev tx dropped");
    netif_wake_queue(&dev);
    TEST_ASSERT_EQ(g_netif_tx_wakes, 1, "netif tx wake");

    TEST_ASSERT_EQ(netdev_close(&dev), HPEC_NETDEV_EBUSY, "netdev close napi busy");
    TEST_ASSERT_EQ(napi_disable(&dev), HPEC_NETDEV_OK, "napi disable");
    TEST_ASSERT_EQ(netdev_close(&dev), HPEC_NETDEV_OK, "netdev close");
    TEST_ASSERT_EQ(g_link_down_calls, 1, "netdev link down");
    TEST_ASSERT_EQ(netdev_set_mac(&dev, new_mac), HPEC_NETDEV_OK, "netdev set mac");
    TEST_ASSERT_EQ(g_netdev_set_mac_calls, 1, "netdev set mac hook");
    TEST_ASSERT_EQ(netdev_set_mtu(&dev, 9000u), HPEC_NETDEV_OK, "netdev set mtu");
    TEST_ASSERT_EQ(netdev_set_mtu(&dev, 10u), HPEC_NETDEV_EINVAL, "netdev bad mtu");
    TEST_ASSERT_EQ(netdev_unregister(&dev), HPEC_NETDEV_OK, "netdev unregister");
}

/* ---- scheduler ---- */
static void test_scheduler(void)
{
    sched_param_t param;
    sched_param_t out;
    bool missed;

    g_sched_apply_calls = 0;
    g_sched_affinity_calls = 0;
    g_deadline_miss_calls = 0;
    g_online_mask = 0xFu;
    sched_init();

    memset(&param, 0, sizeof(param));
    param.policy = SCHED_NORMAL;
    param.priority = 5;
    TEST_ASSERT_EQ(sched_set_policy(100u, &param), HPEC_SCHED_EINVAL,
                   "sched normal priority");

    param.priority = 0;
    TEST_ASSERT_EQ(sched_set_policy(100u, &param), HPEC_SCHED_OK, "sched normal");
    TEST_ASSERT_EQ(g_sched_apply_calls, 1, "sched apply");

    memset(&out, 0, sizeof(out));
    TEST_ASSERT_EQ(sched_get_policy(100u, &out), HPEC_SCHED_OK, "sched get");
    TEST_ASSERT_EQ(out.policy, SCHED_NORMAL, "sched get policy");
    TEST_ASSERT_EQ(sched_get_policy(999u, &out), HPEC_SCHED_ENOENT,
                   "sched get unknown");

    memset(&param, 0, sizeof(param));
    param.policy = SCHED_FIFO;
    param.priority = 50;
    TEST_ASSERT_EQ(sched_set_policy(101u, &param), HPEC_SCHED_OK, "sched fifo");
    param.priority = 0;
    TEST_ASSERT_EQ(sched_set_policy(101u, &param), HPEC_SCHED_EINVAL,
                   "sched fifo priority");

    memset(&param, 0, sizeof(param));
    param.policy = SCHED_DEADLINE;
    param.runtime_ns = 3000u;
    param.deadline_ns = 2000u;
    param.period_ns = 5000u;
    TEST_ASSERT_EQ(sched_set_policy(102u, &param), HPEC_SCHED_EINVAL,
                   "sched deadline order");
    param.deadline_ns = 4000u;
    TEST_ASSERT_EQ(sched_set_policy(102u, &param), HPEC_SCHED_OK, "sched deadline");
    TEST_ASSERT_EQ(sched_account_deadline(102u, 3500u, &missed), HPEC_SCHED_OK,
                   "sched deadline ok status");
    TEST_ASSERT(!missed, "sched deadline ok");
    TEST_ASSERT_EQ(sched_account_deadline(102u, 4500u, &missed), HPEC_SCHED_OK,
                   "sched deadline miss status");
    TEST_ASSERT(missed, "sched deadline miss");
    TEST_ASSERT_EQ(g_deadline_miss_calls, 1, "sched miss hook");
    TEST_ASSERT_EQ(sched_deadline_misses(), 1u, "sched miss count");
    TEST_ASSERT_EQ(sched_account_deadline(100u, 1u, &missed), HPEC_SCHED_EINVAL,
                   "sched deadline non-deadline task");
    TEST_ASSERT_EQ(sched_account_deadline(102u, 1u, NULL), HPEC_SCHED_EINVAL,
                   "sched deadline null out");

    TEST_ASSERT_EQ(sched_set_affinity(100u, 0x3u), HPEC_SCHED_OK, "sched affinity");
    TEST_ASSERT_EQ(sched_get_affinity(100u), 0x3u, "sched affinity get");
    TEST_ASSERT_EQ(sched_set_affinity(100u, 0u), HPEC_SCHED_EINVAL,
                   "sched affinity zero");
    TEST_ASSERT_EQ(sched_set_affinity(100u, 0x10u), HPEC_SCHED_EINVAL,
                   "sched affinity offline");

    TEST_ASSERT_EQ(sched_isolate_cpu(2u), HPEC_SCHED_OK, "sched isolate");
    TEST_ASSERT(sched_cpu_isolated(2u), "sched isolated flag");
    TEST_ASSERT_EQ(sched_set_affinity(100u, 0x4u), HPEC_SCHED_EBUSY,
                   "sched affinity isolated");
    TEST_ASSERT_EQ(sched_isolate_cpu(0u), HPEC_SCHED_EPERM, "sched isolate boot cpu");
    TEST_ASSERT_EQ(sched_release_cpu(2u), HPEC_SCHED_OK, "sched release");
    TEST_ASSERT_EQ(sched_release_cpu(2u), HPEC_SCHED_ENOENT, "sched release again");
    TEST_ASSERT_EQ(sched_set_affinity(100u, 0x4u), HPEC_SCHED_OK,
                   "sched affinity after release");
    TEST_ASSERT_EQ(sched_isolated_mask(), 0u, "sched isolated mask");

    TEST_ASSERT_EQ(sched_priority_ceil(3u, 40), HPEC_SCHED_OK, "sched ceil");
    TEST_ASSERT_EQ(sched_get_priority_ceil(3u), 40, "sched ceil get");
    TEST_ASSERT_EQ(sched_priority_ceil(HPEC_SCHED_MAX_CEILINGS, 10),
                   HPEC_SCHED_EINVAL, "sched ceil range");

    TEST_ASSERT_EQ(sched_task_release(102u), HPEC_SCHED_OK, "sched release task");
    TEST_ASSERT_EQ(sched_get_policy(102u, &out), HPEC_SCHED_ENOENT,
                   "sched released");
}

/* ---- realtime ---- */
static void test_realtime(void)
{
    static int rt_irq_dev;
    static int plain_irq_dev;
    uint64_t timer = 0u;

    g_rt_program_calls = 0;
    g_rt_cancel_calls = 0;
    g_rt_violation_calls = 0;
    g_rt_now_ns = 1000u;
    g_rt_supported = true;
    realtime_init();

    TEST_ASSERT_EQ(preempt_get_model(), PREEMPT_NONE, "rt default model");
    TEST_ASSERT_EQ(preempt_enable_rt(), HPEC_RT_OK, "rt enable");
    TEST_ASSERT_EQ(preempt_get_model(), PREEMPT_RT, "rt model");
    TEST_ASSERT_EQ(preempt_disable_rt(), HPEC_RT_OK, "rt disable");
    TEST_ASSERT_EQ(preempt_get_model(), PREEMPT_NONE, "rt model reset");
    g_rt_supported = false;
    TEST_ASSERT_EQ(preempt_enable_rt(), HPEC_RT_ENOSYS, "rt unsupported");
    g_rt_supported = true;

    TEST_ASSERT_EQ(irq_request_threaded(50u, test_irq_handler, test_irq_thread,
                                        0u, "rt-threaded", &rt_irq_dev),
                   HPEC_IRQ_OK, "rt threaded request");

    /* 线程化开启时，分发应唤醒线程。 */
    g_thread_wakes = 0u;
    TEST_ASSERT_EQ(irq_dispatch(50u), HPEC_IRQ_OK, "rt dispatch threaded");
    TEST_ASSERT_EQ(g_thread_wakes, 1u, "rt thread woken when enabled");

    /* 关闭线程化后，分发不得唤醒线程（验证契约而非仅返回码）。 */
    TEST_ASSERT_EQ(irq_force_threaded(50u, false), HPEC_RT_OK, "rt unthread");
    g_thread_wakes = 0u;
    TEST_ASSERT_EQ(irq_dispatch(50u), HPEC_IRQ_OK, "rt dispatch unthreaded");
    TEST_ASSERT_EQ(g_thread_wakes, 0u, "rt thread NOT woken when disabled");

    /* 重新开启后恢复唤醒。 */
    TEST_ASSERT_EQ(irq_force_threaded(50u, true), HPEC_RT_OK, "rt rethread");
    g_thread_wakes = 0u;
    TEST_ASSERT_EQ(irq_dispatch(50u), HPEC_IRQ_OK, "rt dispatch rethreaded");
    TEST_ASSERT_EQ(g_thread_wakes, 1u, "rt thread woken after rethread");

    TEST_ASSERT_EQ(irq_free(50u, &rt_irq_dev), HPEC_IRQ_OK, "rt threaded free");
    TEST_ASSERT_EQ(irq_force_threaded(50u, true), HPEC_RT_ENOENT,
                   "rt missing irq");

    TEST_ASSERT_EQ(irq_request(51u, test_irq_handler, 0u, "rt-plain",
                               &plain_irq_dev),
                   HPEC_IRQ_OK, "rt plain request");
    TEST_ASSERT_EQ(irq_force_threaded(51u, true), HPEC_RT_ENOSYS,
                   "rt plain cannot thread");
    TEST_ASSERT_EQ(irq_free(51u, &plain_irq_dev), HPEC_IRQ_OK, "rt plain free");

    TEST_ASSERT_EQ(rt_isolate_cpu(1u), HPEC_RT_OK, "rt isolate");
    TEST_ASSERT_EQ(rt_unisolate_cpu(1u), HPEC_RT_OK, "rt unisolate");
    TEST_ASSERT_EQ(rt_unisolate_cpu(1u), HPEC_RT_ENOENT, "rt unisolate again");

    TEST_ASSERT_EQ(hrtimer_start(&timer, 500u), HPEC_RT_EINVAL, "rt timer past");
    TEST_ASSERT_EQ(hrtimer_start(&timer, 2000u), HPEC_RT_OK, "rt timer start");
    TEST_ASSERT(hrtimer_active(&timer), "rt timer active");
    TEST_ASSERT_EQ(hrtimer_cancel(&timer), HPEC_RT_OK, "rt timer cancel");
    TEST_ASSERT(!hrtimer_active(&timer), "rt timer inactive");
    TEST_ASSERT_EQ(hrtimer_cancel(&timer), HPEC_RT_ENOENT, "rt timer cancel again");
    TEST_ASSERT_EQ(g_rt_program_calls, 1, "rt program hook");
    TEST_ASSERT_EQ(g_rt_cancel_calls, 1, "rt cancel hook");

    TEST_ASSERT_EQ(rt_set_latency_budget(100u), HPEC_RT_OK, "rt budget");
    g_rt_now_ns = 1000u;
    latency_measure_start();
    g_rt_now_ns = 1200u;
    TEST_ASSERT_EQ(latency_measure_stop_ns(), 200u, "rt latency");
    TEST_ASSERT_EQ(rt_latency_max_ns(), 200u, "rt latency max");
    TEST_ASSERT_EQ(rt_latency_violations(), 1u, "rt latency violation");
    TEST_ASSERT_EQ(g_rt_violation_calls, 1, "rt violation hook");
    TEST_ASSERT_EQ(latency_measure_stop_ns(), 0u, "rt latency not started");
}

/* ---- debug ---- */
static int test_kprobe_pre(void *regs)
{
    (void)regs;
    g_kprobe_pre_hits++;
    return 0;
}

static int test_kprobe_post(void *regs)
{
    (void)regs;
    g_kprobe_post_hits++;
    return 0;
}

static void test_debug(void)
{
    g_dbg_len = 0u;
    g_dbg_buf[0] = '\0';
    g_ftrace_enable_calls = 0;
    g_ftrace_disable_calls = 0;
    g_ftrace_emit_calls = 0;
    g_kprobe_install_calls = 0;
    g_kprobe_remove_calls = 0;
    g_kprobe_pre_hits = 0;
    g_kprobe_post_hits = 0;
    g_dump_regs_calls = 0;
    g_capture_stack_calls = 0;
    g_oops_hook_calls = 0;
    g_kasan_checks = 0;
    debug_init();

    printk_log(3, "hpec %d", 7);
    TEST_ASSERT(strstr(g_dbg_buf, "hpec 7") != NULL, "debug printk");

    TEST_ASSERT_EQ(dynamic_debug_enable("netdev"), HPEC_DBG_OK, "dyndbg enable");
    TEST_ASSERT(dynamic_debug_enabled("netdev_xmit"), "dyndbg match");
    TEST_ASSERT(!dynamic_debug_enabled("block_submit"), "dyndbg no match");
    TEST_ASSERT_EQ(dynamic_debug_active_count(), 1u, "dyndbg count");
    TEST_ASSERT_EQ(dynamic_debug_disable("netdev"), HPEC_DBG_OK, "dyndbg disable");
    TEST_ASSERT_EQ(dynamic_debug_disable("netdev"), HPEC_DBG_ENOENT,
                   "dyndbg disable again");

    TEST_ASSERT_EQ(ftrace_function_start("hpec_fn"), HPEC_DBG_OK, "ftrace start");
    TEST_ASSERT(ftrace_active(), "ftrace active");
    TEST_ASSERT_EQ(ftrace_function_start("hpec_fn2"), HPEC_DBG_EBUSY,
                   "ftrace busy");
    ftrace_trace_printk("trace %d", 1);
    TEST_ASSERT_EQ(g_ftrace_emit_calls, 1, "ftrace emit");
    TEST_ASSERT_EQ(ftrace_function_stop(), HPEC_DBG_OK, "ftrace stop");
    TEST_ASSERT_EQ(ftrace_function_stop(), HPEC_DBG_ENOENT, "ftrace stop again");
    TEST_ASSERT_EQ(g_ftrace_enable_calls, 1, "ftrace enable hook");
    TEST_ASSERT_EQ(g_ftrace_disable_calls, 1, "ftrace disable hook");

    TEST_ASSERT_EQ(kprobe_register("hpec_probe", test_kprobe_pre,
                                   test_kprobe_post),
                   HPEC_DBG_OK, "kprobe register");
    TEST_ASSERT_EQ(kprobe_register("hpec_probe", test_kprobe_pre, NULL),
                   HPEC_DBG_EBUSY, "kprobe duplicate");
    TEST_ASSERT_EQ(kprobe_dispatch("hpec_probe", NULL, false), HPEC_DBG_OK,
                   "kprobe pre");
    TEST_ASSERT_EQ(kprobe_dispatch("hpec_probe", NULL, true), HPEC_DBG_OK,
                   "kprobe post");
    TEST_ASSERT_EQ(g_kprobe_pre_hits, 1, "kprobe pre hits");
    TEST_ASSERT_EQ(g_kprobe_post_hits, 1, "kprobe post hits");
    TEST_ASSERT_EQ(kprobe_count(), 1u, "kprobe count");
    TEST_ASSERT_EQ(kprobe_unregister("hpec_probe"), HPEC_DBG_OK,
                   "kprobe unregister");
    TEST_ASSERT_EQ(kprobe_dispatch("hpec_probe", NULL, false), HPEC_DBG_ENOENT,
                   "kprobe gone");

    TEST_ASSERT_EQ(kasan_enable(true), HPEC_DBG_OK, "kasan enable");
    TEST_ASSERT(kasan_enabled(), "kasan on");
    TEST_ASSERT_EQ(kasan_check_range(0x1000u, 16u), HPEC_DBG_OK, "kasan range");
    TEST_ASSERT_EQ(g_kasan_checks, 1, "kasan hook");
    TEST_ASSERT_EQ(kasan_check_range(0u, 16u), HPEC_DBG_EINVAL, "kasan null");
    TEST_ASSERT_EQ(kasan_enable(false), HPEC_DBG_OK, "kasan disable");

    panic_dump_registers();
    panic_dump_registers();
    TEST_ASSERT_EQ(g_dump_regs_calls, 1, "panic dump once");
    panic_store_stack();
    TEST_ASSERT_EQ(g_capture_stack_calls, 1, "panic stack");

    kernel_oops_report(0x1234u, 0x5678u);
    TEST_ASSERT_EQ(kernel_oops_count(), 1u, "oops count");
    TEST_ASSERT_EQ(g_oops_hook_calls, 1, "oops hook");
}

/* ---- security ---- */
static int test_lsm_allow(void *subject, void *object, uint32_t op)
{
    (void)subject;
    (void)object;
    (void)op;
    return 0;
}

static int test_lsm_deny(void *subject, void *object, uint32_t op)
{
    (void)subject;
    (void)object;
    (void)op;
    return -1;
}

/* 判定接口包装：把 status + bool 输出转换为原测试使用的 1/0 语义。 */
static int test_cap_check(uint32_t pid, capability_mask_t cap)
{
    bool allowed = false;

    if (security_check_capability(pid, cap, &allowed) != HPEC_SEC_OK) {
        return -1;
    }
    return allowed ? 1 : 0;
}

static int test_lsm_check(void *subject, void *object, uint32_t op)
{
    bool allowed = false;

    if (lsm_check(subject, object, op, &allowed) != HPEC_SEC_OK) {
        return -1;
    }
    return allowed ? 1 : 0;
}

static int test_seccomp_check(uint32_t pid, uint32_t nr)
{
    bool allowed = false;

    if (seccomp_check_syscall(pid, nr, &allowed) != HPEC_SEC_OK) {
        return -1;
    }
    return allowed ? 1 : 0;
}

static void test_security(void)
{
    static const uint32_t allowed[] = { 1u, 3u, 5u };
    static const uint32_t unsorted[] = { 3u, 1u };
    bool allowed_out;

    g_aslr_calls = 0;
    g_nx_calls = 0;
    g_sec_audit_calls = 0;
    security_init();

    /* 判定接口契约：错误码与判定结果分离，非法参数返回错误码而非"拒绝"。 */
    TEST_ASSERT_EQ(security_check_capability(1000u, 1ull << HPEC_CAP_NET_RAW,
                                             NULL), HPEC_SEC_EINVAL,
                   "cap null out");
    allowed_out = true;
    TEST_ASSERT_EQ(security_check_capability(1000u, 1ull << 40, &allowed_out),
                   HPEC_SEC_EINVAL, "cap invalid status");
    TEST_ASSERT(!allowed_out, "cap invalid default deny");
    allowed_out = true;
    TEST_ASSERT_EQ(lsm_check(NULL, NULL, 0u, &allowed_out), HPEC_SEC_EINVAL,
                   "lsm invalid op status");
    TEST_ASSERT(!allowed_out, "lsm invalid default deny");
    TEST_ASSERT_EQ(seccomp_check_syscall(2000u, 3u, NULL), HPEC_SEC_EINVAL,
                   "seccomp null out");

    TEST_ASSERT_EQ(test_cap_check(1000u, 1ull << HPEC_CAP_NET_RAW), 0,
                   "cap denied");
    TEST_ASSERT_EQ(security_set_capability(1000u, 1ull << HPEC_CAP_NET_RAW),
                   HPEC_SEC_OK, "cap set");
    TEST_ASSERT_EQ(test_cap_check(1000u, 1ull << HPEC_CAP_NET_RAW), 1,
                   "cap allowed");
    TEST_ASSERT_EQ(test_cap_check(1000u, 1ull << HPEC_CAP_SYS_ADMIN), 0,
                   "cap other denied");
    TEST_ASSERT_EQ(security_set_capability(1000u, 1ull << 40), HPEC_SEC_EINVAL,
                   "cap undefined bit");
    TEST_ASSERT_EQ(security_get_capability(1000u),
                   1ull << HPEC_CAP_NET_RAW, "cap get");
    TEST_ASSERT_EQ(security_drop_capability(1000u, 1ull << HPEC_CAP_NET_RAW),
                   HPEC_SEC_OK, "cap drop");
    TEST_ASSERT_EQ(security_get_capability(1000u), 0u, "cap dropped");

    TEST_ASSERT_EQ(lsm_register_hook("test-allow", HPEC_LSM_OP_FILE_OPEN,
                                     test_lsm_allow), HPEC_SEC_OK, "lsm register");
    TEST_ASSERT_EQ(lsm_register_hook("test-allow", HPEC_LSM_OP_FILE_OPEN,
                                     test_lsm_allow), HPEC_SEC_EBUSY,
                   "lsm duplicate");
    TEST_ASSERT_EQ(lsm_register_hook("test-bad", 0u, test_lsm_allow),
                   HPEC_SEC_EINVAL, "lsm bad op");
    TEST_ASSERT_EQ(test_lsm_check(NULL, NULL, HPEC_LSM_OP_FILE_WRITE), 1,
                   "lsm permissive");
    TEST_ASSERT_EQ(lsm_enforce("hpec-policy"), HPEC_SEC_OK, "lsm enforce");
    TEST_ASSERT(lsm_enforcing(), "lsm enforcing");
    TEST_ASSERT_EQ(test_lsm_check(NULL, NULL, HPEC_LSM_OP_FILE_OPEN), 1, "lsm allow");
    TEST_ASSERT_EQ(test_lsm_check(NULL, NULL, HPEC_LSM_OP_FILE_WRITE), 0,
                   "lsm fail closed");
    TEST_ASSERT_EQ(lsm_register_hook("test-deny", HPEC_LSM_OP_FILE_WRITE,
                                     test_lsm_deny), HPEC_SEC_OK,
                   "lsm deny register");
    TEST_ASSERT_EQ(test_lsm_check(NULL, NULL, HPEC_LSM_OP_FILE_WRITE), 0, "lsm denied");
    TEST_ASSERT_EQ(lsm_disable(), HPEC_SEC_OK, "lsm disable");
    TEST_ASSERT_EQ(test_lsm_check(NULL, NULL, HPEC_LSM_OP_FILE_WRITE), 1,
                   "lsm disabled allow");
    TEST_ASSERT_EQ(lsm_unregister_hook("test-allow", HPEC_LSM_OP_FILE_OPEN),
                   HPEC_SEC_OK, "lsm unregister");
    TEST_ASSERT_EQ(lsm_unregister_hook("test-deny", HPEC_LSM_OP_FILE_WRITE),
                   HPEC_SEC_OK, "lsm unregister deny");

    TEST_ASSERT_EQ(seccomp_install_filter(2000u, allowed, 3u), HPEC_SEC_OK,
                   "seccomp install");
    TEST_ASSERT_EQ(test_seccomp_check(2000u, 3u), 1, "seccomp allow");
    TEST_ASSERT_EQ(test_seccomp_check(2000u, 4u), 0, "seccomp deny");
    TEST_ASSERT_EQ(test_seccomp_check(3000u, 4u), 1, "seccomp no filter");
    TEST_ASSERT_EQ(seccomp_install_filter(2001u, unsorted, 2u), HPEC_SEC_EINVAL,
                   "seccomp unsorted");
    TEST_ASSERT_EQ(seccomp_remove_filter(2000u), HPEC_SEC_OK, "seccomp remove");

    TEST_ASSERT_EQ(security_set_aslr(true), HPEC_SEC_OK, "aslr on");
    TEST_ASSERT(security_aslr_enabled(), "aslr flag");
    TEST_ASSERT_EQ(g_aslr_calls, 1, "aslr hook");
    TEST_ASSERT_EQ(security_set_nx(0x2000u, true), HPEC_SEC_OK, "nx on");
    TEST_ASSERT_EQ(security_nx_regions(), 1u, "nx count");
    TEST_ASSERT_EQ(security_set_nx(0x2001u, true), HPEC_SEC_EINVAL, "nx unaligned");
    TEST_ASSERT_EQ(g_nx_calls, 1, "nx hook");
    TEST_ASSERT(security_audit_count() > 0u, "audit recorded");
    TEST_ASSERT(g_sec_audit_calls > 0, "audit hook");
}

/* ---- kernel-arch ---- */
static int test_module_init(void)
{
    g_mod_init_calls++;
    return g_mod_init_fail != 0 ? HPEC_KERN_EPERM : HPEC_KERN_OK;
}

static void test_module_exit(void)
{
    g_mod_exit_calls++;
}

static int test_syscall_handler(uintptr_t a0, uintptr_t a1, uintptr_t a2,
                                uintptr_t a3)
{
    (void)a1;
    (void)a2;
    (void)a3;
    return (int)a0 + 1;
}

KERNEL_MODULE_INIT(declmod, test_module_init, test_module_exit);

static void test_kernel_arch(void)
{
    hpec_module_state_t state = HPEC_MODULE_STOPPED;

    g_mod_init_calls = 0;
    g_mod_exit_calls = 0;
    g_mod_init_fail = 0;
    kernel_init();

    TEST_ASSERT_EQ(kernel_module_register("mod-a", test_module_init,
                                          test_module_exit), HPEC_KERN_OK,
                   "module register");
    TEST_ASSERT_EQ(kernel_module_register("mod-a", test_module_init, NULL),
                   HPEC_KERN_EBUSY, "module duplicate");
    TEST_ASSERT_EQ(kernel_module_state("mod-a", &state), HPEC_KERN_OK,
                   "module state");
    TEST_ASSERT_EQ(state, HPEC_MODULE_REGISTERED, "module registered");
    TEST_ASSERT_EQ(kernel_modules_start(), HPEC_KERN_OK, "module start");
    TEST_ASSERT_EQ(g_mod_init_calls, 1, "module init");
    TEST_ASSERT_EQ(kernel_module_unregister("mod-a"), HPEC_KERN_EBUSY,
                   "module unregister running");
    TEST_ASSERT_EQ(kernel_modules_stop(), HPEC_KERN_OK, "module stop");
    TEST_ASSERT_EQ(g_mod_exit_calls, 1, "module exit");
    TEST_ASSERT_EQ(kernel_module_unregister("mod-a"), HPEC_KERN_OK,
                   "module unregister");

    g_mod_init_fail = 1;
    TEST_ASSERT_EQ(kernel_module_register("mod-b", test_module_init, NULL),
                   HPEC_KERN_OK, "module b register");
    TEST_ASSERT_EQ(kernel_modules_start(), HPEC_KERN_EPERM, "module b start fails");
    TEST_ASSERT(kernel_last_failed_module() != NULL, "module failed name");
    TEST_ASSERT(strcmp(kernel_last_failed_module(), "mod-b") == 0,
                "module failed name value");
    g_mod_init_fail = 0;

    TEST_ASSERT_EQ(hpec_module_register_declmod(), HPEC_KERN_OK,
                   "decl module register");
    TEST_ASSERT_EQ(kernel_module_unregister("declmod"), HPEC_KERN_OK,
                   "decl module unregister");
    TEST_ASSERT_EQ(kernel_module_unregister("mod-b"), HPEC_KERN_OK,
                   "module b unregister");

    TEST_ASSERT_EQ(kernel_export_symbol("sym_a", 0x1234u), HPEC_KERN_OK,
                   "symbol export");
    TEST_ASSERT_EQ(kernel_symbol_lookup("sym_a"), 0x1234u, "symbol lookup");
    TEST_ASSERT_EQ(kernel_export_symbol("sym_a", 0x1234u), HPEC_KERN_OK,
                   "symbol re-export");
    TEST_ASSERT_EQ(kernel_export_symbol("sym_a", 0x9999u), HPEC_KERN_EBUSY,
                   "symbol conflict");
    TEST_ASSERT_EQ(kernel_symbol_lookup("sym_missing"), 0u, "symbol missing");
    TEST_ASSERT_EQ(KERNEL_EXPORT_SYMBOL(kernel_version), HPEC_KERN_OK,
                   "symbol macro");
    TEST_ASSERT(kernel_symbol_lookup("kernel_version") != 0u,
                "symbol macro lookup");

    TEST_ASSERT_EQ(kernel_syscall_register(7u, test_syscall_handler), HPEC_KERN_OK,
                   "syscall register");
    TEST_ASSERT_EQ(kernel_syscall_register(7u, test_syscall_handler),
                   HPEC_KERN_EBUSY, "syscall duplicate");
    TEST_ASSERT_EQ(kernel_syscall_invoke(7u, 41u, 0u, 0u, 0u), 42,
                   "syscall invoke");
    TEST_ASSERT_EQ(kernel_syscall_invoke(8u, 0u, 0u, 0u, 0u), HPEC_KERN_ENOSYS,
                   "syscall missing");
    TEST_ASSERT_EQ(kernel_syscall_unregister(7u), HPEC_KERN_OK,
                   "syscall unregister");
    TEST_ASSERT_EQ(kernel_syscall_invoke(7u, 0u, 0u, 0u, 0u), HPEC_KERN_ENOSYS,
                   "syscall removed");

    TEST_ASSERT(strcmp(kernel_version(), "hpec-0.1.0") == 0, "kernel version");
    TEST_ASSERT_EQ(kernel_api_version(), 1u, "kernel api version");
}

static void test_no_fatal(void)
{
    TEST_ASSERT_EQ(g_fatal_count, 0u, "no fatal");
    TEST_ASSERT(g_irq_saves > 0u, "irqsave used");
    TEST_ASSERT_EQ(g_irq_restores, g_irq_saves, "irqrestore paired");
}

int main(void)
{
    reset_counters();
    irq_init();
    workqueue_init();
    mm_init(NULL, HPEC_MM_DEFAULT_PAGES);
    dma_init();
    device_model_init();
    platform_driver_init();
    cdev_init();
    block_init();
    netdev_init();
    sched_init();
    realtime_init();
    debug_init();
    security_init();
    kernel_init();

    TEST_RUN("irq_registration", test_irq_registration_and_dispatch);
    TEST_RUN("irq_storm", test_irq_storm);
    TEST_RUN("softirq_tasklet", test_softirq_and_tasklet);
    TEST_RUN("workqueue_system", test_workqueue_system_and_delayed);
    TEST_RUN("workqueue_dedicated", test_workqueue_dedicated_and_cancel);
    TEST_RUN("irq_workqueue_kthread", test_irq_to_workqueue_and_kthread);
    TEST_RUN("mm_buddy_slab", test_mm_buddy_and_slab);
    TEST_RUN("dma_coherent_streaming", test_dma_coherent_and_streaming);
    TEST_RUN("device_model", test_device_model);
    TEST_RUN("platform_driver", test_platform_driver);
    TEST_RUN("char_device", test_char_device);
    TEST_RUN("block_device", test_block_device);
    TEST_RUN("net_device", test_net_device);
    TEST_RUN("scheduler", test_scheduler);
    TEST_RUN("realtime", test_realtime);
    TEST_RUN("debug", test_debug);
    TEST_RUN("security", test_security);
    TEST_RUN("kernel_arch", test_kernel_arch);
    TEST_RUN("no_fatal", test_no_fatal);

    TEST_SUMMARY();
    return th_fail == 0 ? 0 : 1;
}
