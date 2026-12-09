Boot
====
Holds the bootloader, startup configuration and recovery tools.

  boot.cfg        startup configuration
  Recovery/       recovery notes
  Images/         boot images placed here by Setup

Boot chain: BIOS -> MBR stage 1 -> stage 2 (VBE + memory map) -> kernel.
The boot code itself lives in the disk's reserved boot area (LBA 0-1031), not in a file.
