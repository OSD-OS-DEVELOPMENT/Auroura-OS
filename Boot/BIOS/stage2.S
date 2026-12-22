/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Auroura OS - stage 2 loader (real mode, 0000:7E00, 2 KiB)
 *
 *  1. enables A20
 *  2. reads the BIOS E820 memory map to 0x700 (up to 32 entries)
 *  3. enumerates VBE modes and picks the best linear 32-bit (else 24-bit) direct-colour
 *     mode with R at bit 16 / B at bit 0, 800x600 up to VBE_MAXW x VBE_MAXH
 *  4. writes framebuffer info to the boot-info block at 0x600 and enters protected mode
 *
 * boot info (u32): 0x600 fb | 04 pitch | 08 width | 0C height | 10 bpp | 14 flags (stage1)
 *                  18 BIOS drive (stage1) | 1C E820 entry count
 */
#ifndef VBE_MAXW
#define VBE_MAXW 1366
#endif
#ifndef VBE_MAXH
#define VBE_MAXH 800
#endif
    .code16
    .section .text
    .global _start
_start:
    cli
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $0x7C00, %sp
    sti
    cld

    movw $0x2401, %ax               /* A20 via BIOS, then the fast gate */
    int $0x15
    inb $0x92, %al
    orb $2, %al
    andb $0xFE, %al
    outb %al, $0x92

/* ---- E820 memory map ---- */
    xorl %ebx, %ebx
    movw $0x700, %di
    movw $0, e820n
e820_next:
    movl $1, 20(%di)
    movl $0xE820, %eax
    movl $24, %ecx
    movl $0x534D4150, %edx
    int $0x15
    jc e820_done
    cmpl $0x534D4150, %eax
    jne e820_done
    addw $24, %di
    addw $1, e820n
    cmpw $32, e820n
    jae e820_done
    testl %ebx, %ebx
    jnz e820_next
e820_done:
    movzwl e820n, %eax
    movl %eax, 0x61C

/* ---- is there really a kernel at 0x10000? (deleting /System/Kernel/auroura.kernel zeroes it) ---- */
    movw $0x1000, %ax
    movw %ax, %fs
    cmpl $0x4F525541, %fs:2         /* "AURO" */
    jne bad_kernel
    cmpl $0x314B4152, %fs:6         /* "RAK1" */
    jne bad_kernel

/* ---- VBE: controller info, copy the mode list, evaluate every mode ---- */
    movl $0x32454256, 0x5000        /* "VBE2" */
    movw $0x4F00, %ax
    movw $0x5000, %di
    int $0x10
    cmpw $0x004F, %ax
    jne no_vbe
    movw 0x500E, %si                /* VideoModePtr (offset, segment) */
    movw 0x5010, %ax
    movw %ax, %fs
    movw $0x5300, %di
    xorw %cx, %cx
copy_modes:
    movw %fs:(%si), %ax
    addw $2, %si
    movw %ax, (%di)
    addw $2, %di
    cmpw $0xFFFF, %ax
    je copy_done
    addw $1, %cx
    cmpw $255, %cx
    jb copy_modes
    movw $0xFFFF, (%di)
copy_done:
    movw $0, best_mode
    movw $0, best_w
    movw $0, best_h
    movb $0, best_32
    movw $0x5300, %si
scan:
    movw (%si), %cx
    cmpw $0xFFFF, %cx
    je scan_done
    addw $2, %si
    pushw %si
    call eval_mode
    popw %si
    jmp scan
scan_done:
    cmpw $0, best_mode
    je no_vbe
    movw best_mode, %bx
    orw $0x4000, %bx                /* linear framebuffer */
    movw $0x4F02, %ax
    int $0x10
    cmpw $0x004F, %ax
    jne no_vbe

    movl 0x5628, %eax               /* chosen mode's info block was copied to 0x5600 */
    movl %eax, 0x600
    movzwl 0x5610, %eax
    movl %eax, 0x604
    movzwl 0x5612, %eax
    movl %eax, 0x608
    movzwl 0x5614, %eax
    movl %eax, 0x60C
    movzbl 0x5619, %eax
    movl %eax, 0x610

    cli
    lgdtl gdt_desc
    movl %cr0, %eax
    orl $1, %eax
    movl %eax, %cr0
    ljmpl $0x08, $pm_entry

