# Auroura OS 0.6

A from-scratch x86 operating system: bootloader, kernel, disk and network drivers, filesystem, windowing system,
Setup, accounts with UAC and 18 apps. No libc, no GRUB. Free software under the GPL-3.0-or-later.

Images (built by `bash System/Tools/build.sh iso`, named after the version):
`Boot/Images/Auroura0.5.iso` (install/boot disc) and `Boot/Images/Auroura0.5-usb.img` (flashable USB image, live session).

## Requirements
128 MB RAM (256 recommended), legacy BIOS/CSM, VBE graphics, PS/2 keyboard and mouse (or USB ones emulated as PS/2 by the BIOS).
Install target: an IDE/ATA disk of 256 MB or more. Optional Intel PRO/1000 network adapter.

## Try it
* **VirtualBox:** type Other/Unknown, 128 MB, IDE disk, Intel PRO/1000 MT Desktop (NAT), PS/2 mouse, ISO in the drive. Or run
  `VirtualMachines/VirtualBox/create-vm.sh`. QEMU and VMware launchers are in `VirtualMachines/`.
* **Laptop:** write `Auroura0.5-usb.img` to a USB stick, see `Boot/Recovery/laptop.txt` (BIOS settings, what works, what to report).

## What is new in 0.6 (from real-hardware testing on a Dell Wyse)
* Video mode: the most pixels win (1366x768 / 1280x720 / 1024x768 before 800x600), then 32, 24, 16-bit colour. RGB565 supported.
* The screen is updated through a shadow copy in cached RAM: only changed blocks are written to video memory.
* Boot screen: black, centered logo, white ring that grows, shrinks and rotates (at least 3 s).
* Real restart (ACPI reset register, 0xCF9, keyboard controller, triple fault) and real shutdown (ACPI `_S5_`).
* Keyboard LED handshake fixed (the stuck Caps Lock LED); mouse wheel: IntelliMouse and 5-button knock, ID logged in dmesg.
* Wallpaper fixed above 1280x1024; file-type icons; `.adm` Device Management files; working memory moved above 1 MB.

## What is in 0.6
* **Copy and paste:** a system text clipboard. Every text field and the Terminal support select-all, Shift+arrows, Ctrl+C/X/V;
  Notes has full selection (keyboard and mouse drag); Files cuts, copies and pastes files and whole folders.
* **HID layer:** parses any HID report descriptor and turns keyboard, wheel-mouse and absolute-pointer (tablet) reports into input,
  with key repeat. It needs a transport (USB, I2C, Bluetooth) to receive reports, and there is none yet: see Limits.
  Hardened PS/2 driver with a polling fallback for real laptops. Terminal: `lspci`, `lsusb`, `hid`, `dmesg`.
* **Lumi:** better matching, and an opt-in AI mode (Gemini, OpenAI-style, Anthropic) through a relay you run: `Boot/Recovery/lumi-ai.txt`.
* **Updates:** Settings > Updates checks a GitHub release (source is a setting), downloads the ISO into System/Updates and runs the
  AROUCODE check; a file that fails is deleted. `Boot/Recovery/updates.txt`. Newer install media offers "Update now" at boot.
* **Apps:** Files, Notes, Terminal, Settings, Lumi, Astro Store, plus installable Calculator, Paint, Monitor, Snake, Clock,
  Calendar, 2048, Tasks and the new Minesweeper, Tic-Tac-Toe (unbeatable), Pomodoro and Unit Converter.
* **Safety:** accounts, UAC, SYSTEM-only /System and /Boot, blue stop screen, Automatic Repair, reserved files
  (CON, NUL, OSDATA, SYSTEMCOMP), hidden developer commands: `Boot/Recovery/dev-commands.txt`.
* **Customize:** theme, accent, wallpaper, transparency, rounding, taskbar alignment, 12/24 h clock with seconds, pointer speed,
  natural scrolling, update source, relay addresses, animations, auto-lock, UAC.

## Limits (be aware)
* **No USB host driver:** USB keyboards/mice work only where the BIOS emulates PS/2; USB drives, USB HID devices and Bluetooth need
  xHCI/EHCI drivers that are not written. **No Wi-Fi** (chipset drivers and firmware), **no HTTPS** (no TLS), **no battery or ACPI
  power-off**, **no AHCI/NVMe** (laptops often have only these), **no UEFI** boot.
* GitHub and AI services are HTTPS-only, so updates and Lumi AI go through plain-HTTP relays (`System/Tools/update-relay.py`,
  `ai-relay.py`). Update checks prove integrity (SHA-256 and structure), not authorship: there is no signing key yet.
* Verified on the host simulator and a boot-code emulator only. **Nothing has been booted on real hardware or in a real VM here.**
* Memory: image + BSS must stay under ~496 KB (stage 1 loads below 640 KB); about 8 KB are left. More apps need either more
  compression or a loader that places the kernel above 1 MB.

## Build and test
`bash System/Tools/build.sh iso` (gcc -m32, binutils, Python 3 with Pillow and numpy; `CROSS=i686-elf-` for a cross toolchain).
`bash System/Tools/test.sh` runs everything under ASan/UBSan: unit tests, boot chain, installer, accounts, network, updates,
clipboard, HID fuzzing, apps, Lumi AI, repair flows.

## License
GNU General Public License v3.0 or later (`LICENSE`). Bundled fonts keep their SIL Open Font License 1.1 (`ProgramData/Fonts`).
