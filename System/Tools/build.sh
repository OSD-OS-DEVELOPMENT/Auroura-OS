#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Auroura build driver (bash: handles the space in "Program Files").
#   build.sh sim [out]   host simulator (ASan/UBSan)     build.sh kernel   boot images
#   build.sh iso         setup ISO                        build.sh test     everything + tests
set -eo pipefail
# Cross toolchain (e.g. Windows/MSYS2, macOS):  CROSS=i686-elf- System/Tools/build.sh iso
CROSS=${CROSS:-}
CC_K=${CROSS}gcc; LD_K=${CROSS}ld; OBJCOPY_K=${CROSS}objcopy; SIZE_K=${CROSS}size
M32=-m32; [ -n "$CROSS" ] && M32=
cd "$(dirname "$0")/../.."
ROOT=$PWD
C=ProgramData/Cache
OBJ=$C/obj
VER=$(sed -n 's/.*#define OS_VERSION "\(.*\)".*/\1/p' System/Include/aurora.h)
ISO=Boot/Images/Auroura$VER.iso            # images are named after the version: Auroura0.5.iso
USBIMG=Boot/Images/Auroura$VER-usb.img
CFLAGS_K=($M32 -std=gnu11 -O2 -ISystem/Include -ffreestanding -fno-pic -fno-pie -fno-stack-protector
          -fno-asynchronous-unwind-tables -fno-unwind-tables -mno-sse -mno-mmx -mno-80387 -mgeneral-regs-only
          -Wall -Wextra -Wno-unused-parameter)
COMMON=(System/Kernel/util.c System/Kernel/sha256.c System/FileSystem/fs.c System/Drivers/net.c System/FileSystem/afs.c System/FileSystem/accounts.c System/Shell/uac.c System/Shell/bsod.c System/Shell/devcmd.c System/Shell/devinfo.c System/Drivers/hid.c System/Shell/clip.c System/Shell/lumiai.c System/Shell/update.c System/Shell/gfx.c System/Shell/wm.c
        System/Shell/ui.c System/Shell/shell.c System/Shell/setup.c System/Shell/apps.c
        System/Assets/assets.c System/Assets/lzss.c System/Assets/tree_data.c)
APPS=("Program Files"/*/app_*.c WindowsApps/*/app_*.c)
KONLY=(System/Kernel/arch.c System/Kernel/acpi.c System/Kernel/kmain.c System/Drivers/input.c System/Drivers/ata.c System/Drivers/e1000.c)
VBE_MAXW=${VBE_MAXW:-1366}; VBE_MAXH=${VBE_MAXH:-800}       # widest/tallest mode stage 2 will pick (override with env vars)

gen() {
  python3 System/Tools/embed_tree.py > System/Assets/tree_data.c
}

sim() {
  gen
  SAN="-fsanitize=address,undefined"
  echo 'int main(void){return 0;}' > $C/san.c
  gcc $SAN -o $C/san.out $C/san.c 2>/dev/null || { echo "(sanitizers unavailable: building the simulator without them)"; SAN=""; }
  gcc -O1 -g -Wall -Wextra -Wno-unused-parameter -DHOST -ISystem/Include $SAN \
      -o "${1:-$C/sim}" "${COMMON[@]}" "${APPS[@]}" System/Tools/sim.c
}

