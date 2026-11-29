/* Cortex-M3 通用启动代码：向量表 + 复位入口
 * 供所有模块的 QEMU 固件复用，不绑定具体业务模块。
 */
#include <stdint.h>

extern uint32_t _estack;
extern int main(void);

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