/* in: CX = mode.  Keeps the best candidate in best_* and copies its info block to 0x5600 */
eval_mode:
    pushw %cx
    movw $0x4F01, %ax
    movw $0x5200, %di
    int $0x10
    popw %cx
    cmpw $0x004F, %ax
    jne ev_ret
    movw 0x5200, %ax                /* attributes: supported, colour, graphics, linear fb */
    andw $0x99, %ax
    cmpw $0x99, %ax
    jne ev_ret
    cmpb $6, 0x521B                 /* memory model: direct colour */
    jne ev_ret
    cmpb $32, 0x5219                /* 32 and 24 bpp: red at bit 16, blue at bit 0 */
    je rgb_888
    cmpb $24, 0x5219
    je rgb_888
    cmpb $16, 0x5219                /* 16 bpp must be RGB565: red 5 bits at 11, green 6 bits, blue at 0 */
    jne ev_ret
    cmpb $11, 0x5220
    jne ev_ret
    cmpb $5, 0x521F
    jne ev_ret
    cmpb $6, 0x5221
    jne ev_ret
    jmp rgb_blue
rgb_888:
    cmpb $16, 0x5220
    jne ev_ret
rgb_blue:
    cmpb $0, 0x5224
    jne ev_ret
    movw 0x5212, %ax                /* width */
    cmpw $800, %ax
    jb ev_ret
    cmpw $VBE_MAXW, %ax
    ja ev_ret
    movw 0x5214, %dx                /* height */
    cmpw $600, %dx
    jb ev_ret
    cmpw $VBE_MAXH, %dx
    ja ev_ret
    /* rank: the most pixels win (so 1024x768x24 beats 800x600x32); at equal size prefer 32, then 24, then 16 bpp */
    movb 0x5219, %bl
    shrb $3, %bl                    /* 32 -> 4, 24 -> 3, 16 -> 2 */
    pushw %ax
    pushw %dx
    movzwl %ax, %eax
    movzwl %dx, %edx
    mull %edx                       /* eax = width * height */
    movl %eax, %ebp
    popw %dx
    popw %ax
    cmpw $0, best_mode
    je better
    cmpl best_area, %ebp
    ja better
    jb ev_ret
    cmpb best_32, %bl
    jbe ev_ret
better:
    movl %ebp, best_area
    movw %cx, best_mode
    movw %ax, best_w
    movw %dx, best_h
    movb %bl, best_32
    movw $0x5200, %si
    movw $0x5600, %di
    movw $128, %cx
    rep movsw
ev_ret:
    ret

no_vbe:
    movw $msg, %si
    jmp print_halt
bad_kernel:
    movw $msg_k, %si
print_halt:
    lodsb
    testb %al, %al
    jz halt_now
    movb $0x0E, %ah
    xorw %bx, %bx
    int $0x10
    jmp print_halt
halt_now:
    cli
    hlt
    jmp halt_now

msg_k: .asciz "Auroura cannot start: the kernel is missing or damaged.\r\nBoot the Auroura setup disc and choose Repair. Your files are not affected."
msg: .asciz "Auroura: no usable VBE graphics mode (need a 24/32-bit linear framebuffer)"

e820n: .word 0
best_mode: .word 0
best_w: .word 0
best_h: .word 0
best_area: .long 0
best_32: .byte 0

    .align 8
gdt:
    .quad 0
    .quad 0x00CF9A000000FFFF
    .quad 0x00CF92000000FFFF
gdt_end:
gdt_desc:
    .word gdt_end - gdt - 1
    .long gdt

    .code32
pm_entry:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl $0x9F000, %esp
    movl $0x10000, %eax
    jmp *%eax
