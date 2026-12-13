/*
 * bit-register —— 位操作与寄存器编程接口
 * 对应文档: ../位操作与寄存器编程.md
 * 职责: 位操作原语、寄存器字段读写（RMW）抽象。
 */
#ifndef BIT_REGISTER_H
#define BIT_REGISTER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 位操作原语 ----
 * 边界约定（工业化写法）：
 * - n >= 32 时 BIT(n) 返回 0，BIT_MASK(n) 返回全 1；
 * - 所有移位先做范围判断，杜绝 1u<<32、>>32 等未定义行为。
 * 采用 static inline 而非宏，保证参数只求值一次并有类型检查。
 */
#define HPEC_BIT_WIDTH 32u

static inline uint32_t hpec_bit(uint32_t n)
{
    return n < HPEC_BIT_WIDTH ? (UINT32_C(1) << n) : 0u;
}

static inline uint32_t hpec_bit_mask(uint32_t n)
{
    return n >= HPEC_BIT_WIDTH ? UINT32_MAX
                               : (n == 0u ? 0u : (UINT32_C(1) << n) - 1u);
}

static inline void hpec_bit_set(uint32_t *v, uint32_t n)
{
    if (v != NULL && n < HPEC_BIT_WIDTH) {
        *v |= hpec_bit(n);
    }
}

static inline void hpec_bit_clear(uint32_t *v, uint32_t n)
{
    if (v != NULL && n < HPEC_BIT_WIDTH) {
        *v &= ~hpec_bit(n);
    }
}

static inline uint32_t hpec_bit_test(uint32_t v, uint32_t n)
{
    return n < HPEC_BIT_WIDTH ? ((v >> n) & 1u) : 0u;
}

static inline void hpec_bit_toggle(uint32_t *v, uint32_t n)
{
    if (v != NULL && n < HPEC_BIT_WIDTH) {
        *v ^= hpec_bit(n);
    }
}

/* HPEC_ 规范宏（安全实现）；旧名保留为兼容别名，避免与 <linux/bits.h> 冲突。 */
#define HPEC_BIT(n)            hpec_bit(n)
#define HPEC_BIT_MASK(n)       hpec_bit_mask(n)
#define HPEC_BIT_SET(v, n)     hpec_bit_set(&(v), (n))
#define HPEC_BIT_CLEAR(v, n)   hpec_bit_clear(&(v), (n))
#define HPEC_BIT_TEST(v, n)    hpec_bit_test((v), (n))
#define HPEC_BIT_TOGGLE(v, n)  hpec_bit_toggle(&(v), (n))

#define BIT(n)            HPEC_BIT(n)
#define BIT_MASK(n)       HPEC_BIT_MASK(n)
#define BIT_SET(v, n)     HPEC_BIT_SET(v, n)
#define BIT_CLEAR(v, n)   HPEC_BIT_CLEAR(v, n)
#define BIT_TEST(v, n)    HPEC_BIT_TEST(v, n)
#define BIT_TOGGLE(v, n)  HPEC_BIT_TOGGLE(v, n)

/* ---- 字段访问：越界 off/width 返回 0，不产生 UB ---- */
static inline uint32_t hpec_reg_field_mask(uint32_t off, uint32_t width)
{
    if (width == 0u || off >= HPEC_BIT_WIDTH) {
        return 0u;
    }
    if (width >= HPEC_BIT_WIDTH) {
        return off == 0u ? UINT32_MAX : (UINT32_MAX << off);
    }
    return hpec_bit_mask(width) << off;
}

static inline uint32_t hpec_reg_field_get(uint32_t v, uint32_t off,
                                          uint32_t width)
{
    uint32_t mask = hpec_reg_field_mask(off, width);

    if (mask == 0u) {
        return 0u;
    }
    /* 先取掩码再右移，避免 width 覆盖最高位时的移位越界 */
    return (v & mask) >> off;
}

static inline uint32_t hpec_reg_field_set(uint32_t v, uint32_t off,
                                          uint32_t width, uint32_t val)
{
    uint32_t mask = hpec_reg_field_mask(off, width);

    if (mask == 0u) {
        return v;
    }
    return (v & ~mask) | ((val << off) & mask);
}

/* HPEC_ 规范字段宏；旧名保留为兼容别名。 */
#define HPEC_REG_FIELD_MASK(off, width)   hpec_reg_field_mask((off), (width))
#define HPEC_REG_FIELD_GET(v, off, width) hpec_reg_field_get((v), (off), (width))
#define HPEC_REG_FIELD_SET(v, off, width, val) \
    hpec_reg_field_set((v), (off), (width), (val))

#define REG_FIELD_MASK(off, width)        HPEC_REG_FIELD_MASK(off, width)
#define REG_FIELD_GET(v, off, width)      HPEC_REG_FIELD_GET(v, off, width)
#define REG_FIELD_SET(v, off, width, val) HPEC_REG_FIELD_SET(v, off, width, val)

/* ---- 字段访问属性 ---- */
#define HPEC_REG_ACCESS_RO   0u   /* 只读：写忽略 */
#define HPEC_REG_ACCESS_WO   1u   /* 只写：直接写，不回读 */
#define HPEC_REG_ACCESS_RW   2u   /* 读写：RMW 仅改目标字段 */
#define HPEC_REG_ACCESS_W1C  3u   /* 写 1 清零：直接写，禁止 RMW */

#define REG_ACCESS_RO   HPEC_REG_ACCESS_RO
#define REG_ACCESS_WO   HPEC_REG_ACCESS_WO
#define REG_ACCESS_RW   HPEC_REG_ACCESS_RW
#define REG_ACCESS_W1C  HPEC_REG_ACCESS_W1C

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
 * hpec_mmio_reg_field_write 的 RW 路径会把“读-改-写”放进这对钩子之间。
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

uint32_t hpec_mmio_reg_field_read(uintptr_t base, const reg_field_desc *field);
void hpec_mmio_reg_field_write(uintptr_t base, const reg_field_desc *field, uint32_t value);
uint32_t hpec_reg_field_extract(uint32_t reg, const reg_field_desc *field);
uint32_t hpec_reg_field_insert(uint32_t reg, const reg_field_desc *field, uint32_t value);

#ifdef __cplusplus
}
#endif

#endif /* BIT_REGISTER_H */
