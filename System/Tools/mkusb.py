#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes a raw, flashable USB/disk image from the built boot image (stage 1 + stage 2 + kernel).

    python3 mkusb.py ProgramData/Cache/boot_image.bin Boot/Images/Auroura0.5-usb.img

The image boots like a hard disk (legacy BIOS / CSM): sector 0 is the boot sector, now with an active
partition entry because many BIOSes refuse a stick that has none. It starts a live session; it does not
need, and cannot yet use, any storage on the stick after boot (no USB mass-storage driver yet).
Write it with:  Linux/macOS  sudo dd if=Auroura0.5-usb.img of=/dev/sdX bs=1M conv=fsync
                Windows      Rufus ("DD Image" mode) or balenaEtcher
"""
import struct, sys
src, dst = sys.argv[1], sys.argv[2]
img = bytearray(open(src, 'rb').read())
assert img[510:512] == b'\x55\xaa', 'not a boot sector'
assert not any(img[446:510]), 'the partition table area of stage 1 is not free'
total = 4096                                     # 2 MiB: room for stage 2 + 512 KiB kernel + slack
assert len(img) <= total * 512
img += bytes(total * 512 - len(img))
entry = bytes([0x80, 0xFE, 0xFF, 0xFF, 0xDA, 0xFE, 0xFF, 0xFF]) + struct.pack('<II', 1, total - 1)   # active, type 0xDA, LBA 1..end
img[446:462] = entry
open(dst, 'wb').write(img)
print('USB image: %d KiB, active partition type 0xDA, boot sector 0x55AA ok' % (len(img) // 1024))
