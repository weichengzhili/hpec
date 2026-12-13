/*
 * misra —— MISRA-C 与功能安全编码接口
 * 对应文档: ../01-c/c-07-MISRA-C与功能安全编码.md
 * 职责: 功能安全相关的类型约束、防御宏、安全返回码。
 */
#ifndef MISRA_SAFETY_H
#define MISRA_SAFETY_H

#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 规范名带 hpec_ 前缀；旧短名保留为兼容别名，避免与外部 RTOS 的 u8_t 族冲突。 */
typedef uint8_t  hpec_u8_t;
typedef int8_t   hpec_s8_t;
typedef uint16_t hpec_u16_t;
typedef int16_t  hpec_s16_t;
typedef uint32_t hpec_u32_t;
typedef int32_t  hpec_s32_t;
typedef uint64_t hpec_u64_t;
typedef int64_t  hpec_s64_t;
typedef uintptr_t hpec_addr_t;

#define u8_t   hpec_u8_t
#define s8_t   hpec_s8_t
#define u16_t  hpec_u16_t
#define s16_t  hpec_s16_t
#define u32_t  hpec_u32_t
#define s32_t  hpec_s32_t
#define u64_t  hpec_u64_t
#define s64_t  hpec_s64_t
#define addr_t hpec_addr_t

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t safety_status_t;
#define safety_ret_t safety_status_t
#define SAFETY_OK        HPEC_OK
#define SAFETY_ERR_PARAM HPEC_EINVAL
#define SAFETY_ERR_STATE HPEC_ESTATE
#define SAFETY_ERR_FAULT HPEC_EFAULT
#define SAFETY_ERR_FATAL HPEC_EFATAL

#ifdef SAFETY_ASSERT_ENABLE
#define SAFETY_ASSERT(cond) ((void)((cond) ? 0 : safety_assert_fail(#cond)))
#else
#define SAFETY_ASSERT(cond) ((void)0)
#endif

void safety_assert_fail(const char *cond);
void safety_watchdog_kick(void);
void safety_monitor_report(safety_ret_t status);

#ifdef __cplusplus
}
#endif

#endif /* MISRA_SAFETY_H */
