/*
 * security —— 内核安全与加固接口
 * 对应文档: ../安全与加固.md
 * 职责: capabilities、LSM 钩子、seccomp 过滤、ASLR/NX、审计。
 *
 * 设计约束：
 * 1. 权限最小化：能力位必须在已定义范围内，未定义位一律拒绝。
 * 2. LSM 强制模式失败关闭（fail-closed）：无钩子覆盖的操作默认拒绝。
 * 3. seccomp 白名单必须严格递增，未知系统调用在过滤器内默认拒绝。
 * 4. 所有拒绝路径写入审计，不允许静默放行。
 */
#ifndef KERNEL_SECURITY_H
#define KERNEL_SECURITY_H

#include <stdbool.h>
#include <stdint.h>

#include "hpec_status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 错误码：统一别名到 hpec_status_t ---- */
typedef hpec_status_t hpec_sec_status_t;
#define HPEC_SEC_OK HPEC_OK
#define HPEC_SEC_EINVAL HPEC_EINVAL
#define HPEC_SEC_ENOMEM HPEC_ENOMEM
#define HPEC_SEC_ENOENT HPEC_ENOENT
#define HPEC_SEC_EBUSY HPEC_EBUSY
#define HPEC_SEC_EPERM HPEC_EPERM
#define HPEC_SEC_ENOSYS HPEC_ENOSYS

/* ---- 规模上限 ---- */
#define HPEC_SEC_MAX_SUBJECTS 32u
#define HPEC_SEC_MAX_HOOKS 16u
#define HPEC_SEC_MAX_FILTERS 8u
#define HPEC_SEC_MAX_SYSCALLS 128u
#define HPEC_SEC_NAME_MAX 32u
#define HPEC_SEC_PAGE_SIZE 4096u

/* ---- 能力位（0..13） ---- */
typedef uint64_t capability_mask_t;

#define HPEC_CAP_CHOWN 0
#define HPEC_CAP_DAC_OVERRIDE 1
#define HPEC_CAP_DAC_READ_SEARCH 2
#define HPEC_CAP_FOWNER 3
#define HPEC_CAP_KILL 4
#define HPEC_CAP_SETGID 5
#define HPEC_CAP_SETUID 6
#define HPEC_CAP_SETPCAP 7
#define HPEC_CAP_NET_BIND 8
#define HPEC_CAP_NET_RAW 9
#define HPEC_CAP_SYS_MODULE 10
#define HPEC_CAP_SYS_RAWIO 11
#define HPEC_CAP_SYS_TIME 12
#define HPEC_CAP_SYS_ADMIN 13
#define HPEC_CAP_COUNT 14u
#define HPEC_SEC_CAP_ALL ((capability_mask_t)((1ull << HPEC_CAP_COUNT) - 1ull))

/* ---- LSM 操作位 ---- */
#define HPEC_LSM_OP_FILE_OPEN (1u << 0)
#define HPEC_LSM_OP_FILE_WRITE (1u << 1)
#define HPEC_LSM_OP_EXEC (1u << 2)
#define HPEC_LSM_OP_NET_SEND (1u << 3)
#define HPEC_LSM_OP_MODULE_LOAD (1u << 4)
#define HPEC_LSM_OP_PTRACE (1u << 5)
#define HPEC_LSM_OP_MOUNT (1u << 6)
#define HPEC_LSM_OP_ALL 0x7Fu

/* ---- 审计事件 ---- */
#define HPEC_SEC_EVENT_CAP_DENY 1u
#define HPEC_SEC_EVENT_LSM_DENY 2u
#define HPEC_SEC_EVENT_SECCOMP_DENY 3u

/* LSM 钩子：返回 0 允许，非 0 拒绝。 */
typedef int (*lsm_hook_t)(void *subject, void *object, uint32_t op);

/* ---- 平台适配钩子（弱实现，生产平台必须覆盖） ---- */
int hpec_sec_set_aslr(bool enable);
int hpec_sec_set_nx(uintptr_t region, bool enable);
void hpec_sec_audit(uint32_t event_id, uint32_t subject, uint32_t result);
void hpec_sec_fatal(const char *reason);

/* ---- 生命周期 ---- */
void security_init(void);

/* ---- 能力（capabilities） ----
 * 判定类接口统一契约：返回 hpec_sec_status_t 错误码（HPEC_SEC_OK 表示
 * 判定成功），判定结果经 *allowed 输出，避免"0=拒绝"与"0=成功"语义冲突。
 */
hpec_sec_status_t security_check_capability(uint32_t pid, capability_mask_t cap,
                                            bool *allowed);
int security_set_capability(uint32_t pid, capability_mask_t cap);
int security_drop_capability(uint32_t pid, capability_mask_t cap);
capability_mask_t security_get_capability(uint32_t pid);

/* ---- LSM 钩子 ---- */
int lsm_register_hook(const char *name, uint32_t op, lsm_hook_t hook);
int lsm_unregister_hook(const char *name, uint32_t op);
int lsm_enforce(const char *policy_name);
int lsm_disable(void);
bool lsm_enforcing(void);
hpec_sec_status_t lsm_check(void *subject, void *object, uint32_t op,
                            bool *allowed);

/* ---- seccomp 系统调用过滤 ---- */
int seccomp_install_filter(uint32_t pid, const uint32_t *allowed_syscalls,
                           uint32_t count);
int seccomp_remove_filter(uint32_t pid);
hpec_sec_status_t seccomp_check_syscall(uint32_t pid, uint32_t nr,
                                        bool *allowed);

/* ---- 内存保护 ---- */
int security_set_aslr(bool enable);
bool security_aslr_enabled(void);
int security_set_nx(uintptr_t region, bool enable);
uint32_t security_nx_regions(void);

/* ---- 审计 ---- */
void security_audit_log(uint32_t event_id, uint32_t subject, uint32_t result);
uint64_t security_audit_count(void);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_SECURITY_H */
