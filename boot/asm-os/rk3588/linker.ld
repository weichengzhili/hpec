/*
 * rk3588/linker.ld — RK3588 AArch64 裸机链接脚本
 *
 * 定位：由 U-Boot / TF-A 加载到 DDR 的裸机 ELF。
 * 默认加载地址 0x400000（RK3588 常用内核加载地址，可按板卡 DTS 调整）。
 */
ENTRY(_start)

MEMORY
{
    RAM (rwx) : ORIGIN = 0x400000, LENGTH = 0x3FC00000
}

SECTIONS
{
    . = ORIGIN(RAM);

    .text :
    {
        KEEP(*(.vectors))
        *(.text.boot)
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(16);
    } > RAM

    .data :
    {
        *(.data .data.*)
        . = ALIGN(16);
    } > RAM

    .bss :
    {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    } > RAM

    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame)
        *(.eh_frame_hdr)
    }
}
