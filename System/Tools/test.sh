#!/bin/bash
# Full host-side verification: build, unit tests, boot-chain emulation (HDD + ISO),
# and the installer + reboot + persistence flow under ASan/UBSan.
set -eo pipefail
cd "$(dirname "$0")/../.."
C=ProgramData/Cache
./System/Tools/build.sh iso | grep -E "kernel:|ISO:|verify"
./System/Tools/build.sh sim $C/sim
echo "--- input drivers"
sed 's#"arch.h"#"fake/fake_arch.h"#; s#__asm__ volatile("cli");##; s#__asm__ volatile("sti");##' System/Drivers/input.c > System/Tests/input_patched.c
gcc -O0 -DHOST -ISystem/Tests -ISystem/Include -o $C/input_test System/Tests/input_test.c System/Kernel/util.c && $C/input_test
echo "--- boot chain (hard disk + ISO)"
python3 System/Tools/bootcheck.py $C/boot_image.bin $C/stage1.bin $C/stage2.bin Boot/Images/aurora-setup.iso
echo "--- installer (boots as CD), reboot from disk, persistence"
rm -f $C/disk.img
$C/sim System/Tests/scripts/setup.txt cd $C/disk.img 2>$C/setup.log || { cat $C/setup.log; exit 1; }
python3 - <<PY
d=open("$C/disk.img","rb").read(3100*512)
assert d[510:512]==b"\x55\xaa" and d[446+4]==0xDA, "MBR/partition"
assert d[2048*512:2048*512+8]==b"AURORAFS", "superblock"
assert d[8*512:8*512+16]!=bytes(16), "kernel not written"
print("disk: MBR + partition (type 0xDA) + kernel + AuroraFS superblock OK")
PY
for t in boot2 boot3; do $C/sim System/Tests/scripts/$t.txt hdd $C/disk.img 2>$C/$t.log || { cat $C/$t.log; echo "FAILED: $t"; exit 1; }; done
echo "reboot + login + persistence: OK"
echo "--- network stack (DHCP, ARP, DNS, ping, HTTP)"
$C/sim System/Tests/scripts/net.txt hdd 2>$C/net.log || { cat $C/net.log; echo "FAILED: net"; exit 1; }
echo "--- SYSTEM unlock, critical files, stop screen, Automatic Repair"
$C/sim System/Tests/scripts/system_live.txt hdd 2>$C/sys.log || { cat $C/sys.log; echo "FAILED: system_live"; exit 1; }
cp $C/disk.img $C/disk_kill.img
for t in system_a system_b; do $C/sim System/Tests/scripts/$t.txt hdd $C/disk.img 2>$C/$t.log || { cat $C/$t.log; echo "FAILED: $t"; exit 1; }; done
echo "--- hidden DEV/ commands, OSDATA boot-breaker"
$C/sim System/Tests/scripts/dev.txt hdd 2>$C/dev.log || { cat $C/dev.log; echo "FAILED: dev"; exit 1; }
for t in osdata_a osdata_b; do $C/sim System/Tests/scripts/$t.txt hdd $C/disk.img 2>$C/$t.log || { cat $C/$t.log; echo "FAILED: $t"; exit 1; }; done
echo "OSDATA in /System -> Startup Repair on next boot -> repaired: OK"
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
