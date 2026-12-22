/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS kernel image: flat binary loaded at 0x10000 by stage2 */
ENTRY(_start)
SECTIONS
{
    . = 0x10000;
    .text : { *(.text.entry) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    . = ALIGN(4);
    __image_end = .;
    . = 0x100000;                       /* working memory (BSS) lives above 1 MiB: the image keeps all of the low 512 KiB */
    .bss : {
        __bss_start = .;
        *(.bss .bss.*) *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    }
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}
