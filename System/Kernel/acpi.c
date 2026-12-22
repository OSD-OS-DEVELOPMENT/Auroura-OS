/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - ACPI power control: real shutdown and restart on PCs.
 *
 * Shutdown: RSDP -> RSDT/XSDT -> FADT (PM1a/PM1b control block, SMI command) -> DSDT "_S5_" package (the SLP_TYP values
 * of the soft-off state), then write SLP_TYP | SLP_EN to PM1a_CNT (and PM1b_CNT). VM ports are the fallback.
 * Restart: the FADT reset register, then the PCI reset port 0xCF9, then the keyboard controller pulse, then a triple fault.
 * Only the table parser is host-testable (see System/Tests/acpi_test.c); the port writes are kernel-only. */
#include "aurora.h"
#ifndef HOST
#include "arch.h"
#define PHYS(a) ((const u8 *)(uintptr_t)(a))
#else
const u8 *acpi_phys(u32 a);
#define PHYS(a) acpi_phys(a)
#endif

static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static int sum_ok(const u8 *p, u32 len) { u8 s = 0; for (u32 i = 0; i < len; i++) s = (u8)(s + p[i]); return s == 0; }
static int sig(const u8 *p, const char *s) { return p[0] == (u8)s[0] && p[1] == (u8)s[1] && p[2] == (u8)s[2] && p[3] == (u8)s[3]; }

static const u8 *find_rsdp(void)
{
    u32 ebda = (u32)rd16(PHYS(0x40E)) << 4;
    for (int pass = 0; pass < 2; pass++) {
        u32 a = pass ? 0xE0000u : ebda, end = pass ? 0x100000u : ebda + 1024;
        if (!pass && ebda < 0x80000) continue;
        for (; a + 20 <= end; a += 16) {
            const u8 *p = PHYS(a);
            if (!memcmp(p, "RSD PTR ", 8) && sum_ok(p, 20)) return p;
        }
    }
    return 0;
}

static const u8 *table(const u8 *rsdp, const char *want, int *ok_dsdt)
{
    (void)ok_dsdt;
    u32 rsdt = rd32(rsdp + 16);
    int xs = rsdp[15] >= 2 && rd32(rsdp + 28) == 0 && rd32(rsdp + 24) != 0;      /* XSDT, if its address fits below 4 GiB */
    const u8 *root = PHYS(xs ? rd32(rsdp + 24) : rsdt);
    if (!root || !(sig(root, xs ? "XSDT" : "RSDT"))) return 0;
    u32 len = rd32(root + 4);
    if (len < 36 || len > 0x10000 || !sum_ok(root, len)) return 0;
    int step = xs ? 8 : 4;
    for (u32 o = 36; o + (u32)step <= len; o += (u32)step) {
        if (xs && rd32(root + o + 4)) continue;                                   /* above 4 GiB: out of reach */
        const u8 *t = PHYS(rd32(root + o));
        if (t && sig(t, want)) { u32 tl = rd32(t + 4); if (tl >= 36 && tl < 0x100000 && sum_ok(t, tl)) return t; }
    }
    return 0;
}

