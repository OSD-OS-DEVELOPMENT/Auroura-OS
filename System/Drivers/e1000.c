/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Intel PRO/1000 (e1000 / 82540EM family) network driver.
 * This is the adapter VirtualBox ("Intel PRO/1000 MT Desktop"), QEMU (-device e1000) and VMware emulate.
 * Polled: no interrupts, 32 RX and 8 TX descriptors. */
#include "aurora.h"
#include "arch.h"

typedef struct { u32 lo, hi; u16 len, csum; u8 status, err; u16 special; } RxD;
typedef struct { u32 lo, hi; u16 len; u8 cso, cmd, status, css; u16 special; } TxD;
#define NRX 32
#define NTX 8

static volatile u8 *mmio;
static int inited, present;
static u8 mac[6];
static RxD *rx;
static TxD *tx;
static u8 *rxbuf[NRX], *txbuf[NTX];
static int rx_cur, tx_cur;

static u32 pci_read(int bus, int dev, int fn, int reg)
{
    outl(0xCF8, 0x80000000u | (u32)(bus << 16) | (u32)(dev << 11) | (u32)(fn << 8) | (u32)(reg & 0xFC));
    return inl(0xCFC);
}
static void pci_write(int bus, int dev, int fn, int reg, u32 v)
{
    outl(0xCF8, 0x80000000u | (u32)(bus << 16) | (u32)(dev << 11) | (u32)(fn << 8) | (u32)(reg & 0xFC));
    outl(0xCFC, v);
}
static u32 rd(u32 r) { return *(volatile u32 *)(mmio + r); }
static void wr(u32 r, u32 v) { *(volatile u32 *)(mmio + r) = v; }

static void *align(void *p, uintptr_t a) { return (void *)(((uintptr_t)p + a - 1) & ~(a - 1)); }

static void probe(void)
{
    if (inited) return;
    inited = 1;
    static const u16 IDS[] = { 0x100E, 0x100F, 0x1004, 0x1008, 0x100C, 0x1010, 0x1011, 0x1026, 0x1027 };
    for (int bus = 0; bus < 4 && !present; bus++)
        for (int dev = 0; dev < 32 && !present; dev++) {
            u32 id = pci_read(bus, dev, 0, 0);
            if ((id & 0xFFFF) != 0x8086) continue;
            int ok = 0;
            for (unsigned k = 0; k < sizeof IDS / sizeof IDS[0]; k++) if ((id >> 16) == IDS[k]) ok = 1;
            if (!ok) continue;
            pci_write(bus, dev, 0, 4, pci_read(bus, dev, 0, 4) | 7);          /* I/O, memory, bus master */
            u32 bar0 = pci_read(bus, dev, 0, 0x10);
            if (bar0 & 1) continue;
            mmio = (volatile u8 *)(uintptr_t)(bar0 & ~0xFu);
            klog("e1000: %04x at pci %d:%d, mmio %08x", (int)(id >> 16), bus, dev, bar0 & ~0xFu);
            wr(0x0000, rd(0x0000) | (1u << 26));                                  /* reset */
            hal_sleep_ms(20);
            wr(0x00D8, 0xFFFFFFFFu);                                               /* no interrupts */
            wr(0x0000, rd(0x0000) | (1u << 6));                                    /* set link up */
            u32 ral = rd(0x5400), rah = rd(0x5404);
            if (!ral && !(rah & 0xFFFF)) {                                         /* read the EEPROM */
                for (int i = 0; i < 3; i++) {
                    wr(0x0014, 1u | ((u32)i << 8));
                    for (int t = 0; t < 100000 && !(rd(0x0014) & (1u << 4)); t++) { }
                    u32 w = rd(0x0014) >> 16;
                    mac[i * 2] = (u8)w; mac[i * 2 + 1] = (u8)(w >> 8);
                }
            } else {
                mac[0] = (u8)ral; mac[1] = (u8)(ral >> 8); mac[2] = (u8)(ral >> 16); mac[3] = (u8)(ral >> 24);
                mac[4] = (u8)rah; mac[5] = (u8)(rah >> 8);
            }
            wr(0x5400, (u32)mac[0] | (u32)mac[1] << 8 | (u32)mac[2] << 16 | (u32)mac[3] << 24);
            wr(0x5404, (u32)mac[4] | (u32)mac[5] << 8 | (1u << 31));
            for (int i = 0; i < 128; i++) wr(0x5200 + (u32)i * 4, 0);
            rx = align(kalloc(NRX * 16 + 128), 128);
            tx = align(kalloc(NTX * 16 + 128), 128);
            for (int i = 0; i < NRX; i++) { rxbuf[i] = kalloc(2048); rx[i].lo = (u32)(uintptr_t)rxbuf[i]; }
            for (int i = 0; i < NTX; i++) { txbuf[i] = kalloc(2048); tx[i].status = 1; }
            wr(0x2800, (u32)(uintptr_t)rx); wr(0x2804, 0); wr(0x2808, NRX * 16); wr(0x2810, 0); wr(0x2818, NRX - 1);
            wr(0x0100, (1u << 1) | (1u << 15) | (1u << 26));                       /* EN, broadcast accept, strip CRC */
            wr(0x3800, (u32)(uintptr_t)tx); wr(0x3804, 0); wr(0x3808, NTX * 16); wr(0x3810, 0); wr(0x3818, 0);
            wr(0x0400, (1u << 1) | (1u << 3) | (0x10u << 4) | (0x40u << 12));      /* EN, pad short, CT, COLD */
            wr(0x0410, 0x0060200Au);
            present = 1;
        }
    if (!present) klog("e1000: no adapter found");
}

int hal_nic_present(void) { probe(); return present; }
void hal_nic_mac(u8 *m) { memcpy(m, mac, 6); }
const char *hal_nic_name(void) { return "Intel PRO/1000 (e1000)"; }

int hal_nic_send(const void *frame, int len)
{
    if (!present || len > 1514) return -1;
    TxD *d = &tx[tx_cur];
    for (int t = 0; t < 100000 && !(d->status & 1); t++) { }
    if (!(d->status & 1)) return -1;
    memcpy(txbuf[tx_cur], frame, (size_t)len);
    d->lo = (u32)(uintptr_t)txbuf[tx_cur]; d->hi = 0; d->len = (u16)len;
    d->cmd = 0x0B;                                         /* EOP | IFCS | RS */
    d->status = 0;
    tx_cur = (tx_cur + 1) % NTX;
    wr(0x3818, (u32)tx_cur);
    return 0;
}

int hal_nic_recv(void *buf, int cap)
{
    if (!present) return 0;
    RxD *d = &rx[rx_cur];
    if (!(d->status & 1)) return 0;
    int n = d->len < cap ? d->len : cap;
    memcpy(buf, rxbuf[rx_cur], (size_t)n);
    d->status = 0;
    wr(0x2818, (u32)rx_cur);
    rx_cur = (rx_cur + 1) % NRX;
    return n;
}
