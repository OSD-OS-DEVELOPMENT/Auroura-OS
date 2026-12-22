/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - ATA/IDE PIO disk driver (LBA28, polling, up to 4 drives).
 * Works with QEMU, VirtualBox and VMware IDE controllers and with real hardware whose
 * SATA controller is in IDE/Compatibility mode. AHCI and NVMe are future drivers. */
#include "aurora.h"
#include "arch.h"

static DiskInfo disks[4];
static int ndisks;

static inline void insw(u16 port, void *buf, int n)
{ __asm__ volatile("cld; rep insw" : "+D"(buf), "+c"(n) : "d"(port) : "memory"); }
static inline void outsw(u16 port, const void *buf, int n)
{ __asm__ volatile("cld; rep outsw" : "+S"(buf), "+c"(n) : "d"(port) : "memory"); }

static u16 base_of(int chan) { return chan ? 0x170 : 0x1F0; }
static u16 ctl_of(int chan) { return chan ? 0x376 : 0x3F6; }
static void delay400(int chan) { for (int i = 0; i < 4; i++) inb(ctl_of(chan)); }

static int wait_bsy(u16 b)
{
    for (int i = 0; i < 2000000; i++) { u8 s = inb(b + 7); if (!(s & 0x80)) return s; }
    return -1;
}

static int wait_drq(u16 b)
{
    for (int i = 0; i < 2000000; i++) {
        u8 s = inb(b + 7);
        if (s & 0x21) return -1;                  /* ERR or DF */
        if (!(s & 0x80) && (s & 0x08)) return 0;
    }
    return -1;
}

static void probe(int chan, int drv)
{
    u16 b = base_of(chan);
    outb(b + 6, (u8)(0xA0 | (drv << 4)));
    delay400(chan);
    if (inb(b + 7) == 0xFF) return;               /* floating bus: nothing attached */
    outb(ctl_of(chan), 2);                        /* nIEN: we poll */
    outb(b + 2, 0); outb(b + 3, 0); outb(b + 4, 0); outb(b + 5, 0);
    outb(b + 7, 0xEC);                            /* IDENTIFY */
    if (inb(b + 7) == 0) return;
    if (wait_bsy(b) < 0) return;
    if (inb(b + 4) || inb(b + 5)) return;         /* ATAPI / SATA signature: not a PIO disk */
    if (wait_drq(b) < 0) return;
    u16 id[256];
    insw(b, id, 256);
    DiskInfo *d = &disks[ndisks];
    for (int i = 0; i < 20; i++) { d->model[i * 2] = (char)(id[27 + i] >> 8); d->model[i * 2 + 1] = (char)id[27 + i]; }
    d->model[40] = 0;
    for (int i = 39; i >= 0 && d->model[i] == ' '; i--) d->model[i] = 0;
    d->sectors = (u32)id[60] | ((u32)id[61] << 16);
    d->chan = chan; d->drv = drv;
    if (d->sectors) ndisks++;
}

void hal_disk_init(void)
{
    ndisks = 0;
    for (int c = 0; c < 2; c++) for (int d = 0; d < 2; d++) probe(c, d);
}

int hal_disk_count(void) { return ndisks; }
const DiskInfo *hal_disk(int i) { return (i >= 0 && i < ndisks) ? &disks[i] : 0; }

static int io(int i, u32 lba, int n, void *buf, int wr)
{
    if (i < 0 || i >= ndisks || lba + (u32)n > disks[i].sectors) return -1;
    u16 b = base_of(disks[i].chan);
    int drv = disks[i].drv;
    u8 *p = buf;
    while (n > 0) {
        int c = n > 128 ? 128 : n;
        if (wait_bsy(b) < 0) return -1;
        outb(b + 6, (u8)(0xE0 | (drv << 4) | ((lba >> 24) & 0xF)));
        outb(b + 2, (u8)c);
        outb(b + 3, (u8)lba); outb(b + 4, (u8)(lba >> 8)); outb(b + 5, (u8)(lba >> 16));
        outb(b + 7, wr ? 0x30 : 0x20);
        for (int s = 0; s < c; s++) {
            delay400(disks[i].chan);
            if (wait_drq(b) < 0) return -1;
            if (wr) outsw(b, p, 256); else insw(b, p, 256);
            p += 512;
        }
        if (wr) { outb(b + 7, 0xE7); if (wait_bsy(b) < 0) return -1; }   /* flush cache */
        lba += (u32)c; n -= c;
    }
    return 0;
}

int hal_disk_read(int i, u32 lba, int n, void *buf) { return io(i, lba, n, buf, 0); }
int hal_disk_write(int i, u32 lba, int n, const void *buf) { return io(i, lba, n, (void *)buf, 1); }