kernel() {
  gen
  mkdir -p "$OBJ"
  rm -f "$OBJ"/*.o
  B=Boot/BIOS
  $CC_K $M32 -c $B/boot.S -o $C/stage1.o
  $LD_K -m elf_i386 -Ttext 0x7C00 --oformat binary -o $C/stage1.bin $C/stage1.o
  [ "$(stat -c%s $C/stage1.bin)" = 512 ] || { echo "stage1 must be 512 bytes"; exit 1; }
  $CC_K $M32 -c $B/stage2.S -o $C/stage2.o -DVBE_MAXW=$VBE_MAXW -DVBE_MAXH=$VBE_MAXH
  $LD_K -m elf_i386 -Ttext 0x7E00 --oformat binary -o $C/stage2.bin $C/stage2.o
  s=$(stat -c%s $C/stage2.bin); echo "stage2: $s bytes"
  [ "$s" -le 2048 ] || { echo "stage2 too big"; exit 1; }
  truncate -s 2048 $C/stage2.bin
  (cd $C && $OBJCOPY_K -I binary -O elf32-i386 -B i386 stage1.bin obj/stage1_bin.o && $OBJCOPY_K -I binary -O elf32-i386 -B i386 stage2.bin obj/stage2_bin.o)
  $CC_K $M32 -c System/Kernel/entry.S -o $OBJ/entry.o
  n=0
  for f in "${COMMON[@]}" "${APPS[@]}" "${KONLY[@]}"; do
    n=$((n+1)); $CC_K "${CFLAGS_K[@]}" -c "$f" -o "$OBJ/$(printf %02d $n)_$(basename "$f" .c).o"
  done
  $LD_K -m elf_i386 -nostdlib -T System/Kernel/linker.ld -o $C/kernel.elf $OBJ/entry.o $OBJ/*_bin.o $(ls $OBJ/[0-9]*.o)
  $OBJCOPY_K -O binary $C/kernel.elf $C/kernel.bin
  s=$(stat -c%s $C/kernel.bin); p=$(( (s+511)/512*512 )); truncate -s $p $C/kernel.bin
  bss=$($SIZE_K -A $C/kernel.elf | awk '/\.bss/ {print $2}')
  echo "kernel: $s bytes + $bss bss"
  [ $p -le 524288 ] || { echo "kernel image is $p bytes: stage 1 loads at most 512 KB (see README: memory budget)"; exit 1; }
  [ $p -le 458752 ] || { echo "kernel image is $p bytes: it must stay below 0x80000 so the stack at 0x9F000 has room"; exit 1; }
  [ $bss -le 3145728 ] || { echo "BSS is $bss bytes: it must stay under 3 MiB (the heap starts at 4 MiB)"; exit 1; }
  # boot image: [stage1 512][stage2 2048][pad to 4096][kernel padded to 512 KB]
  python3 - <<PY
import sys
C="$C"
b=open(C+"/stage1.bin","rb").read(); s2=open(C+"/stage2.bin","rb").read(); k=open(C+"/kernel.bin","rb").read()
img=b+s2; img+=bytes(4096-len(img)); img+=k; img+=bytes(4096+512*1024-len(img))
open(C+"/boot_image.bin","wb").write(img)
PY
  echo "boot image: $(stat -c%s $C/boot_image.bin) bytes"
}

iso() {
  kernel
  S=$C/iso; rm -rf "$S"
  mkdir -p "$S/Boot" "$S/System/Kernel" "$S/Users"
  cp -r Boot/Config/. "$S/Boot/"; cp -r Boot/Recovery "$S/Boot/"
  cp $C/boot_image.bin "$S/Boot/auroura-boot.img"
  cp -r System/Manifests/. "$S/System/"; cp $C/kernel.bin "$S/System/Kernel/auroura.kernel"
  mkdir -p "$S/Program Files"; for d in "Program Files"/*/; do n=$(basename "$d"); mkdir -p "$S/Program Files/$n"; cp "$d/manifest.txt" "$S/Program Files/$n/"; done
  cp -r WindowsApps "$S/WindowsApps"; find "$S/WindowsApps" -name "*.c" -delete
  mkdir -p "$S/ProgramData"; cp -r ProgramData/Fonts ProgramData/Shared "$S/ProgramData/"
  cp -r Users/Default "$S/Users/Default"
  cp -r VirtualMachines "$S/VirtualMachines"
  cp README.txt "$S/README.txt" 2>/dev/null || true
  find "$S" -name .gitkeep -delete                 # Git placeholders are not part of the installed system
  rm -f Boot/Images/*.iso Boot/Images/*.img      # never leave an older version lying around
  python3 System/Tools/mkiso.py "$S" Boot/auroura-boot.img $ISO AUROURA_SETUP
  python3 System/Tools/mkusb.py $C/boot_image.bin $USBIMG
}

case "$1" in
  iso) iso ;;
  sim) sim "$2" ;;
  usb) kernel; python3 System/Tools/mkusb.py $C/boot_image.bin $USBIMG ;;
  kernel) kernel ;;
  *) echo "usage: build.sh sim|kernel|iso|test"; exit 1 ;;
esac
