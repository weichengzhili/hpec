/*
 * asm-os / 可加载应用镜像
 *
 * 这段代码不直接在 Flash 中执行：
 *   loader_load_app 把它从 .rodata.app_image 拷贝到 RAM 的 app_ram，
 *   然后把 app_ram 作为第三个任务的入口。
 *
 * 镜像内部只使用 PC 相对跳转、局部循环和绝对地址字面量，
 * 因此整段搬移后仍然可执行；不调用 Flash 中的内核函数。
 */
    .syntax unified
    .cpu cortex-m3
    .thumb

    .section .rodata.app_image,"a",%progbits
    .align 2
    .global app_image_start
    .global app_image_end
    .type app_image_start, %object
    .type app_image_end, %object

app_image_start:
2:
    @ app_mailbox++
    ldr r0, =app_mailbox
    ldr r1, [r0]
    adds r1, r1, #1
    str r1, [r0]

    @ 直接写 UART0，证明镜像已经在 RAM 中运行
    ldr r2, =0x4000C018
1:
    ldr r3, [r2]
    tst r3, #0x20
    bne 1b

    movs r3, #82            @ 'R'
    ldr r2, =0x4000C000
    str r3, [r2]

    movs r3, #10            @ '\n'
    str r3, [r2]

    @ 主动让出 CPU
    svc #0
    b 2b

    .ltorg

app_image_end:

    .end
