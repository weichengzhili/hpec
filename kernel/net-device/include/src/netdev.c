/*
 * netdev.c —— 网络设备实现
 * 职责: 静态设备表、open/close 状态机、NAPI 调度、收发路径、统计。
 */

#include "netdev.h"
#include "lock.h"

#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define HPEC_NETDEV_WEAK __attribute__((weak))
#else
#define HPEC_NETDEV_WEAK
#endif

#define HPEC_NETDEV_DEFAULT_MTU 1500u

static net_device_t *g_netdevs[HPEC_NETDEV_MAX];
static spinlock_t g_netdev_lock;
static bool g_netdev_inited;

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

static bool mac_valid(const uint8_t *mac)
{
    uint32_t i;
    bool non_zero = false;

    if (mac == NULL) {
        return false;
    }
    /* 组播/广播地址不能作为设备源地址 */
    if ((mac[0] & 0x01u) != 0u) {
        return false;
    }
    for (i = 0u; i < 6u; i++) {
        if (mac[i] != 0u) {
            non_zero = true;
        }
    }
    return non_zero;
}

HPEC_NETDEV_WEAK int hpec_netif_deliver(net_device_t *dev, const void *data,
                                        size_t len)
{
    (void)dev;
    (void)data;
    (void)len;
    return HPEC_NETDEV_ENOSYS;
}

HPEC_NETDEV_WEAK void hpec_netif_tx_wake(net_device_t *dev)
{
    (void)dev;
}

HPEC_NETDEV_WEAK void hpec_netdev_link_notify(net_device_t *dev, bool up)
{
    (void)dev;
    (void)up;
}

HPEC_NETDEV_WEAK void hpec_netdev_fatal(const char *reason)
{
    (void)reason;
#if defined(__GNUC__) || defined(__clang__)
    __builtin_trap();
#else
    for (;;) {
    }
#endif
}

void netdev_init(void)
{
    uint32_t i;

    if (g_netdev_inited) {
        return;
    }
    spin_lock_init(&g_netdev_lock);
    for (i = 0u; i < HPEC_NETDEV_MAX; i++) {
        g_netdevs[i] = NULL;
    }
    g_netdev_inited = true;
}

static net_device_t *netdev_lookup_by_name_locked(const char *name)
{
    uint32_t i;

    if (name == NULL) {
        return NULL;
    }
    for (i = 0u; i < HPEC_NETDEV_MAX; i++) {
        if (g_netdevs[i] != NULL && str_equal(g_netdevs[i]->name, name)) {
            return g_netdevs[i];
        }
    }
    return NULL;
}

static bool netdev_is_registered_locked(const net_device_t *dev)
{
    uint32_t i;

    for (i = 0u; i < HPEC_NETDEV_MAX; i++) {
        if (g_netdevs[i] == dev) {
            return true;
        }
    }
    return false;
}

int netdev_register(net_device_t *dev, const netdev_ops_t *ops)
{
    uint64_t flags;
    uint32_t i;
    uint32_t slot = HPEC_NETDEV_MAX;

    if (dev == NULL || ops == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    if (dev->name == NULL || dev->name[0] == '\0') {
        return HPEC_NETDEV_EINVAL;
    }
    if (ops->open == NULL || ops->stop == NULL || ops->xmit == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    if (!mac_valid(dev->mac)) {
        return HPEC_NETDEV_EINVAL;
    }
    if ((dev->features & ~HPEC_NETDEV_F_ALL) != 0u) {
        return HPEC_NETDEV_EINVAL;
    }
    if (dev->mtu == 0u) {
        dev->mtu = HPEC_NETDEV_DEFAULT_MTU;
    } else if (dev->mtu < HPEC_NETDEV_MTU_MIN || dev->mtu > HPEC_NETDEV_MTU_MAX) {
        return HPEC_NETDEV_EINVAL;
    }

    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (netdev_is_registered_locked(dev) || netdev_lookup_by_name_locked(dev->name) != NULL) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EBUSY;
    }
    for (i = 0u; i < HPEC_NETDEV_MAX; i++) {
        if (g_netdevs[i] == NULL) {
            slot = i;
            break;
        }
    }
    if (slot == HPEC_NETDEV_MAX) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOMEM;
    }

    dev->ops = ops;
    dev->napi_poll = NULL;
    dev->registered = true;
    dev->up = false;
    dev->opening = false;
    dev->napi_enabled = false;
    dev->napi_scheduled = false;
    dev->tx_stopped = false;
    dev->rx_packets = 0u;
    dev->rx_bytes = 0u;
    dev->rx_dropped = 0u;
    dev->tx_packets = 0u;
    dev->tx_bytes = 0u;
    dev->tx_dropped = 0u;
    dev->tx_errors = 0u;
    g_netdevs[slot] = dev;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return HPEC_NETDEV_OK;
}

