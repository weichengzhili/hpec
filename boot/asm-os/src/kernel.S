/*
 * asm-os / Cortex-M3 纯汇编内核
 *
 * 组成：
 *   - 直接寄存器 UART0 控制台；
 *   - SysTick 抢占节拍；
 *   - PendSV 上下文切换（MSP/PSP 分离）；
 *   - SVC 主动让出；
 *   - 三段式任务表（A/B/从 RAM 运行的应用镜像）；
 *   - 半主机退出，便于 QEMU/CTest 自动判定。
 *
 * 没有 C 运行时、libc、动态分配、系统调用封装层。
 */
    .syntax unified
    .cpu cortex-m3
    .thumb

    .equ RCGC1,          0x400FE104
    .equ RCGC2,          0x400FE108
    .equ GPIOA_AFSEL,    0x40004420
    .equ GPIOA_DEN,      0x4000451C
    .equ UART0_DR,       0x4000C000
    .equ UART0_FR,       0x4000C018
    .equ UART0_IBRD,     0x4000C024
    .equ UART0_FBRD,     0x4000C028
    .equ UART0_LCRH,     0x4000C02C
    .equ UART0_CTL,      0x4000C030
    .equ SYST_CSR,       0xE000E010
    .equ SYST_RVR,       0xE000E014
    .equ SYST_CVR,       0xE000E018
    .equ ICSR,           0xE000ED04
    .equ SHPR3,          0xE000ED20

    .equ TASK_COUNT,     3
    .equ TOTAL_TICKS,    100

    .text
    .thumb_func
    .global os_main
    .type os_main, %function
os_main:
    bl uart_init

    ldr r0, =msg_boot
    bl uart_puts

    bl loader_load_app

    ldr r0, =msg_loaded
    bl uart_puts

    bl os_init_tasks
    bl os_start

1:
    b 1b
    .size os_main, . - os_main

/* ------------------------------------------------------------------ */
/* UART0: PA0/PA1, 8N1, 直接寄存器轮询                                  */
/* ------------------------------------------------------------------ */
    .thumb_func
    .global uart_init
uart_init:
    ldr r0, =RCGC1
    ldr r1, [r0]
    orr r1, r1, #1
    str r1, [r0]

    ldr r0, =RCGC2
    ldr r1, [r0]
    orr r1, r1, #1
    str r1, [r0]

    ldr r0, =GPIOA_AFSEL
    ldr r1, [r0]
    orr r1, r1, #3
    str r1, [r0]

    ldr r0, =GPIOA_DEN
    ldr r1, [r0]
    orr r1, r1, #3
    str r1, [r0]

    ldr r0, =UART0_CTL
    movs r1, #0
    str r1, [r0]

    ldr r0, =UART0_IBRD
    movs r1, #6
    str r1, [r0]

    ldr r0, =UART0_FBRD
    movs r1, #33
    str r1, [r0]

    ldr r0, =UART0_LCRH
    movs r1, #0x70
    str r1, [r0]

    ldr r0, =UART0_CTL
    ldr r1, =0x301
    str r1, [r0]

    bx lr

    .thumb_func
    .global uart_putc
uart_putc:
    ldr r1, =UART0_FR
1:
    ldr r2, [r1]
    tst r2, #0x20
    bne 1b

    ldr r1, =UART0_DR
    str r0, [r1]
    bx lr

    .thumb_func
    .global uart_puts
uart_puts:
    push {r4, lr}
    mov r4, r0
1:
    ldrb r0, [r4], #1
    cbz r0, 2f
    bl uart_putc
    b 1b
2:
    pop {r4, pc}

    .thumb_func
    .global uart_puthex
uart_puthex:
    push {r4, lr}
    mov r4, r0
    movs r2, #28
1:
    lsr r0, r4, r2
    and r0, r0, #0xF
    cmp r0, #9
    ble 2f
    adds r0, r0, #55
    b 3f
2:
    adds r0, r0, #48
3:
    bl uart_putc
    subs r2, r2, #4
    bpl 1b
    pop {r4, pc}

