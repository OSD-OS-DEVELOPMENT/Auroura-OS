/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - PCI device list (what hardware is in this computer). Shared by the kernel and the simulator. */
#include "aurora.h"

static PciDev devs[64];
static int ndev;

int pci_scan(void)
{
    ndev = 0;
    for (int bus = 0; bus < 32; bus++)
        for (int d = 0; d < 32; d++) {
            u32 id0 = hal_pci_read(bus, d, 0, 0);
            if ((id0 & 0xFFFF) == 0xFFFF) continue;
            int multi = (hal_pci_read(bus, d, 0, 0x0C) >> 16) & 0x80;
            for (int fn = 0; fn < (multi ? 8 : 1) && ndev < 64; fn++) {
                u32 id = hal_pci_read(bus, d, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) continue;
                u32 cl = hal_pci_read(bus, d, fn, 8);
                PciDev *p = &devs[ndev++];
                p->bus = (u8)bus; p->dev = (u8)d; p->fn = (u8)fn;
                p->vendor = (u16)id; p->device = (u16)(id >> 16);
                p->cls = (u8)(cl >> 24); p->sub = (u8)(cl >> 16); p->pif = (u8)(cl >> 8);
            }
        }
    return ndev;
}

int pci_count(void) { return ndev; }
const PciDev *pci_get(int i) { return i >= 0 && i < ndev ? &devs[i] : 0; }

const char *pci_vendor(u16 v)
{
    switch (v) {
    case 0x8086: return "Intel";   case 0x1022: return "AMD";      case 0x1002: return "AMD/ATI";   case 0x10DE: return "NVIDIA";
    case 0x10EC: return "Realtek"; case 0x14E4: return "Broadcom"; case 0x168C: return "Qualcomm Atheros"; case 0x1969: return "Atheros";
    case 0x8087: return "Intel";   case 0x1B36: return "QEMU";     case 0x1234: return "QEMU/Bochs"; case 0x80EE: return "VirtualBox";
    case 0x15AD: return "VMware";  case 0x1AF4: return "virtio";   case 0x144D: return "Samsung";  case 0x1179: return "Toshiba";
    case 0x1344: return "Micron";  case 0x1C5C: return "SK hynix"; case 0x2646: return "Kingston"; case 0x2C0F: return "Phison";
    }
    return "";
}

const char *pci_class(const PciDev *p)
{
    int c = p->cls << 8 | p->sub;
    switch (c) {
    case 0x0C03: return p->pif == 0x30 ? "USB xHCI controller" : p->pif == 0x20 ? "USB EHCI controller" : p->pif == 0x10 ? "USB OHCI controller" : p->pif == 0x00 ? "USB UHCI controller" : "USB controller";
    case 0x0106: return p->pif == 1 ? "SATA AHCI controller" : "SATA controller";
    case 0x0101: return "IDE controller";   case 0x0108: return "NVMe controller";  case 0x0180: return "Storage controller";
    case 0x0200: return "Ethernet";         case 0x0280: return "Network (Wi-Fi?)"; case 0x0300: return "VGA display";   case 0x0302: return "3D controller";
    case 0x0380: return "Display";          case 0x0401: return "Audio";             case 0x0403: return "HD Audio";
    case 0x0600: return "Host bridge";      case 0x0601: return "ISA/LPC bridge";    case 0x0604: return "PCI bridge";     case 0x0680: return "Bridge";
    case 0x0C05: return "SMBus";            case 0x0C80: return "Serial bus";        case 0x1180: return "Signal processing";
    case 0x0D11: return "Bluetooth";        case 0x0700: return "Serial port";       case 0x0780: return "Communication";  case 0x0880: return "System peripheral";
    }
    return "Other";
}