int netdev_unregister(net_device_t *dev)
{
    uint64_t flags;
    uint32_t i;

    if (dev == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    for (i = 0u; i < HPEC_NETDEV_MAX; i++) {
        if (g_netdevs[i] != dev) {
            continue;
        }
        if (dev->up || dev->opening || dev->napi_enabled) {
            spin_unlock_irqrestore(&g_netdev_lock, flags);
            return HPEC_NETDEV_EBUSY;
        }
        g_netdevs[i] = NULL;
        dev->registered = false;
        dev->ops = NULL;
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_OK;
    }
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return HPEC_NETDEV_ENOENT;
}

int netdev_open(net_device_t *dev)
{
    uint64_t flags;
    int ret;

    if (dev == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (dev->up || dev->opening) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EBUSY;
    }
    dev->opening = true;
    spin_unlock_irqrestore(&g_netdev_lock, flags);

    ret = dev->ops->open(dev);

    spin_lock_irqsave(&g_netdev_lock, &flags);
    dev->opening = false;
    if (ret == HPEC_NETDEV_OK) {
        dev->up = true;
        dev->tx_stopped = false;
    }
    spin_unlock_irqrestore(&g_netdev_lock, flags);

    if (ret != HPEC_NETDEV_OK) {
        return ret;
    }
    hpec_netdev_link_notify(dev, true);
    return HPEC_NETDEV_OK;
}

int netdev_close(net_device_t *dev)
{
    uint64_t flags;
    int ret;

    if (dev == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (!dev->up) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EDOWN;
    }
    if (dev->napi_enabled) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EBUSY;
    }
    /* 先置 down，阻断新的发送，再调用驱动 stop。 */
    dev->up = false;
    spin_unlock_irqrestore(&g_netdev_lock, flags);

    ret = dev->ops->stop(dev);

    spin_lock_irqsave(&g_netdev_lock, &flags);
    dev->tx_stopped = false;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    if (ret == HPEC_NETDEV_OK) {
        hpec_netdev_link_notify(dev, false);
    }
    return ret;
}

int netdev_xmit(net_device_t *dev, const void *skb, size_t len)
{
    uint64_t flags;
    size_t max_len;
    int ret;

    if (dev == NULL || skb == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (!dev->up) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EDOWN;
    }
    max_len = (size_t)dev->mtu + HPEC_NETDEV_HDR_LEN + 4u;
    if (len < HPEC_NETDEV_HDR_LEN || len > max_len) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EMSGSIZE;
    }
    if (dev->tx_stopped) {
        dev->tx_dropped++;
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EAGAIN;
    }
    spin_unlock_irqrestore(&g_netdev_lock, flags);

    ret = dev->ops->xmit(dev, skb, len);

    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (ret != HPEC_NETDEV_OK) {
        dev->tx_errors++;
    } else {
        dev->tx_packets++;
        dev->tx_bytes += (uint64_t)len;
    }
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return ret == HPEC_NETDEV_OK ? HPEC_NETDEV_OK : HPEC_NETDEV_EIO;
}

int netif_receive(net_device_t *dev, const void *data, size_t len)
{
    uint64_t flags;
    bool up;
    int ret;

    if (dev == NULL || data == NULL || len == 0u) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    up = dev->up;
    if (!up) {
        dev->rx_dropped++;
    } else if (len > (size_t)HPEC_NETDEV_MAX_FRAME) {
        dev->rx_dropped++;
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EMSGSIZE;
    } else {
        /* 通过校验，计数在交付成功后更新 */
    }
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    if (!up) {
        return HPEC_NETDEV_EDOWN;
    }

    ret = hpec_netif_deliver(dev, data, len);

    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (ret != HPEC_NETDEV_OK) {
        dev->rx_dropped++;
    } else {
        dev->rx_packets++;
        dev->rx_bytes += (uint64_t)len;
    }
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return ret;
}

