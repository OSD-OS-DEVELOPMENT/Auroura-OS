/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - x86 platform layer: IDT, PIC, PIT timer, RTC, power, panic */
#include "aurora.h"
#include "arch.h"

typedef struct { u32 edi, esi, ebp, esp, ebx, edx, ecx, eax, int_no, err, eip, cs, eflags; } Regs;
typedef struct __attribute__((packed)) { u16 lo, sel; u8 zero, flags; u16 hi; } IdtEnt;
typedef struct __attribute__((packed)) { u16 limit; u32 base; } IdtPtr;

extern u32 isr_table[48];
static IdtEnt idt[256];
static volatile u32 ticks;

/* ----------------------------------------------------------- timekeeping */
static u64 rdtsc(void)
{
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}

static u64 idle_cycles, last_tsc, last_idle;
static u32 last_sample_tick;
static int cpu_pct_v;

u32 hal_ms(void) { return ticks * 10; }

void hal_wait(void)
{
    u64 a = rdtsc();
    __asm__ volatile("sti; hlt");
    idle_cycles += rdtsc() - a;
}

void hal_sleep_ms(int ms)
{
    u32 end = hal_ms() + (u32)ms;
    while ((s32)(hal_ms() - end) < 0) hal_wait();
}

int hal_cpu_pct(void)
{
    if (ticks - last_sample_tick >= 100 || !last_tsc) {
        u64 now = rdtsc();
        if (last_tsc) {
            u32 t = (u32)((now - last_tsc) >> 12), i = (u32)((idle_cycles - last_idle) >> 12);
            if (!t) t = 1;
            if (i > t) i = t;
            cpu_pct_v = 100 - (int)(i * 100 / t);
        }
        last_tsc = now;
        last_idle = idle_cycles;
        last_sample_tick = ticks;
    }
    return cpu_pct_v;
}

/* ------------------------------------------------------------------- RTC */
static u8 cmos(u8 r) { outb(0x70, r); return inb(0x71); }
static int bcd(int v) { return (v & 15) + (v >> 4) * 10; }

void hal_time(DateTime *d)
{
    int tries = 0;
    while ((cmos(0x0A) & 0x80) && tries++ < 100000) { }
    int sec = cmos(0), min = cmos(2), hour = cmos(4), day = cmos(7), mon = cmos(8), year = cmos(9);
    int b = cmos(0x0B);
    int pm = hour & 0x80;
    hour &= 0x7F;
    if (!(b & 4)) { sec = bcd(sec); min = bcd(min); hour = bcd(hour); day = bcd(day); mon = bcd(mon); year = bcd(year); }
    if (!(b & 2)) { hour %= 12; if (pm) hour += 12; }
    d->sec = sec; d->min = min; d->hour = hour; d->day = day ? day : 1; d->month = mon ? mon : 1;
    d->year = 2000 + year; d->wday = 0;
}

/* ----------------------------------------------------------------- power */
void hal_shutdown(void)
{
    outw(0x604, 0x2000);     /* QEMU i440fx/q35 ACPI */
    outw(0xB004, 0x2000);    /* old QEMU / Bochs */
    outw(0x4004, 0x3400);    /* VirtualBox */
}

u32 hal_pci_read(int bus, int dev, int fn, int reg)
{
    outl(0xCF8, 0x80000000u | (u32)(bus << 16) | (u32)(dev << 11) | (u32)(fn << 8) | (u32)(reg & 0xFC));
    return inl(0xCFC);
}

void hal_reboot(void)
{
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) { }
    outb(0x64, 0xFE);
    IdtPtr nul = { 0, 0 };
    __asm__ volatile("lidt %0; int3" :: "m"(nul));
    for (;;) __asm__ volatile("hlt");
}

static const volatile u32 *bootinfo_ptr(void)
{
    uintptr_t p = 0x600;                    /* written by stage1/stage2 */
    __asm__("" : "+r"(p));                  /* keep GCC from warning about a low constant address */
    return (const volatile u32 *)p;
}

const BootInfo *hal_bootinfo(void)
{
    static BootInfo bi;
    const volatile u32 *r = bootinfo_ptr();
    bi.fb = r[0]; bi.pitch = r[1]; bi.w = r[2]; bi.h = r[3]; bi.bpp = r[4]; bi.flags = r[5]; bi.drive = r[6]; bi.e820n = r[7];
    return &bi;
}

