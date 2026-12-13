/*
 * net-device —— 网络设备驱动接口
 * 对应文档: ../网络设备驱动.md
 * 职责: net_device 注册/开关、NAPI 轮询收包、发包、收包上交、统计。
 *
 * 设计约束：
 * 1. 设备表为静态池；注册/注销与 open/close 状态机严格校验。
 * 2. MAC 必须是合法单播地址；MTU 与帧长必须落在协议允许范围。
 * 3. NAPI 必须显式 enable/disable，未完成轮询时禁止 disable。
 * 4. 收包上交通过平台钩子实现，未安装钩子显式返回 ENOSYS，不静默丢包。
 */
#ifndef KERNEL_NETDEV_H
#define KERNEL_NETDEV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_netdev_status_t;
#define HPEC_NETDEV_OK HPEC_OK
#define HPEC_NETDEV_EINVAL HPEC_EINVAL
#define HPEC_NETDEV_ENOMEM HPEC_ENOMEM
#define HPEC_NETDEV_ENOENT HPEC_ENOENT
#define HPEC_NETDEV_EBUSY HPEC_EBUSY
#define HPEC_NETDEV_EDOWN HPEC_EDOWN
#define HPEC_NETDEV_EMSGSIZE HPEC_EMSGSIZE
#define HPEC_NETDEV_ENOSYS HPEC_ENOSYS
#define HPEC_NETDEV_EAGAIN HPEC_EAGAIN
#define HPEC_NETDEV_EIO HPEC_EIO

/* ---- 规模与协议常量 ---- */
#define HPEC_NETDEV_MAX 16u
#define HPEC_NETDEV_MTU_MIN 68u
#define HPEC_NETDEV_MTU_MAX 9000u
#define HPEC_NETDEV_HDR_LEN 14u
#define HPEC_NETDEV_MAX_BUDGET 256u
#define HPEC_NETDEV_MAX_FRAME (HPEC_NETDEV_MTU_MAX + HPEC_NETDEV_HDR_LEN + 4u)

/* ---- 硬件卸载能力位 ---- */
#define HPEC_NETDEV_F_CSUM 1u
#define HPEC_NETDEV_F_TSO 2u
#define HPEC_NETDEV_F_SG 4u
#define HPEC_NETDEV_F_VLAN 8u
#define HPEC_NETDEV_F_ALL 15u

typedef struct net_device net_device_t;

/* NAPI 轮询：返回本次处理包数，< 0 表示错误。 */
typedef int (*napi_poll_fn_t)(net_device_t *dev, int budget);

/* ---- 网络设备操作 ---- */
typedef struct netdev_ops {
    int (*open)(net_device_t *dev);
    int (*stop)(net_device_t *dev);
    int (*xmit)(net_device_t *dev, const void *skb, size_t len);
    int (*set_mac)(net_device_t *dev, const uint8_t *mac);
} netdev_ops_t;

struct net_device {
    /* 驱动填写 */
    const char *name;       /* 生命周期必须覆盖注册期 */
    uint8_t mac[6];
    uint32_t mtu;           /* 0 表示使用默认 1500 */
    uint32_t features;      /* HPEC_NETDEV_F_* 位图 */
    void *priv;

    /* 核心层维护 */
    const netdev_ops_t *ops;
    napi_poll_fn_t napi_poll;
    bool registered;
    bool up;
    bool opening;
    bool napi_enabled;
    bool napi_scheduled;
    bool tx_stopped;
    uint64_t rx_packets;
    uint64_t rx_bytes;
    uint64_t rx_dropped;
    uint64_t tx_packets;
    uint64_t tx_bytes;
    uint64_t tx_dropped;
    uint64_t tx_errors;
};

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
int hpec_netif_deliver(net_device_t *dev, const void *data, size_t len);
void hpec_netif_tx_wake(net_device_t *dev);
void hpec_netdev_link_notify(net_device_t *dev, bool up);
void hpec_netdev_fatal(const char *reason);

/* ---- 生命周期 ---- */
void netdev_init(void);

/* ---- 注册/注销 ---- */
int netdev_register(net_device_t *dev, const netdev_ops_t *ops);
int netdev_unregister(net_device_t *dev);

/* ---- 设备开关 ---- */
int netdev_open(net_device_t *dev);
int netdev_close(net_device_t *dev);

/* ---- 数据通路 ---- */
int netdev_xmit(net_device_t *dev, const void *skb, size_t len);
int netif_receive(net_device_t *dev, const void *data, size_t len);
void netif_stop_queue(net_device_t *dev);
void netif_wake_queue(net_device_t *dev);

/* ---- 配置 ---- */
int netdev_set_mac(net_device_t *dev, const uint8_t *mac);
int netdev_set_mtu(net_device_t *dev, uint32_t mtu);

/* ---- NAPI ---- */
int napi_enable(net_device_t *dev, napi_poll_fn_t poll);
int napi_disable(net_device_t *dev);
int napi_schedule(net_device_t *dev);
int napi_complete(net_device_t *dev);
int napi_run(net_device_t *dev, int budget);

/* ---- 统计（无锁快照） ---- */
uint64_t netdev_rx_packets(const net_device_t *dev);
uint64_t netdev_tx_packets(const net_device_t *dev);
uint64_t netdev_rx_dropped(const net_device_t *dev);
uint64_t netdev_tx_dropped(const net_device_t *dev);
uint64_t netdev_tx_errors(const net_device_t *dev);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_NETDEV_H */
