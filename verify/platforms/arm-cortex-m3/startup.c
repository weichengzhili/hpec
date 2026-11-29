/* Cortex-M3 通用启动代码：向量表 + 复位入口
 * 供所有模块的 QEMU 固件复用，不绑定具体业务模块。
 */
#include <stddef.h>
#include <stdint.h>

extern uint32_t _estack;
extern int main(void);

/* 裸机固件没有 libc；GCC 在 -O 下可能把大块初始化降低为 memset/memcpy。 */
void *memset(void *dst, int value, size_t n);
void *memcpy(void *dst, const void *src, size_t n);

void Reset_Handler(void);
void Default_Handler(void);

/* 向量表放在 FLASH 起始处，QEMU 从上电读取初始 SP 与复位入口 */
__attribute__((section(".isr_vector"), used))
void (* const g_pfnVectors[])(void) = {
    (void (*)(void))((uintptr_t)&_estack),
    Reset_Handler,
};

void Default_Handler(void)
{
    for (;;) {
    }
}

void Reset_Handler(void)
{
    (void)main();
    for (;;) {
    }
}

void *memset(void *dst, int value, size_t n)
{
    unsigned char *p = (unsigned char *)dst;

    while (n-- != 0u) {
        *p++ = (unsigned char)value;
    }
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;

    while (n-- != 0u) {
        *d++ = *s++;
    }
    return dst;
}
