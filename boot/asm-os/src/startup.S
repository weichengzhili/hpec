/*
 * asm-os / Cortex-M3 纯汇编启动层
 *
 * 只做三件事：
 *   1. 放置向量表；
 *   2. 建立 MSP、拷贝 .data、清零 .bss；
 *   3. 跳入 os_main()。
 *
 * 不依赖 C 运行时、libc、编译器启动文件。
 */
    .syntax unified
    .cpu cortex-m3
    .thumb

    .section .isr_vector,"a",%progbits
    .align 2
    .global g_pfnVectors
    .type g_pfnVectors, %object
g_pfnVectors:
    .word _estack
    .word Reset_Handler
    .word Default_Handler          @ NMI
    .word HardFault_Handler
    .word Default_Handler          @ MemManage
    .word Default_Handler          @ BusFault
    .word Default_Handler          @ UsageFault
    .word 0
    .word 0
    .word 0
    .word 0
    .word SVC_Handler
    .word Default_Handler          @ DebugMon
    .word 0
    .word PendSV_Handler
    .word SysTick_Handler
    .size g_pfnVectors, . - g_pfnVectors

    .text
    .thumb_func
    .global Reset_Handler
    .type Reset_Handler, %function
Reset_Handler:
    cpsid i

    ldr r0, =_estack
    msr msp, r0

    @ .data: FLASH -> RAM
    ldr r0, =_sidata
    ldr r1, =_sdata
    ldr r2, =_edata
1:
    cmp r1, r2
    bcs 2f
    ldr r3, [r0], #4
    str r3, [r1], #4
    b 1b
2:
    @ .bss: RAM -> 0
    ldr r1, =_sbss
    ldr r2, =_ebss
    movs r3, #0
3:
    cmp r1, r2
    bcs 4f
    str r3, [r1], #4
    b 3b
4:
    bl os_main

5:
    b 5b
    .size Reset_Handler, . - Reset_Handler

    .thumb_func
    .global Default_Handler
    .type Default_Handler, %function
Default_Handler:
    b Default_Handler
    .size Default_Handler, . - Default_Handler