int acpi_scan(AcpiInfo *o)
{
    memset(o, 0, sizeof *o);
    const u8 *rsdp = find_rsdp();
    if (!rsdp) return 0;
    const u8 *f = table(rsdp, "FACP", 0);
    if (!f) return 0;
    u32 flen = rd32(f + 4);
    o->pm1a = (u16)rd32(f + 64); o->pm1b = (u16)rd32(f + 68);
    o->smi_cmd = (u16)rd32(f + 48); o->acpi_enable = f[52];
    if (flen >= 129 && (rd32(f + 112) & (1u << 10))) {                            /* RESET_REG_SUP */
        o->reset_space = f[116]; o->reset_addr = rd32(f + 120); o->reset_val = f[128];
        o->have_reset = (o->reset_space == 0 || o->reset_space == 1) && rd32(f + 124) == 0;
    }
    u32 dsdt = rd32(f + 40);
    if (!dsdt && flen >= 148) dsdt = rd32(f + 140);
    const u8 *d = dsdt ? PHYS(dsdt) : 0;
    if (!d || !sig(d, "DSDT")) return 0;
    u32 dl = rd32(d + 4);
    if (dl < 44 || dl > 0x400000 || !sum_ok(d, dl)) return 0;
    for (u32 i = 36; i + 12 < dl; i++) {                                          /* the \_S5_ package: Name(_S5_, Package(){ typA, typB, ... }) */
        if (memcmp(d + i, "_S5_", 4) || d[i + 4] != 0x12) continue;
        if (!(d[i - 1] == 0x08 || (i >= 2 && d[i - 2] == 0x08 && d[i - 1] == '\\'))) continue;
        const u8 *p = d + i + 5;
        p += ((*p & 0xC0) >> 6) + 1;                                              /* PkgLength */
        p++;                                                                      /* NumElements */
        if (*p == 0x0A) p++;                                                      /* BytePrefix */
        o->typa = *p++;
        if (*p == 0x0A) p++;
        o->typb = *p;
        o->have_s5 = 1;
        break;
    }
    o->ok = o->pm1a != 0 && o->have_s5;
    return o->ok;
}

#ifndef HOST
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static AcpiInfo acpi;
static int acpi_scanned;

void acpi_init(void)
{
    acpi_scanned = 1;
    if (acpi_scan(&acpi)) klog("acpi: soft-off via PM1a 0x%x (SLP_TYP %d/%d)%s", acpi.pm1a, acpi.typa, acpi.typb, acpi.have_reset ? ", reset register present" : "");
    else klog("acpi: no usable power tables found (shutdown uses VM ports only)");
}

static void pause_ms(int ms) { for (int i = 0; i < ms * 1000; i++) inb(0x80); }      /* ~1 us per port 0x80 read */

void hal_shutdown(void)
{
    if (!acpi_scanned) acpi_init();
    if (acpi.ok) {
        if (!(inw(acpi.pm1a) & 1) && acpi.smi_cmd && acpi.acpi_enable) {        /* SCI_EN clear: ask the firmware to switch ACPI on */
            outb(acpi.smi_cmd, acpi.acpi_enable);
            for (int i = 0; i < 300 && !(inw(acpi.pm1a) & 1); i++) pause_ms(1);
        }
        outw(acpi.pm1a, (u16)((acpi.typa << 10) | (1 << 13)));
        if (acpi.pm1b) outw(acpi.pm1b, (u16)((acpi.typb << 10) | (1 << 13)));
        pause_ms(200);
    }
    outw(0x604, 0x2000);     /* QEMU i440fx/q35 ACPI */
    outw(0xB004, 0x2000);    /* old QEMU / Bochs */
    outw(0x4004, 0x3400);    /* VirtualBox */
    pause_ms(100);
}

void hal_reboot(void)
{
    if (!acpi_scanned) acpi_init();
    if (acpi.have_reset) {                                                         /* 1. the ACPI reset register */
        if (acpi.reset_space == 1) outb((u16)acpi.reset_addr, acpi.reset_val);
        else *(volatile u8 *)(uintptr_t)acpi.reset_addr = acpi.reset_val;
        pause_ms(100);
    }
    outb(0xCF9, 0x02); outb(0xCF9, 0x06);                                           /* 2. PCI reset control: reset CPU + hard reset */
    pause_ms(100);
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) { }                         /* 3. keyboard controller pulse */
    outb(0x64, 0xFE);
    pause_ms(100);
    struct { u16 limit; u32 base; } __attribute__((packed)) nul = { 0, 0 };           /* 4. last resort: a triple fault */
    __asm__ volatile("lidt %0; int3" :: "m"(nul));
    for (;;) __asm__ volatile("hlt");
}
#endif
