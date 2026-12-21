/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - kernel entry, GDT, and interrupt stubs (32-bit protected mode) */
    .code32
    .section .text.entry, "ax"
    .global _start
_start:
    jmp kentry
    .ascii "AURORAK1"            /* image signature: stage 2 refuses to start a missing or damaged kernel */
kentry:
    cli
    cld
    lgdt gdt_desc
    ljmp $0x08, $1f
1:  movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl $0x9F000, %esp
    movl $0x10000, %esi          /* keep a pristine copy of the kernel image: Setup writes it to disk */
    movl $0x200000, %edi
    movl $__image_end, %ecx
    subl %esi, %ecx
    shrl $2, %ecx
    rep movsl
    movl $__bss_start, %edi
    movl $__bss_end, %ecx
    subl %edi, %ecx
    xorl %eax, %eax
    rep stosb
    call kmain
2:  cli
    hlt
    jmp 2b

    .section .data
    .align 8
gdt:
    .quad 0
    .quad 0x00CF9A000000FFFF
    .quad 0x00CF92000000FFFF
gdt_desc:
    .word gdt_desc - gdt - 1
    .long gdt

/* ---- interrupt stubs: vectors 0-31 CPU exceptions, 32-47 remapped IRQs ---- */
    .macro ISR n, err
    .section .text
isr\n:
    .if \err == 0
    pushl $0
    .endif
    pushl $\n
    jmp isr_common
    .section .rodata
    .long isr\n
    .endm

    .section .rodata
    .align 4
    .global isr_table
isr_table:
    ISR 0, 0
    ISR 1, 0
    ISR 2, 0
    ISR 3, 0
    ISR 4, 0
    ISR 5, 0
    ISR 6, 0
    ISR 7, 0
    ISR 8, 1
    ISR 9, 0
    ISR 10, 1
    ISR 11, 1
    ISR 12, 1
    ISR 13, 1
    ISR 14, 1
    ISR 15, 0
    ISR 16, 0
    ISR 17, 1
    ISR 18, 0
    ISR 19, 0
    ISR 20, 0
    ISR 21, 0
    ISR 22, 0
    ISR 23, 0
    ISR 24, 0
    ISR 25, 0
    ISR 26, 0
    ISR 27, 0
    ISR 28, 0
    ISR 29, 0
    ISR 30, 0
    ISR 31, 0
    ISR 32, 0
    ISR 33, 0
    ISR 34, 0
    ISR 35, 0
    ISR 36, 0
    ISR 37, 0
    ISR 38, 0
    ISR 39, 0
    ISR 40, 0
    ISR 41, 0
    ISR 42, 0
    ISR 43, 0
    ISR 44, 0
    ISR 45, 0
    ISR 46, 0
    ISR 47, 0

    .section .text
isr_common:
    pushal
    cld
    pushl %esp
    call isr_handler
    addl $4, %esp
    popal
    addl $8, %esp
    iret
