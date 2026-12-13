/*
 * hpec_status —— 项目统一状态码（C ABI）
 * 职责: 为所有内核/驱动/基础模块提供唯一的错误码定义与语义。
 *
 * 设计约束：
 * 1. 0 表示成功，负值表示失败，正值保留给业务计数/判定结果（不得与状态码混用）。
 * 2. 各模块旧状态码统一别名到本枚举，符号名保持不变，数值语义全局一致。
 * 3. 判定类接口返回状态码，结果通过 bool *out 输出，禁止用 0/1 表达双重语义。
 */
#ifndef HPEC_STATUS_H
#define HPEC_STATUS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HPEC_OK = 0,
    HPEC_EINVAL = -1,       /* 参数无效 */
    HPEC_ENOMEM = -2,       /* 内存不足 */
    HPEC_ENOENT = -3,       /* 对象不存在 */
    HPEC_EBUSY = -4,        /* 资源忙/被占用 */
    HPEC_EIO = -5,          /* 底层 I/O 失败 */
    HPEC_ENOSYS = -6,       /* 平台未实现该能力 */
    HPEC_EOVERFLOW = -7,    /* 溢出 */
    HPEC_EAGAIN = -8,       /* 暂时不可用，可重试 */
    HPEC_ESTATE = -9,       /* 对象状态不满足操作前提 */
    HPEC_EPERM = -10,       /* 权限不足 */
    HPEC_EACCES = -11,      /* 访问被拒绝 */
    HPEC_ETIMEDOUT = -12,   /* 超时 */
    HPEC_ENOSPC = -13,      /* 空间不足 */
    HPEC_EMSGSIZE = -14,    /* 消息过长 */
    HPEC_EFULL = -15,       /* 队列/缓冲区已满 */
    HPEC_EDOWN = -16,       /* 设备未就绪/链路断开 */
    HPEC_ERANGE = -17,      /* 数值越界 */
    HPEC_EFAULT = -18,      /* 内部故障 */
    HPEC_EFATAL = -19,      /* 不可恢复错误 */
    HPEC_EQUOTA = -20,      /* 配额超限 */
    HPEC_ECAPACITY = -21,   /* 容量不足 */
    HPEC_ERECLAIM = -22,    /* 回收失败 */
    HPEC_ETOKEN = -23,      /* 令牌/凭证错误 */
    HPEC_EUNSUP = -24       /* 特性未支持（区别于平台未实现） */
} hpec_status_t;

static inline const char *hpec_status_strerror(hpec_status_t status)
{
    switch (status) {
    case HPEC_OK:        return "ok";
    case HPEC_EINVAL:    return "invalid argument";
    case HPEC_ENOMEM:    return "out of memory";
    case HPEC_ENOENT:    return "not found";
    case HPEC_EBUSY:     return "busy";
    case HPEC_EIO:       return "i/o error";
    case HPEC_ENOSYS:    return "not supported";
    case HPEC_EOVERFLOW: return "overflow";
    case HPEC_EAGAIN:    return "try again";
    case HPEC_ESTATE:    return "invalid state";
    case HPEC_EPERM:     return "operation not permitted";
    case HPEC_EACCES:    return "access denied";
    case HPEC_ETIMEDOUT: return "timeout";
    case HPEC_ENOSPC:    return "no space";
    case HPEC_EMSGSIZE:  return "message too large";
    case HPEC_EFULL:     return "full";
    case HPEC_EDOWN:     return "device down";
    case HPEC_ERANGE:    return "out of range";
    case HPEC_EFAULT:    return "internal fault";
    case HPEC_EFATAL:    return "fatal error";
    case HPEC_EQUOTA:    return "quota exceeded";
    case HPEC_ECAPACITY: return "capacity exceeded";
    case HPEC_ERECLAIM:  return "reclaim failed";
    case HPEC_ETOKEN:    return "token error";
    case HPEC_EUNSUP:    return "feature unsupported";
    default:             return "unknown status";
    }
}

#ifdef __cplusplus
}
#endif

#endif /* HPEC_STATUS_H */
