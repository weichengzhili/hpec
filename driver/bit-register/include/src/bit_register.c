//
// Created by User on 2026/11/28.
//
#include "../bit_register.h"

#include <stdint.h>

/* 默认弱实现：
 * - 支持 C11 原子时，使用原子自旋锁作为通用兜底；
 * - 不支持 C11 原子时，保持空实现；
 * - 使用方可提供强符号覆盖，例如关中断、自旋锁或 RTOS 临界区。
 *
 * 注意：默认自旋锁不解决“本核中断重入同一寄存器”的死锁问题。
 * ISR 与线程共享寄存器时，必须由平台强符号实现关中断保护。
 */
#if defined(__GNUC__) || defined(__clang__)
#define HPEC_WEAK __attribute__((weak))
#else
#define HPEC_WEAK
#endif

#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L) && \
    !defined(__STDC_NO_ATOMICS__)
#include <stdatomic.h>
#define HPEC_REG_DEFAULT_SPINLOCK 1
static atomic_flag hpec_reg_lock_flag = ATOMIC_FLAG_INIT;
#else
#define HPEC_REG_DEFAULT_SPINLOCK 0
#endif

HPEC_WEAK void hpec_reg_lock(void)
{
#if HPEC_REG_DEFAULT_SPINLOCK
    while (atomic_flag_test_and_set_explicit(&hpec_reg_lock_flag,
                                             memory_order_acquire)) {
    }
#endif
}

HPEC_WEAK void hpec_reg_unlock(void)
{
#if HPEC_REG_DEFAULT_SPINLOCK
    atomic_flag_clear_explicit(&hpec_reg_lock_flag, memory_order_release);
#endif
}

uint32_t reg_field_get(uint32_t reg, const reg_field_desc *field)
{
    return REG_FIELD_GET(reg, field->field_off, field->field_width);
}

uint32_t reg_field_set(uint32_t reg, const reg_field_desc *field, uint32_t value)
{
    return REG_FIELD_SET(reg, field->field_off, field->field_width, value);
}

uint32_t reg_read(uintptr_t base, const reg_field_desc *field)
{
    /* MMIO: uintptr_t -> 指针，硬件寄存器映射必需 */
    volatile uint32_t *addr = (volatile uint32_t *)(base + field->offset);

    return reg_field_get(*addr, field);
}

void reg_write(uintptr_t base, const reg_field_desc *field, uint32_t value)
{
    /* MMIO: uintptr_t -> 指针，硬件寄存器映射必需 */
    volatile uint32_t *addr = (volatile uint32_t *)(base + field->offset);

    if (field->access == REG_ACCESS_RO) {
        return;
    }
    if (field->access == REG_ACCESS_WO || field->access == REG_ACCESS_W1C) {
        /* W1C/WO 不做 RMW：避免把其他位的当前值回写造成误清 */
        *addr = (value & BIT_MASK(field->field_width)) << field->field_off;
        return;
    }
#if HPEC_RMW_STRATEGY >= HPEC_RMW_HW
    /* 方案 C：硬件 set/clr 别名寄存器，单 bit 字段可完全避免 RMW */
    if (field->field_width == 1u &&
        field->set_alias_off != 0u && field->clr_alias_off != 0u) {
        uint32_t alias_off = ((value & 1u) != 0u) ? field->set_alias_off
                                                  : field->clr_alias_off;
        volatile uint32_t *alias = (volatile uint32_t *)(base + alias_off);
        *alias = BIT(field->field_off);
        return;
    }
    /* 无别名寄存器：按能力继续降级到 B 或 A */
#endif

#if HPEC_RMW_EFFECTIVE_ATOMIC
    /* 方案 B：原子 CAS 重试，无锁且不被中断打断 */
    {
        uint32_t old = *addr;
        uint32_t desired;

        /* 原子内建不接受 volatile 限定，此处显式去限定并局部屏蔽告警 */
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-qual"
#endif
        uint32_t *atomic_addr = (uint32_t *)addr;
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

        for (;;) {
            desired = reg_field_set(old, field, value);
            if (__atomic_compare_exchange_n(atomic_addr, &old, desired, 0,
                                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                break;
            }
        }
    }
#else
    /* 方案 A：临界区钩子（兜底） */
    hpec_reg_lock();
    *addr = reg_field_set(*addr, field, value);
    hpec_reg_unlock();
#endif
}
