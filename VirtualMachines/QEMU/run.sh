#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# First run: install from the ISO onto a new 2 GB virtual disk (IDE).
#   ./run.sh install      then      ./run.sh      to boot the installed system
DISK=auroura-disk.img
ISO=${ISO:-../../Boot/Images/Auroura0.5.iso}
[ -f "$DISK" ] || qemu-img create -f raw "$DISK" 2G
if [ "$1" = install ]; then
  exec qemu-system-i386 -m 128 -boot d -cdrom "$ISO" -drive file="$DISK",format=raw,if=ide -rtc base=localtime -device e1000,netdev=n0 -netdev user,id=n0
fi
exec qemu-system-i386 -m 128 -drive file="$DISK",format=raw,if=ide -rtc base=localtime -device e1000,netdev=n0 -netdev user,id=n0