/* ------------------------------------------------------------------ */
/* 加载器：把 .rodata 中的应用镜像逐字节搬到 RAM                        */
/* ------------------------------------------------------------------ */
    .thumb_func
    .global loader_load_app
loader_load_app:
    ldr r0, =app_image_start
    ldr r1, =app_image_end
    ldr r2, =app_ram
1:
    cmp r0, r1
    bcs 2f
    ldrb r3, [r0], #1
    strb r3, [r2], #1
    b 1b
2:
    dsb
    isb
    bx lr

/* ------------------------------------------------------------------ */
/* 任务栈初始化：构造异常返回帧 + r4-r11 保存区                         */
/* 入参：r0 = 栈顶，r1 = 入口地址；返回：r0 = PendSV 可恢复的 SP        */
/* ------------------------------------------------------------------ */
    .thumb_func
init_task_stack:
    subs r0, r0, #64
    mov r2, r0

    @ 低地址 32 字节：r4-r11 保存区
    movs r3, #0
    str r3, [r2, #0]       @ R4
    str r3, [r2, #4]       @ R5
    str r3, [r2, #8]       @ R6
    str r3, [r2, #12]      @ R7
    str r3, [r2, #16]      @ R8
    str r3, [r2, #20]      @ R9
    str r3, [r2, #24]      @ R10
    str r3, [r2, #28]      @ R11

    @ 高地址 32 字节：异常返回帧 R0..xPSR
    str r3, [r2, #32]      @ R0
    str r3, [r2, #36]      @ R1
    str r3, [r2, #40]      @ R2
    str r3, [r2, #44]      @ R3
    str r3, [r2, #48]      @ R12

    orr r1, r1, #1
    str r1, [r2, #56]      @ PC，置 Thumb 位

    ldr r3, =task_exit
    orr r3, r3, #1
    str r3, [r2, #52]      @ LR

    ldr r3, =0x01000000
    str r3, [r2, #60]      @ xPSR，仅置 T 位

    mov r0, r2
    bx lr

/* ------------------------------------------------------------------ */
/* 任务表：A 直接启动；B 和 RAM 应用通过异常帧恢复                     */
/* ------------------------------------------------------------------ */
    .thumb_func
os_init_tasks:
    ldr r0, =task_a_stack_end
    ldr r1, =task_sp
    str r0, [r1, #0]

    ldr r0, =task_b_stack_end
    ldr r1, =task_b_entry
    bl init_task_stack
    ldr r1, =task_sp
    str r0, [r1, #4]

    ldr r0, =app_task_stack_end
    ldr r1, =app_ram
    bl init_task_stack
    ldr r1, =task_sp
    str r0, [r1, #8]

    bx lr

    .thumb_func
os_start:
    @ SysTick 最高、PendSV 最低，保证节拍可抢占、切换可延迟
    ldr r0, =SHPR3
    ldr r1, =0x00FF0000
    str r1, [r0]

    ldr r0, =current_task
    movs r1, #0
    str r1, [r0]

    ldr r0, =tick_count
    str r1, [r0]

    ldr r0, =shutdown_flag
    str r1, [r0]

    ldr r0, =SYST_RVR
    ldr r1, =9999
    str r1, [r0]

    ldr r0, =SYST_CVR
    movs r1, #0
    str r1, [r0]

    ldr r0, =SYST_CSR
    movs r1, #7
    str r1, [r0]

    @ 进入线程模式 + PSP，启动任务 A
    ldr r0, =task_sp
    ldr r0, [r0]
    msr psp, r0

    movs r0, #2
    msr control, r0
    isb
    cpsie i

    ldr r0, =task_a_entry
    orr r0, r0, #1
    bx r0

1:
    b 1b

/* ------------------------------------------------------------------ */
/* 异常处理                                                            */
/* ------------------------------------------------------------------ */
    .thumb_func
    .global SVC_Handler
SVC_Handler:
    ldr r0, =ICSR
    ldr r1, =0x10000000
    str r1, [r0]
    bx lr

    .thumb_func
    .global PendSV_Handler
PendSV_Handler:
    mrs r0, psp
    stmdb r0!, {r4-r11}

    ldr r1, =current_task
    ldr r2, [r1]
    ldr r3, =task_sp
    str r0, [r3, r2, lsl #2]

    adds r2, r2, #1
    cmp r2, #TASK_COUNT
    bne 1f
    movs r2, #0
1:
    str r2, [r1]

    ldr r0, [r3, r2, lsl #2]
    ldmia r0!, {r4-r11}
    msr psp, r0

    ldr r0, =0xFFFFFFFD
    bx r0

    .thumb_func
    .global SysTick_Handler
SysTick_Handler:
    ldr r0, =tick_count
    ldr r1, [r0]
    adds r1, r1, #1
    str r1, [r0]

    ldr r2, =TOTAL_TICKS
    cmp r1, r2
    blo 1f

    ldr r0, =shutdown_flag
    movs r1, #1
    str r1, [r0]
1:
    ldr r0, =ICSR
    ldr r1, =0x10000000
    str r1, [r0]
    bx lr

    .thumb_func
    .global HardFault_Handler
HardFault_Handler:
    ldr r0, =msg_fault
    bl uart_puts
    movs r0, #1
    b os_exit

/* ------------------------------------------------------------------ */
/* 任务主体                                                            */
/* ------------------------------------------------------------------ */
    .thumb_func
task_a_entry:
    ldr r0, =msg_task_a
    bl uart_puts

    ldr r0, =shutdown_flag
    ldr r0, [r0]
    cbz r0, 1f
    bl os_shutdown
1:
    svc #0
    b task_a_entry

    .thumb_func
task_b_entry:
    ldr r0, =msg_task_b
    bl uart_puts

    ldr r0, =shutdown_flag
    ldr r0, [r0]
    cbz r0, 1f
    bl os_shutdown
1:
    svc #0
    b task_b_entry

    .thumb_func
task_exit:
    ldr r0, =msg_task_exit
    bl uart_puts
    movs r0, #2
    b os_exit

/* ------------------------------------------------------------------ */
/* 收尾：打印应用镜像实际执行次数，然后半主机退出                       */
/* ------------------------------------------------------------------ */
    .thumb_func
    .global os_shutdown
os_shutdown:
    ldr r0, =msg_done
    bl uart_puts

    ldr r0, =app_mailbox
    ldr r0, [r0]
    bl uart_puthex

    ldr r0, =msg_crlf
    bl uart_puts

    movs r0, #0
    b os_exit

    .thumb_func
os_exit:
    mov r2, r0
    sub sp, sp, #8
    ldr r0, =0x20026
    str r0, [sp]
    str r2, [sp, #4]
    movs r0, #0x20
    mov r1, sp
    bkpt 0xAB
1:
    b 1b

/* ------------------------------------------------------------------ */
/* 数据                                                                */
/* ------------------------------------------------------------------ */
    .section .bss
    .align 3
task_a_stack:
    .space 1024
task_a_stack_end:

task_b_stack:
    .space 1024
task_b_stack_end:

app_task_stack:
    .space 1024
app_task_stack_end:

    .align 2
task_sp:
    .space 12
current_task:
    .space 4
tick_count:
    .space 4
shutdown_flag:
    .space 4

    .align 4
    .global app_ram
app_ram:
    .space 128

    .global app_mailbox
app_mailbox:
    .space 4

    .section .rodata
msg_boot:
    .asciz "\r\n[asm-os] boot: Cortex-M3 / lm3s6965evb\r\n"
msg_loaded:
    .asciz "[asm-os] app image loaded to RAM\r\n"
msg_task_a:
    .asciz "A\r\n"
msg_task_b:
    .asciz "B\r\n"
msg_task_exit:
    .asciz "\r\n[asm-os] task exited unexpectedly\r\n"
msg_done:
    .asciz "\r\n[asm-os] done, app ticks="
msg_crlf:
    .asciz "\r\n"
msg_fault:
    .asciz "\r\n[asm-os] FAULT\r\n"

    .end
