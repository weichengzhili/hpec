/*
 * ARM semihosting 封装（Cortex-M + QEMU -semihosting）
 * 供所有模块的 L3 固件复用：字符串输出与带退出码的程序结束。
 */
#ifndef HPEC_SEMIHOSTING_H
#define HPEC_SEMIHOSTING_H

#include <stdint.h>

#define HPEC_SYS_WRITE0        0x04u
#define HPEC_SYS_EXIT          0x18u
#define HPEC_SYS_EXIT_EXTENDED 0x20u

/* ARM 半主机退出原因：应用正常退出 */
#define HPEC_ADP_STOPPED_APPLICATION_EXIT 0x20026u

static inline int hpec_semihost(int op, void *arg)
{
    register int r0 __asm__("r0") = op;
    register void *r1 __asm__("r1") = arg;
    __asm__ volatile("bkpt 0xAB" : "+r"(r0) : "r"(r1) : "memory");
    return r0;
}

static inline void hpec_sh_puts(const char *s)
{
    (void)hpec_semihost((int)HPEC_SYS_WRITE0, (void *)s);
}

static inline void hpec_sh_exit(int code)
{
    uint32_t block[2];
    block[0] = HPEC_ADP_STOPPED_APPLICATION_EXIT;
    block[1] = (uint32_t)code;

    (void)hpec_semihost((int)HPEC_SYS_EXIT_EXTENDED, (void *)block);
    for (;;) {
    }
}

#endif /* HPEC_SEMIHOSTING_H */
