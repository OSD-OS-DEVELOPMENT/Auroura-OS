#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Full host-side verification: build, unit tests, boot-chain emulation (HDD + ISO),
# and the installer + reboot + persistence flow under ASan/UBSan.
set -eo pipefail
cd "$(dirname "$0")/../.."
C=ProgramData/Cache
VER=$(sed -n 's/.*#define OS_VERSION "\(.*\)".*/\1/p' System/Include/aurora.h)
ISO=Boot/Images/Auroura$VER.iso            # images are named after the version: Auroura0.5.iso
USBIMG=Boot/Images/Auroura$VER-usb.img
./System/Tools/build.sh iso | grep -E "kernel:|ISO:|verify"
./System/Tools/build.sh sim $C/sim
echo "--- input drivers"
sed 's#"arch.h"#"fake/fake_arch.h"#; s#__asm__ volatile("cli");##; s#__asm__ volatile("sti");##' System/Drivers/input.c > System/Tests/input_patched.c
gcc -O0 -DHOST -ISystem/Tests -ISystem/Include -o $C/input_test System/Tests/input_test.c System/Kernel/util.c 2>/dev/null || { echo "FAILED: input test did not build"; exit 1; }
$C/input_test || { echo "FAILED: input tests"; exit 1; }
echo "--- ACPI table parser"
gcc -O0 -g -fsanitize=address,undefined -DHOST -ISystem/Include -w -o $C/acpi_test System/Tests/acpi_test.c System/Kernel/acpi.c System/Kernel/util.c 2>/dev/null || { echo "FAILED: acpi test did not build"; exit 1; }
$C/acpi_test || { echo "FAILED: acpi tests"; exit 1; }
echo "--- boot chain (hard disk + ISO)"
python3 System/Tools/bootcheck.py $C/boot_image.bin $C/stage1.bin $C/stage2.bin $ISO
echo "--- flashable USB image boots through the same chain"
python3 System/Tools/bootcheck.py $USBIMG $C/stage1.bin $C/stage2.bin $ISO | grep -E "^HDD" | head -2
python3 - <<EOF
import struct
d = open("$USBIMG", "rb").read()
assert d[510:512] == b"\x55\xaa" and d[446] == 0x80 and d[450] == 0xDA, "no active partition entry"
assert struct.unpack("<II", d[454:462]) == (1, 4095)
assert len(d) == 4096 * 512 and d[4096:4096 + 8] != bytes(8), "image size / kernel position"
print("USB image: 2 MiB, active partition (0xDA), 0x55AA, kernel at LBA 8: OK")
EOF
echo "--- installer (boots as CD), reboot from disk, persistence"
rm -f $C/disk.img
$C/sim System/Tests/scripts/setup.txt cd $C/disk.img 2>$C/setup.log || { cat $C/setup.log; exit 1; }
python3 - <<PY
d=open("$C/disk.img","rb").read(3100*512)
assert d[510:512]==b"\x55\xaa" and d[446+4]==0xDA, "MBR/partition"
assert d[2048*512:2048*512+8]==b"AURORAFS", "superblock"
assert d[8*512:8*512+16]!=bytes(16), "kernel not written"
print("disk: MBR + partition (type 0xDA) + kernel + AurouraFS superblock OK")
PY
for t in boot2 boot3; do $C/sim System/Tests/scripts/$t.txt hdd $C/disk.img 2>$C/$t.log || { cat $C/$t.log; echo "FAILED: $t"; exit 1; }; done
echo "reboot + login + persistence: OK"
echo "--- network stack (DHCP, ARP, DNS, ping, HTTP)"
$C/sim System/Tests/scripts/net.txt hdd 2>$C/net.log || { cat $C/net.log; echo "FAILED: net"; exit 1; }
echo "--- SYSTEM unlock, critical files, stop screen, Automatic Repair"
$C/sim System/Tests/scripts/system_live.txt hdd 2>$C/sys.log || { cat $C/sys.log; echo "FAILED: system_live"; exit 1; }
cp $C/disk.img $C/disk_kill.img
for t in system_a system_b; do $C/sim System/Tests/scripts/$t.txt hdd $C/disk.img 2>$C/$t.log || { cat $C/$t.log; echo "FAILED: $t"; exit 1; }; done
echo "--- hidden DEV/ commands and reserved file names (CON, NUL, OSDATA, SYSTEMCOMP)"
$C/sim System/Tests/scripts/dev.txt hdd 2>$C/dev.log || { cat $C/dev.log; echo "FAILED: dev"; exit 1; }
for t in curse1 curse_boot curse_boot curse_boot curse_repair curse_clean; do $C/sim System/Tests/scripts/$t.txt hdd $C/disk.img 2>$C/$t.log || { cat $C/$t.log; echo "FAILED: $t"; exit 1; }; done
echo "reserved file: 3 blue-screen boots (10-15 s after sign-in), then Startup Repair deletes it, then normal boot: OK"
echo "--- clipboard and HID"
$C/sim System/Tests/scripts/clip.txt hdd 2>$C/clip.log || { cat $C/clip.log; echo "FAILED: clipboard"; exit 1; }
echo "clipboard: terminal clip/paste, text fields (select all, shift+arrows, copy, cut, paste), Notes selection, folder copy: OK"
$C/sim System/Tests/scripts/hid.txt hdd 2>$C/hid.log || { cat $C/hid.log; echo "FAILED: hid"; exit 1; }
for seed in 11 12 13 14; do printf 'wait 300\nhid_fuzz %d\n' $seed > $C/hf.txt; $C/sim $C/hf.txt hdd 2>$C/hf.log || { cat $C/hf.log; echo "FAILED: hid fuzz $seed"; exit 1; }; done
echo "HID: keyboard (shift, repeat, report ids), wheel mouse, absolute tablet, 12000 fuzzed descriptors under ASan/UBSan: OK"
echo "--- new apps (Minesweeper, Tic-Tac-Toe, Pomodoro, Converter)"
$C/sim System/Tests/scripts/apps_new.txt hdd 2>$C/apps_new.log || { cat $C/apps_new.log; echo "FAILED: new apps"; exit 1; }
for app in Minesweeper Tic-Tac-Toe Pomodoro Converter; do for seed in 3 4; do
  printf 'wait 600\nkey enter\nkey enter\nwait 800\nkey alt+f4\nwait 300\ninstall_apps\nkey win\nwait 300\ntype %s\nkey enter\nwait 500\nfuzz 400 %d\n' "$app" $seed > $C/af.txt
  $C/sim $C/af.txt hdd 2>$C/af.log || { cat $C/af.log; echo "FAILED: fuzz $app"; exit 1; }