void netif_stop_queue(net_device_t *dev)
{
    uint64_t flags;

    if (dev == NULL) {
        return;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    dev->tx_stopped = true;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
}

void netif_wake_queue(net_device_t *dev)
{
    uint64_t flags;
    bool was_stopped;

    if (dev == NULL) {
        return;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    was_stopped = dev->tx_stopped;
    dev->tx_stopped = false;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    if (was_stopped) {
        hpec_netif_tx_wake(dev);
    }
}

int netdev_set_mac(net_device_t *dev, const uint8_t *mac)
{
    uint64_t flags;
    const netdev_ops_t *ops;
    int ret = HPEC_NETDEV_OK;

    if (dev == NULL || !mac_valid(mac)) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (dev->up) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EBUSY;
    }
    ops = dev->ops;
    /* 锁内提交新 MAC；驱动回调在锁外执行。 */
    memcpy(dev->mac, mac, sizeof(dev->mac));
    spin_unlock_irqrestore(&g_netdev_lock, flags);

    if (ops != NULL && ops->set_mac != NULL) {
        ret = ops->set_mac(dev, mac);
        if (ret != HPEC_NETDEV_OK) {
            return ret;
        }
    }
    return HPEC_NETDEV_OK;
}

int netdev_set_mtu(net_device_t *dev, uint32_t mtu)
{
    uint64_t flags;

    if (dev == NULL || mtu < HPEC_NETDEV_MTU_MIN || mtu > HPEC_NETDEV_MTU_MAX) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (dev->up) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EBUSY;
    }
    dev->mtu = mtu;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return HPEC_NETDEV_OK;
}

int napi_enable(net_device_t *dev, napi_poll_fn_t poll)
{
    uint64_t flags;

    if (dev == NULL || poll == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (!dev->up) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EDOWN;
    }
    if (dev->napi_enabled) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EBUSY;
    }
    dev->napi_poll = poll;
    dev->napi_enabled = true;
    dev->napi_scheduled = false;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return HPEC_NETDEV_OK;
}

int napi_disable(net_device_t *dev)
{
    uint64_t flags;

    if (dev == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (!dev->napi_enabled) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (dev->napi_scheduled) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EBUSY;
    }
    dev->napi_enabled = false;
    dev->napi_poll = NULL;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return HPEC_NETDEV_OK;
}

int napi_schedule(net_device_t *dev)
{
    uint64_t flags;

    if (dev == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (!dev->napi_enabled) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EDOWN;
    }
    dev->napi_scheduled = true;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return HPEC_NETDEV_OK;
}

int napi_complete(net_device_t *dev)
{
    uint64_t flags;

    if (dev == NULL) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (!dev->napi_enabled) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EDOWN;
    }
    if (!dev->napi_scheduled) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EINVAL;
    }
    dev->napi_scheduled = false;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return HPEC_NETDEV_OK;
}

int napi_run(net_device_t *dev, int budget)
{
    uint64_t flags;
    napi_poll_fn_t poll;
    bool scheduled;
    int work;

    if (dev == NULL || budget <= 0 || budget > (int)HPEC_NETDEV_MAX_BUDGET) {
        return HPEC_NETDEV_EINVAL;
    }
    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (!netdev_is_registered_locked(dev)) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_ENOENT;
    }
    if (!dev->napi_enabled || dev->napi_poll == NULL) {
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EDOWN;
    }
    scheduled = dev->napi_scheduled;
    poll = dev->napi_poll;
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    if (!scheduled) {
        return 0;
    }

    work = poll(dev, budget);

    spin_lock_irqsave(&g_netdev_lock, &flags);
    if (work < 0 || work > budget) {
        dev->napi_scheduled = false;
        spin_unlock_irqrestore(&g_netdev_lock, flags);
        return HPEC_NETDEV_EIO;
    }
    if (work < budget) {
        dev->napi_scheduled = false;
    }
    spin_unlock_irqrestore(&g_netdev_lock, flags);
    return work;
}

uint64_t netdev_rx_packets(const net_device_t *dev)
{
    return dev != NULL ? dev->rx_packets : 0u;
}

uint64_t netdev_tx_packets(const net_device_t *dev)
{
    return dev != NULL ? dev->tx_packets : 0u;
}

uint64_t netdev_rx_dropped(const net_device_t *dev)
{
    return dev != NULL ? dev->rx_dropped : 0u;
}

uint64_t netdev_tx_dropped(const net_device_t *dev)
{
    return dev != NULL ? dev->tx_dropped : 0u;
}

uint64_t netdev_tx_errors(const net_device_t *dev)
{
    return dev != NULL ? dev->tx_errors : 0u;
}
