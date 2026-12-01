/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* GD32F303 memory layout for the Alinco DJ-MD5.                                           */
/* Flash: 512 KB at 0x08000000. SRAM: 96 KB at 0x20000000.                                 */
/* Application starts at __app_base (0x08010000, board.mk APP_BASE), leaving 64 KB for the */
/* bootloader.  Adjust if the radio's actual bootloader footprint differs.                  */

MEMORY
{
    FLASH (rx)  : ORIGIN = __app_base, LENGTH = 0x08080000 - __app_base  /* 448 KB app area */
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 96K
}

/* Stack at the top of RAM */
_estack = ORIGIN(RAM) + LENGTH(RAM);

SECTIONS
{
    .isr_vector :
    {
        KEEP(*(.isr_vector))
    } > FLASH

    .text :
    {
        *(.text)
        *(.text*)
        *(.rodata)
        *(.rodata*)
        KEEP(*(.init))
        KEEP(*(.fini))
        . = ALIGN(4);
        _etext = .;
    } > FLASH

    _sidata = LOADADDR(.data);
    .data :
    {
        _sdata = .;
        *(.data)
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH

    .bss :
    {
        _sbss = .;
        *(.bss)
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    .noinit (NOLOAD) :
    {
        *(.noinit)
        *(.noinit*)
        . = ALIGN(4);
    } > RAM

    /* Provide 'end'/'_end' for newlib's nosys sbrk stub.  We use FreeRTOS      */
    /* heap_4 (application-allocated ucHeap in .noinit), so sbrk is never       */
    /* actually called; this symbol just satisfies the reference.                */
    ._end :
    {
        . = ALIGN(8);
        PROVIDE(end  = .);
        PROVIDE(_end = .);
    } > RAM

    /DISCARD/ :
    {
        libc.a(*)
        libm.a(*)
        libgcc.a(*)
    }
}