done; done
echo "new apps: logic self-tests (mine layout/flood fill/win-lose, unbeatable AI over every human move, pomodoro cycle, 14 conversions incl. 32-bit overflow cases), UI smoke, fuzz under ASan/UBSan: OK"
echo "--- Lumi AI and the relay tools"
$C/sim System/Tests/scripts/ai.txt hdd 2>$C/ai.log || { cat $C/ai.log; echo "FAILED: lumi ai"; exit 1; }
echo "Lumi AI: opt-in, on-device skills stay local, 'ask' forces AI, relay errors/rate limit explained: OK"
python3 - <<EOF
import os, subprocess, sys, time, urllib.request, urllib.error
env = dict(os.environ, AI_PROVIDER="mock")
p = subprocess.Popen([sys.executable, "System/Tools/ai-relay.py", "--bind", "127.0.0.1", "--port", "18090"], env=env, stdout=subprocess.DEVNULL)
time.sleep(1)
try:
    r = urllib.request.urlopen("http://127.0.0.1:18090/ask?q=hello+world&h=context")
    assert r.status == 200 and b"hello world" in r.read(), "relay did not answer"
    try: urllib.request.urlopen("http://127.0.0.1:18090/ask"); raise SystemExit("missing q must fail")
    except urllib.error.HTTPError as e: assert e.code == 400
    try: urllib.request.urlopen("http://127.0.0.1:18090/other"); raise SystemExit("unknown path must fail")
    except urllib.error.HTTPError as e: assert e.code == 404
    long = urllib.request.urlopen("http://127.0.0.1:18090/ask?q=" + "x" * 500).read()
    assert len(long) <= 600 + 20 and all(32 <= c < 127 for c in long), "answer must be short ASCII"
finally:
    p.terminate()
