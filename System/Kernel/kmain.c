/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - kernel entry point (called from entry.S) */
#include "aurora.h"
#include "arch.h"

extern const u8 _binary_stage1_bin_start[], _binary_stage2_bin_start[];
extern char __image_end[];
static int ram_mb;

/* build stamp: the update verifier (AROUCODE) looks for this string inside an ISO to learn the kernel's version */
const char aurora_build_stamp[] = "AURORA-BUILD:" OS_VERSION;

const u8 *sys_stage1(void) { return _binary_stage1_bin_start; }
const u8 *sys_stage2(void) { return _binary_stage2_bin_start; }
const u8 *sys_kernel(int *len)
{
    if (len) *len = (int)((uintptr_t)__image_end - 0x10000);
    uintptr_t p = 0x200000;                 /* pristine copy made by entry.S */
    __asm__("" : "+r"(p));
    return (const u8 *)p;
}
int hal_ram_mb(void) { return ram_mb; }

#define HEAP_BASE 0x400000u

static void die(void) { for (;;) __asm__ volatile("cli; hlt"); }

void kmain(void)
{
    arch_init();
    klog("Auroura %s kernel starting (%s)", OS_VERSION, aurora_build_stamp);
    /* size the heap from the BIOS E820 memory map (usable RAM above 4 MiB, capped at 128 MiB) */
    const BootInfo *bi = hal_bootinfo();
    const E820Ent *e = hal_e820();
    u32 heap_end = 0, total_kb = 0;
    for (u32 i = 0; i < bi->e820n && i < 32; i++) {
        if (e[i].type != 1 || e[i].base_hi) continue;
        u32 base = e[i].base_lo, len = e[i].len_hi ? 0xFFFFFFFFu - base : e[i].len_lo;
        total_kb += len / 1024;
        if (base <= HEAP_BASE && base + len > HEAP_BASE) heap_end = base + len;
    }
    if (!bi->e820n) { heap_end = HEAP_BASE + 0x4000000; total_kb = 65536; }     /* no map: assume 64 MiB */
    ram_mb = (int)((total_kb + 1023 + 1024) / 1024);                            /* + the 1 MiB below the hole */
    if (heap_end < HEAP_BASE + 0x2800000) die();                                /* need 40 MiB of heap */
    if (heap_end > HEAP_BASE + 0x8000000) heap_end = HEAP_BASE + 0x8000000;
    kheap_init((void *)HEAP_BASE, heap_end - HEAP_BASE);
    klog("memory: %d MB RAM, heap %d MB, e820 entries %d", ram_mb, (int)((heap_end - HEAP_BASE) >> 20), (int)bi->e820n);
    FbInfo fb;
    hal_fbinfo(&fb);
    if (!fb.fb || fb.w <= 0 || (fb.bpp != 32 && fb.bpp != 24 && fb.bpp != 16)) die();
    input_init(fb.w, fb.h);
    hal_disk_init();
    acpi_init();
    pci_scan();                                                               /* what is in this computer? (see 'lspci' and 'dmesg') */
    for (int i = 0; i < pci_count(); i++) {
        const PciDev *p = pci_get(i);
        klog("pci %02x:%02x.%x %04x:%04x %s %s", p->bus, p->dev, p->fn, p->vendor, p->device, pci_vendor(p->vendor), pci_class(p));
    }
    klog("disks found: %d (boot drive 0x%02x, %s)", hal_disk_count(), (int)bi->drive, (bi->flags & BI_CD) ? "CD/ISO" : "hard disk");
    for (int i = 0; i < hal_disk_count(); i++) klog("  disk%d: %s, %d MB", i, hal_disk(i)->model, (int)(hal_disk(i)->sectors / 2048));
    klog("display: %dx%dx%d at 0x%08x", fb.w, fb.h, fb.bpp, (u32)(uintptr_t)fb.fb);
    __asm__ volatile("sti");
    os_init();
    for (;;) {
        os_step();
        hal_wait();
    }
}
