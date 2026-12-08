# Aurora OS 0.4

A from-scratch x86 operating system: bootloader, kernel, disk driver, filesystem, network stack, windowing system,
Setup, accounts with UAC, and 14 apps. No libc, no GRUB. Code is MIT, fonts are OFL.

![Desktop](Users/Public/Pictures/02-start-menu.png)

## Requirements
RAM **128 MB** minimum (256 MB recommended) - disk **256 MB+** on an **IDE** controller (Setup accepts 64 MB+) - legacy BIOS -
VBE 1024x768 32-bit - PS/2 keyboard/mouse - optional Intel PRO/1000 (e1000) network adapter.

## Install in VirtualBox (use `Boot/Images/aurora-setup.iso`)
1. New VM: Type **Other**, Version **Other/Unknown**, **128 MB** RAM, EFI **off**.
2. 2 GB disk on an **IDE** controller (PIIX4). Network: **Intel PRO/1000 MT Desktop (NAT)**. Pointing device: **PS/2 Mouse**.
3. ISO in the optical drive, start, **Install now**. Setup runs **once**: next time you boot the ISO on an installed disk it offers
   *Start Aurora*, *Repair* (rewrites the boot area, keeps your files) or *Reinstall*.

Or run `VirtualMachines/VirtualBox/create-vm.sh`. QEMU and VMware launchers are in `VirtualMachines/`.
If VirtualBox itself aborts on start (`E_FAIL`) that happens before Aurora runs; check host virtualization conflicts. For boot
problems, attach a serial port to a file (the script does) and read `serial.log`: the kernel logs every boot step to COM1.

## Accounts, UAC and the permission levels
* **Standard** < **Administrator** < **SYSTEM**. Admins are asked before every system change (UAC "Yes/No"); standard users must
  type an admin's password. Terminal: `sudo`. Settings > Accounts adds, removes and re-roles accounts (UAC-guarded).
* Only **SYSTEM** may change `/System` and `/Boot` (kernel, boot config, drivers). Nobody else can, even an elevated admin.
* **Getting SYSTEM** takes deliberate steps (Developer mode + `sudo psexec -s` + a one-time code + a confirmation phrase). See
  `Boot/Recovery/dev-commands.txt`.
* Deleting is real: files are wiped from the disk slot, and deleting the kernel image zeroes it. Deleting a critical system file
  while SYSTEM shows the **blue stop screen**; the next start runs **Automatic Repair**, which restores missing system files.
  If the kernel itself is gone, the boot loader says so and you use the setup disc > Repair.
* More safety: 5 wrong passwords = 30 s lockout, idle auto-lock, firewall, start-up integrity check.

## Internet
Intel e1000 driver + DHCP, ARP, DNS, ICMP, TCP, HTTP. Terminal: `ifconfig`, `ping`, `nslookup`, `curl http://...`; Settings > Network.
**No TLS yet, so no HTTPS.** Verified against a simulated network only; not yet on a real NIC.

## Apps
Files, Notes, Terminal, Settings, Lumi (offline assistant: maths, units, timers, installs apps through UAC, follow-up chips),
Astro Store, and installable: Calculator, Paint, Monitor, Snake, Clock, Calendar, 2048, Tasks.
**Astro key** (Windows/Super key) or Ctrl+Esc opens Start. Animations everywhere (Settings > Personalization to turn off).
Caps/Num/Scroll Lock LEDs now light up.

## Build and test
`System/Tools/build.sh iso` (gcc -m32, binutils, Python 3). On Windows/macOS use a cross toolchain: `CROSS=i686-elf- ...`.
`System/Tools/test.sh` runs everything; the scripts assert real outcomes (a missed click now fails the test).

## Verified here, and not
Verified on the host: GUI, installer, reboot persistence, accounts/UAC/permissions, SYSTEM unlock, stop screen, repair, deletion
and kernel destruction, networking against a simulated network, boot loaders by emulating their machine code for hard-disk and ISO
boot. **Not verified: a boot in real VirtualBox/VMware/QEMU or on hardware** (ATA, PS/2 init, e1000 and BIOS video are untested).
Changes are written to disk within 3 seconds, immediately on lock/shutdown or `sync`.

## Memory budget (important)
Stage 1 loads the kernel below the 640 KB line, so image + BSS must stay under ~490 KB (now ~490 KB; enforced by the build).
More apps need asset compression or a loader that places the kernel above 1 MB. That is the next engineering task.

## Roadmap
Compressed assets / high-memory kernel - AHCI/NVMe - USB - UEFI - HTTPS - ACPI power-off - more games and productivity apps.
