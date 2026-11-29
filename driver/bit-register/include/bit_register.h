/*
 * bit-register —— 位操作与寄存器编程接口
 * 对应文档: ../位操作与寄存器编程.md
 * 职责: 位操作原语、寄存器字段读写（RMW）抽象。
 */
#ifndef BIT_REGISTER_H
#define BIT_REGISTER_H

#include <stdint.h>

/* ---- 位操作原语 ---- */
#define BIT(n)            (1u << (n))
#define BIT_MASK(n)       (((n) >= 32u) ? 0xFFFFFFFFu : ((1u << (n)) - 1u))
#define BIT_SET(v, n)     ((v) |= BIT(n))
#define BIT_CLEAR(v, n)   ((v) &= ~BIT(n))
#define BIT_TEST(v, n)    (((v) >> (n)) & 1u)
#define BIT_TOGGLE(v, n)  ((v) ^= BIT(n))

/* ---- 字段访问（推荐用于硬件寄存器） ---- */
#define REG_FIELD_MASK(off, width)   (BIT_MASK(width) << (off))
#define REG_FIELD_GET(v, off, width) (((v) >> (off)) & BIT_MASK(width))
#define REG_FIELD_SET(v, off, width, val) \
    (((v) & ~REG_FIELD_MASK(off, width)) | \
     (((val) & BIT_MASK(width)) << (off)))

/* ---- 字段访问属性 ---- */
#define REG_ACCESS_RO   0u   /* 只读：写忽略 */
#define REG_ACCESS_WO   1u   /* 只写：直接写，不回读 */
#define REG_ACCESS_RW   2u   /* 读写：RMW 仅改目标字段 */
#define REG_ACCESS_W1C  3u   /* 写 1 清零：直接写，禁止 RMW */

/* ---- RMW 策略（编译期选择，按 C > B > A 自动降级） ----
 * HPEC_RMW_HW      ：C 硬件 set/clr 别名寄存器（字段宽度 1 且提供别名时生效）
 * HPEC_RMW_ATOMIC  ：B 原子 CAS 重试（需硬件原子指令）
 * HPEC_RMW_CRITICAL：A 临界区钩子（最通用兜底）
 *
 * 选择规则（HPEC_RMW_STRATEGY 表示“允许使用的最高级别”）：
 *   HW      → 有别名用 C，否则有原子用 B，否则 A
 *   ATOMIC  → 有原子用 B，否则 A
 *   CRITICAL→ 只用 A
 * 默认 HW，即 C > B > A 自动降级。
 */
#define HPEC_RMW_CRITICAL 1
#define HPEC_RMW_ATOMIC   2
#define HPEC_RMW_HW       3

#ifndef HPEC_RMW_STRATEGY
#  define HPEC_RMW_STRATEGY HPEC_RMW_HW
#endif

/* 编译期判定 B 是否真正可用 */
#if (HPEC_RMW_STRATEGY >= HPEC_RMW_ATOMIC) && defined(__GCC_HAVE_SYNC_COMPARE_AND_SWAP_4)
#  define HPEC_RMW_EFFECTIVE_ATOMIC 1
#else
#  define HPEC_RMW_EFFECTIVE_ATOMIC 0
#endif

/* ---- 临界区钩子（RMW 保护） ----
 * reg_write 的 RW 路径会把“读-改-写”放进这对钩子之间。
 * 默认弱实现：支持 C11 原子时提供原子自旋锁，不支持时为空实现。
 * 多核场景可使用默认实现；ISR 与线程共享同一寄存器时，必须由使用方
 * 提供强符号实现覆盖（如关中断或自旋锁+关中断），避免中断重入死锁。
 */
void hpec_reg_lock(void);
void hpec_reg_unlock(void);

/* ---- 寄存器字段描述结构 ---- */
typedef struct {
    uint32_t     offset;      /* 寄存器相对基址的字节偏移 */
    uint8_t      field_off;   /* 字段起始位 */
    uint8_t      field_width; /* 字段位宽 */
    uint8_t      access;      /* REG_ACCESS_* */
    uint32_t     reset_val;   /* 复位值 */
    const char  *name;        /* 字段名称 */
    const char  *desc;        /* 字段说明 */
    uint32_t     set_alias_off;  /* HPEC_RMW_HW：硬件置位别名偏移，0=无 */
    uint32_t     clr_alias_off;  /* HPEC_RMW_HW：硬件清零别名偏移，0=无 */
} reg_field_desc;

uint32_t reg_read(uintptr_t base, const reg_field_desc *field);
void reg_write(uintptr_t base, const reg_field_desc *field, uint32_t value);
uint32_t reg_field_get(uint32_t reg, const reg_field_desc *field);
uint32_t reg_field_set(uint32_t reg, const reg_field_desc *field, uint32_t value);

#endif /* BIT_REGISTER_H */