print("ai-relay.py (mock provider): answers, rejects bad requests, clamps the question and the reply: OK")
EOF
echo "--- screen presenter and .adm files"
$C/sim System/Tests/scripts/present.txt hdd 2>$C/present.log || { cat $C/present.log; echo "FAILED: presenter"; exit 1; }
echo "presenter: only changed blocks reach video memory, and the screen always equals the back buffer: OK"
$C/sim System/Tests/scripts/adm.txt hdd 2>$C/adm.log || { cat $C/adm.log; echo "FAILED: adm"; exit 1; }
echo ".adm files: notice on creation, SYSTEM-terminal enrollment, file-type icons: OK"
echo "--- software updates"
mkdir -p $C/upd && python3 System/Tests/make_update_isos.py $C/upd $C/boot_image.bin >/dev/null
$C/sim System/Tests/scripts/sha.txt hdd 2>$C/sha.log || { cat $C/sha.log; echo "FAILED: sha256"; exit 1; }
$C/sim System/Tests/scripts/updates.txt hdd 2>$C/upd.log || { cat $C/upd.log; echo "FAILED: updates"; exit 1; }
echo "check / compare / download / AROUCODE accept + reject (checksum, signature, version, size), offline, rate limit, 404, 500, no ISO: OK"
$C/sim System/Tests/scripts/upd_disk.txt hdd $C/disk.img 2>$C/ud.log || { cat $C/ud.log; echo "FAILED: upd_disk"; exit 1; }
python3 - <<EOF
d=open("$C/disk.img","rb")
d.seek((8192*512)+16*2048)
s=d.read(8)
assert s[1:6]==b"CD001", "update ISO was not written to the disk region"
EOF
$C/sim System/Tests/scripts/upd_disk2.txt hdd $C/disk.img 2>$C/ud2.log || { cat $C/ud2.log; echo "FAILED: upd_disk2"; exit 1; }
python3 - <<EOF
d=open("$C/disk.img","rb")
d.seek(8192*512)
assert d.read(131072)==bytes(131072), "deleted update was not wiped"
EOF
echo "update saved to the disk's update region, survives reboot, deleting wipes it: OK"
for t in ver_old; do $C/sim System/Tests/scripts/$t.txt hdd $C/disk.img 2>$C/$t.log || { cat $C/$t.log; echo "FAILED: $t"; exit 1; }; done
$C/sim System/Tests/scripts/media_update.txt cd $C/disk.img 2>$C/mu.log || { cat $C/mu.log; echo "FAILED: media_update"; exit 1; }
$C/sim System/Tests/scripts/ver_new.txt hdd $C/disk.img 2>$C/vn.log || { cat $C/vn.log; echo "FAILED: media update did not refresh the version"; exit 1; }
echo "newer install media -> Update prompt -> boot area + version refreshed: OK"
$C/sim System/Tests/scripts/rename_bad.txt hdd 2>$C/rb.log || { cat $C/rb.log; echo "FAILED: rename_bad"; exit 1; }
echo "Files: rename to a reserved name -> error dialog -> OK deletes the file: OK"
echo "--- deleting the kernel really destroys it; install media repairs it"
$C/sim System/Tests/scripts/kernel_kill.txt hdd $C/disk_kill.img 2>$C/kk.log || { cat $C/kk.log; echo "FAILED: kernel_kill"; exit 1; }
python3 - <<PY
d=open("$C/disk_kill.img","rb").read(12*512)
assert d[510:512]==b"\x55\xaa", "MBR damaged"
assert d[8*512:9*512]==bytes(512), "kernel was NOT destroyed"
print("kernel sectors are zero on disk (catastrophic delete is real)")
PY
$C/sim System/Tests/scripts/repair.txt cd $C/disk_kill.img 2>$C/rep.log || { cat $C/rep.log; echo "FAILED: repair"; exit 1; }
python3 - <<PY
d=open("$C/disk_kill.img","rb").read(12*512)
assert d[8*512:9*512]!=bytes(512), "repair did not restore the kernel"
print("Setup > Repair rewrote the kernel; user files untouched")
PY
echo "--- accounts, UAC and permissions"
$C/sim System/Tests/scripts/acct.txt hdd 2>$C/acct.log || { cat $C/acct.log; echo "FAILED: acct"; exit 1; }
echo "--- Store install through Lumi + UAC"
$C/sim System/Tests/scripts/store2.txt hdd 2>$C/store.log || { cat $C/store.log; echo "FAILED: store"; exit 1; }
echo "--- Lumi"
$C/sim System/Tests/scripts/lumi.txt hdd 2>$C/lumi.log || { cat $C/lumi.log; echo "FAILED: lumi"; exit 1; }
echo "ALL TESTS PASSED"
