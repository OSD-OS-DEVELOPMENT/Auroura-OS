/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Auroura OS - stage 1 boot sector (512 bytes at 0x7C00)
 *
 * Boots from a hard disk / USB (512-byte sectors, LBA in 512 units) AND from a CD/ISO
 * (El Torito "no emulation", 2048-byte sectors). It detects which with INT 13h AH=48h.
 *
 *   HDD: stage2 = LBA 1..4 -> 0000:7E00, kernel = LBA 8.. (1024 sectors) -> 1000:0000
 *   CD : the BIOS already loaded 8 virtual sectors (stage1 + stage2) at 0x7C00; the kernel
 *        is read from (boot-image LBA + 2) using the El Torito boot-info table at offset 8.
 * Boot-info bytes written for the kernel: 0x614 flags (bit1 = CD), 0x618 BIOS drive.
 */
    .code16
    .section .text
    .global _start
_start:
    jmp start
    .org 8
    .space 16                       /* El Torito boot info table (bytes 8..23), patched by mkiso.py */
pbuf: .word 0x1E                    /* bytes 24..63 are reserved by El Torito: reuse for the drive-params buffer */
    .space 38
start:
    cli
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $0x7C00, %sp
    sti
    cld
    movb %dl, boot_drive
    movzbl %dl, %eax
    movl %eax, 0x618
    movl $0, 0x614

    movb $0x41, %ah                 /* INT 13h extensions present? */
    movw $0x55AA, %bx
    movb boot_drive, %dl
    int $0x13
    jc err
    cmpw $0xAA55, %bx
    jne err

    movw $0x1E, pbuf                /* drive parameters: bytes per sector at +0x18 */
    movw $pbuf, %si
    movb $0x48, %ah
    movb boot_drive, %dl
    int $0x13
    jc hdd
    cmpw $2048, pbuf + 0x18
    je cd

hdd:
    movb $5, v_shift
    movw $32, v_chunk
    movw $4, v_rem
    movw $1, v_lba_lo
    movw $0, v_lba_hi
    movw $0x7E00, v_off
    movw $0, v_seg
    call load
    movw $1024, v_rem
    movw $8, v_lba_lo
    movw $0, v_off
    movw $0x1000, v_seg
    call load
    jmp go

cd:
    movl $2, 0x614
    movb $7, v_shift
    movw $8, v_chunk
    movw 0x7C0C, %ax                /* boot-info table: LBA of the boot image */
    movw 0x7C0E, %dx
    addw $2, %ax                    /* kernel starts 2 CD sectors (4096 bytes) into the image */
    adcw $0, %dx
    movw %ax, v_lba_lo
    movw %dx, v_lba_hi
    movw $256, v_rem
    movw $0, v_off
    movw $0x1000, v_seg
    call load

go:
    movb boot_drive, %dl
    ljmp $0x0000, $0x7E00

/* read v_rem sectors from LBA v_lba to v_seg:v_off, v_chunk at a time */
load:
1:  movw v_rem, %cx
    testw %cx, %cx
    jz 3f
    cmpw v_chunk, %cx
    jbe 2f
    movw v_chunk, %cx
2:  movw %cx, dap_cnt
    movw v_off, %ax
    movw %ax, dap_off
    movw v_seg, %ax
    movw %ax, dap_seg
    movw v_lba_lo, %ax
    movw %ax, dap_lba
    movw v_lba_hi, %ax
    movw %ax, dap_lba + 2
    movw $dap, %si
    movb boot_drive, %dl
    movb $0x42, %ah
    int $0x13
    jc err
    movw dap_cnt, %cx
    subw %cx, v_rem
    addw %cx, v_lba_lo
    adcw $0, v_lba_hi
    movw %cx, %ax
    movb v_shift, %cl
    shlw %cl, %ax                   /* sectors -> paragraphs */
    addw %ax, v_seg
    jmp 1b
3:  ret

err:
    movw $0x0E45, %ax               /* 'E' */
    xorw %bx, %bx
    int $0x10
    cli
4:  hlt
    jmp 4b

boot_drive: .byte 0
v_shift: .byte 0
    .align 2
v_rem: .word 0
v_lba_lo: .word 0
v_lba_hi: .word 0
v_off: .word 0
v_seg: .word 0
v_chunk: .word 0
    .align 4
dap:
    .byte 0x10, 0
dap_cnt: .word 0
dap_off: .word 0
dap_seg: .word 0
dap_lba: .long 0, 0

    .org 510
    .word 0xAA55