const E820Ent *hal_e820(void)
{
    uintptr_t p = 0x700;
    __asm__("" : "+r"(p));
    return (const E820Ent *)p;
}

void hal_fbinfo(FbInfo *f)
{
    const BootInfo *b = hal_bootinfo();
    f->fb = (void *)(uintptr_t)b->fb;
    f->pitch = (int)b->pitch; f->w = (int)b->w; f->h = (int)b->h; f->bpp = (int)b->bpp;
}

/* ------------------------------------------------------------- exceptions */
static const char *EXC[] = {
    "Divide error", "Debug", "NMI", "Breakpoint", "Overflow", "Bound range", "Invalid opcode",
    "Device not available", "Double fault", "Coprocessor overrun", "Invalid TSS", "Segment not present",
    "Stack fault", "General protection fault", "Page fault", "Reserved", "x87 error", "Alignment check",
    "Machine check", "SIMD error"
};

static void panic(const Regs *r)
{
    if (BB) {
        static const struct { u32 v; const char *n; } CODES[] = {
            { 0, "INTEGER_DIVIDE_BY_ZERO" }, { 6, "INVALID_OPCODE" }, { 8, "DOUBLE_FAULT" }, { 12, "STACK_FAULT" },
            { 13, "GENERAL_PROTECTION_FAULT" }, { 14, "PAGE_FAULT_IN_NONPAGED_AREA" }
        };
        const char *code = "KERNEL_EXCEPTION_NOT_HANDLED";
        for (unsigned k = 0; k < sizeof CODES / sizeof CODES[0]; k++) if (CODES[k].v == r->int_no) code = CODES[k].n;
        char d[96];
        ksnprintf(d, sizeof d, "%s at EIP %08x, error %x", r->int_no < 20 ? EXC[r->int_no] : "exception", r->eip, r->err);
        bsod_draw(code, r->int_no, d, 100, "Press any key to restart.");
        present_full();
    }
    while (inb(0x64) & 1) inb(0x60);
    for (;;) {
        if ((inb(0x64) & 1) && !(inb(0x60) & 0x80)) hal_reboot();
        __asm__ volatile("pause");
    }
}

void isr_handler(Regs *r)
{
    if (r->int_no < 32) { panic(r); return; }
    int irq = (int)r->int_no - 32;
    if (irq == 0) ticks++;
    else if (irq == 1) kbd_irq();
    else if (irq == 12) mouse_irq();
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

/* COM1 @115200 8N1: bring-up log for real hardware and VMs (VirtualBox: Serial Ports > Raw File) */
static void serial_init(void)
{
    outb(0x3F9, 0x00); outb(0x3FB, 0x80); outb(0x3F8, 0x01); outb(0x3F9, 0x00);
    outb(0x3FB, 0x03); outb(0x3FA, 0xC7); outb(0x3FC, 0x0B);
}

void hal_serial_puts(const char *s)
{
    for (; *s; s++) {
        if (*s == '\n') {
            for (int i = 0; i < 20000 && !(inb(0x3FD) & 0x20); i++) { }
            outb(0x3F8, '\r');
        }
        for (int i = 0; i < 20000 && !(inb(0x3FD) & 0x20); i++) { }
        outb(0x3F8, (u8)*s);
    }
}

void arch_init(void)
{
    serial_init();
    /* remap PIC: IRQ0-7 -> 32-39, IRQ8-15 -> 40-47 */
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 0x04); outb(0xA1, 0x02);
    outb(0x21, 0x01); outb(0xA1, 0x01);
    outb(0x21, 0xF8);          /* unmask timer, keyboard, cascade */
    outb(0xA1, 0xEF);          /* unmask mouse (IRQ12) */

    for (int i = 0; i < 48; i++) {
        u32 h = isr_table[i];
        idt[i].lo = (u16)(h & 0xFFFF);
        idt[i].hi = (u16)(h >> 16);
        idt[i].sel = 0x08;
        idt[i].zero = 0;
        idt[i].flags = 0x8E;
    }
    IdtPtr p = { sizeof idt - 1, (u32)(uintptr_t)idt };
    __asm__ volatile("lidt %0" :: "m"(p));

    /* PIT channel 0 @ 100 Hz */
    outb(0x43, 0x36);
    outb(0x40, 11931 & 0xFF);
    outb(0x40, 11931 >> 8);
}
