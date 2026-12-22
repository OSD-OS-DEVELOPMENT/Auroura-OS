#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Auroura OS boot-chain smoke test (no QEMU needed).

Executes the *real* boot sector and stage-2 machine code - decoded by objdump -
against a fake BIOS (INT 10h VBE, INT 13h extended reads) and checks that:
  * the kernel image lands byte-exact at physical 0x10000,
  * the framebuffer info block at 0x600 is correct,
  * CR0.PE gets set and the far jump targets stage2's 32-bit entry,
  * the GDT that stage2 loads is a valid flat 4 GiB code/data pair.

It is an interpreter for the small instruction subset these two files use, so
it verifies logic and data flow; encodings come from objdump itself.
usage: bootcheck.py build/auroura.img build/boot.bin build/stage2.bin
"""
import re, subprocess, sys

img = open(sys.argv[1], 'rb').read()
mem = bytearray(0x1000000)
REGS = dict.fromkeys('eax ebx ecx edx esi edi ebp esp'.split(), 0)
SEG = dict.fromkeys('cs ds es ss fs gs'.split(), 0)
F = {'c': 0, 'z': 0}
cr0 = 0x10
trace_out = []
VBE_MODES = {0x144: (1024, 768, 32), 0x118: (1024, 768, 24)}   # what a QEMU std-vga offers (assumed)
SUPPORTED = {0x144}                                            # pretend only this one is available first
FB = 0xFD000000


def disasm(path, base, start=None):
    cmd = ['objdump', '-D', '-b', 'binary', '-mi8086', '--adjust-vma=0x%x' % base] + (['--start-address=0x%x' % start] if start else []) + [path]
    out = subprocess.check_output(cmd, text=True)
    prog = {}
    last = None
    for line in out.splitlines():
        m = re.match(r'\s*([0-9a-f]+):\t([0-9a-f ]+)\t(\S+)\s*(.*)$', line)
        if m:
            addr = int(m.group(1), 16)
            n = len(m.group(2).split())
            prog[addr] = (m.group(3), m.group(4).split('#')[0].strip(), n)
            last = addr
        else:
            c = re.match(r'\s*([0-9a-f]+):\t([0-9a-f ]+)\s*$', line)    # continuation of a long instruction
            if c and last in prog:
                mn, ops, n = prog[last]
                prog[last] = (mn, ops, n + len(c.group(2).split()))
    return prog


R16 = {'ax': 'eax', 'bx': 'ebx', 'cx': 'ecx', 'dx': 'edx', 'si': 'esi', 'di': 'edi', 'bp': 'ebp', 'sp': 'esp'}
R8 = {'al': ('eax', 0), 'ah': ('eax', 8), 'bl': ('ebx', 0), 'bh': ('ebx', 8),
      'cl': ('ecx', 0), 'ch': ('ecx', 8), 'dl': ('edx', 0), 'dh': ('edx', 8)}


def getreg(n):
    n = n.lstrip('%')
    if n in REGS: return REGS[n]
    if n in R16: return REGS[R16[n]] & 0xFFFF
    if n in R8:
        r, sh = R8[n]; return (REGS[r] >> sh) & 0xFF
    if n in SEG: return SEG[n]
    if n == 'cr0': return cr0
    raise KeyError(n)


def setreg(n, v):
    global cr0
    n = n.lstrip('%')
    if n in REGS: REGS[n] = v & 0xFFFFFFFF
    elif n in R16: r = R16[n]; REGS[r] = (REGS[r] & 0xFFFF0000) | (v & 0xFFFF)
    elif n in R8:
        r, sh = R8[n]; REGS[r] = (REGS[r] & ~(0xFF << sh)) | ((v & 0xFF) << sh)
    elif n in SEG: SEG[n] = v & 0xFFFF
    elif n == 'cr0': cr0 = v
    else: raise KeyError(n)


def regsize(n):
    n = n.lstrip('%')
    return 32 if n in REGS else 16 if n in R16 or n in SEG else 8


def ea(op, default_seg='ds'):
    m = re.match(r'(?:%(\w+):)?(-?0x[0-9a-f]+|\d+)?(?:\((%\w+)(?:,(%\w+))?\))?$', op)
    seg = m.group(1) or default_seg
    disp = int(m.group(2), 0) if m.group(2) else 0
    base = getreg(m.group(3)) if m.group(3) else 0
    idx = getreg(m.group(4)) if m.group(4) else 0
    return SEG[seg] * 16 + ((disp + base + idx) & 0xFFFF)


def rd(addr, size):
    return int.from_bytes(mem[addr:addr + size // 8], 'little')


def wr(addr, size, v):
    mem[addr:addr + size // 8] = (v & ((1 << size) - 1)).to_bytes(size // 8, 'little')


def is_mem(op): return not op.startswith('%') and not op.startswith('$') or '(' in op or ':' in op


def val(op, size):
    if op.startswith('$'): return int(op[1:], 0)
    if op.startswith('%') and '(' not in op and ':' not in op: return getreg(op)
    return rd(ea(op), size)


def put(op, v, size):
    if op.startswith('%') and '(' not in op and ':' not in op: setreg(op, v)
    else: wr(ea(op), size, v)


def opsize(mn, ops):
    for o in ops:
        if o.startswith('%') and '(' not in o and ':' not in o and o.lstrip('%') not in SEG and o != '%cr0':
            return regsize(o)
    if mn.endswith('l'): return 32
    if mn.endswith('b'): return 8
    return 16


def split_ops(s):
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch == '(': depth += 1
        if ch == ')': depth -= 1
        if ch == ',' and depth == 0: out.append(cur); cur = ''
        else: cur += ch
    if cur: out.append(cur)
    return out


def push16(v):
    REGS['esp'] = (REGS['esp'] - 2) & 0xFFFF
    wr(SEG['ss'] * 16 + REGS['esp'], 16, v)


def pop16():
    v = rd(SEG['ss'] * 16 + REGS['esp'], 16)
    REGS['esp'] = (REGS['esp'] + 2) & 0xFFFF
    return v


DISK = {'img': b'', 'ssz': 512, 'base': 0}
E820 = [(0, 0x9FC00, 1), (0x100000, 0x0FF00000, 1), (0xFFFC0000, 0x40000, 2)]
MODES = {}
MODE_LIST_ADDR = 0xC0200


def mode(n, w, h, bpp, model=6, red=16, blue=0):
    if bpp == 16: red = 11                                         # RGB565
    MODES[n] = dict(w=w, h=h, bpp=bpp, model=model, red=red, blue=blue)


def bios_int(n):
    ax = getreg('ax'); ah = ax >> 8
    if n == 0x13:
        if ah == 0x41:
            setreg('bx', 0xAA55); F['c'] = 0
        elif ah == 0x48:
            si = SEG['ds'] * 16 + getreg('si')
            wr(si + 0x18, 16, DISK['ssz']); F['c'] = 0
        elif ah == 0x42:
            si = SEG['ds'] * 16 + getreg('si')
            assert mem[si] == 0x10, 'bad DAP size'
            cnt = rd(si + 2, 16); off = rd(si + 4, 16); seg = rd(si + 6, 16); lba = rd(si + 8, 32)
            assert 0 < cnt <= 127
            ss = DISK['ssz']
            dst = seg * 16 + off
            src = DISK['img'][lba * ss:(lba + cnt) * ss].ljust(cnt * ss, b'\0')
            mem[dst:dst + cnt * ss] = src
            F['c'] = 0; setreg('ax', 0)
        else:
            raise SystemExit('unhandled int13 ah=%02x' % ah)
    elif n == 0x15:
        if ax == 0x2401: F['c'] = 0
        elif getreg('eax') == 0xE820:
            assert getreg('edx') == 0x534D4150
            i = REGS['ebx']; di = SEG['es'] * 16 + getreg('di')
            base, ln, ty = E820[i]
            wr(di, 64, base); wr(di + 8, 64, ln); wr(di + 16, 32, ty)
            setreg('eax', 0x534D4150); setreg('ecx', 20)
            REGS['ebx'] = i + 1 if i + 1 < len(E820) else 0
            F['c'] = 0
        else: raise SystemExit('unhandled int15 ax=%04x' % ax)
    elif n == 0x10:
        if ax == 0x4F00:
            di = SEG['es'] * 16 + getreg('di')
            assert bytes(mem[di:di + 4]) == b'VBE2'
            mem[di:di + 4] = b'VESA'; wr(di + 4, 16, 0x200)
            wr(di + 14, 16, MODE_LIST_ADDR & 0xF); wr(di + 16, 16, MODE_LIST_ADDR >> 4)
            lst = list(MODES) + [0xFFFF]
            for i, m in enumerate(lst): wr(MODE_LIST_ADDR + 2 * i, 16, m)
            setreg('ax', 0x4F)
        elif ax == 0x4F01:
            m = MODES.get(getreg('cx')); di = SEG['es'] * 16 + getreg('di')
            mem[di:di + 256] = bytes(256)
            if not m: setreg('ax', 0x014F); return
            wr(di, 16, 0x9B if m['bpp'] > 8 else 0x1B); wr(di + 16, 16, m['w'] * m['bpp'] // 8)
            wr(di + 18, 16, m['w']); wr(di + 20, 16, m['h']); wr(di + 25, 8, m['bpp']); wr(di + 27, 8, m['model'])
            wr(di + 31, 8, 5 if m['bpp'] == 16 else 8); wr(di + 32, 8, m['red']); wr(di + 33, 8, 6 if m['bpp'] == 16 else 8); wr(di + 36, 8, m['blue']); wr(di + 40, 32, FB)
            setreg('ax', 0x4F)
        elif ax == 0x4F02:
            bx = getreg('bx'); assert bx & 0x4000, 'LFB bit not requested'
            CHOSEN.append(bx & 0x1FF); setreg('ax', 0x4F)
        elif ah == 0x0E: trace_out.append(chr(ax & 0xFF))
        else: raise SystemExit('unhandled int10 ax=%04x' % ax)
    else:
        raise SystemExit('unhandled int %x' % n)


CHOSEN = []


def run(prog, start, stop_on_pe=False):
    ip = start
    steps = 0
    while True:
        steps += 1
        assert steps < 2_000_000, 'runaway'
        if ip not in prog: raise SystemExit('executing unknown address %x' % ip)
        mn, opstr, n = prog[ip]
        ops = split_ops(opstr)
        nxt = ip + n
        if mn in ('cli', 'sti', 'cld'): pass
        elif mn == 'hlt': raise SystemExit('HLT reached at %x (output %r)' % (ip, ''.join(trace_out)))
        elif mn in ('mov', 'movw', 'movl', 'movb'):
            s = opsize(mn, ops)
            if ops[1].lstrip('%') == 'cr0': put(ops[1], val(ops[0], 32), 32)
            else: put(ops[1], val(ops[0], s), s)
        elif mn in ('movzwl', 'movzbl'):
            put(ops[1], val(ops[0], 16 if mn == 'movzwl' else 8), 32)
        elif mn == 'xor':
            s = opsize(mn, ops); put(ops[1], val(ops[1], s) ^ val(ops[0], s), s)
        elif mn in ('adc', 'adcw'):
            s = opsize(mn, ops); a = val(ops[1], s); b = val(ops[0], s) + F['c']; r = a + b
            F['c'] = int(r >> s); F['z'] = int((r & ((1 << s) - 1)) == 0); put(ops[1], r, s)
        elif mn == 'rep' and ops and ops[0].startswith('movsw'):
            ops2 = opstr.split()
            while getreg('cx'):
                wr(SEG['es'] * 16 + getreg('di'), 16, rd(SEG['ds'] * 16 + getreg('si'), 16))
                setreg('si', getreg('si') + 2); setreg('di', getreg('di') + 2); setreg('cx', getreg('cx') - 1)
        elif mn in ('or', 'and', 'add', 'sub', 'addw'):
            s = opsize(mn, ops); a = val(ops[1], s); b = val(ops[0], s)
            if b >= (1 << (s - 1)) and ops[0].startswith('$') and b < (1 << s) and s == 32 and b > 0x7FFFFFFF: pass
            r = {'or': a | b, 'and': a & b, 'add': a + b, 'addw': a + b, 'sub': a - b}[mn]
            F['c'] = 1 if (mn == 'sub' and a < b) else (int(r >> s) & 1 if mn in ('add', 'addw') else 0)
            F['z'] = int((r & ((1 << s) - 1)) == 0)
            put(ops[1], r, s)
        elif mn in ('shr', 'shrb', 'shrw', 'shrl'):
            s = opsize(mn, ops); cnt = int(ops[0][1:], 0) if ops[0].startswith('$') else getreg(ops[0]); r = val(ops[1], s) >> cnt
            F['z'] = int(r == 0); put(ops[1], r, s)
        elif mn in ('mul', 'mull'):                                   # edx:eax = eax * operand
            r = getreg('eax') * val(ops[0], 32); setreg('eax', r & 0xFFFFFFFF); setreg('edx', (r >> 32) & 0xFFFFFFFF)
        elif mn == 'shl':
            s = opsize(mn, ops); cnt = int(ops[0][1:], 0) if ops[0].startswith('$') else getreg(ops[0]); put(ops[1], val(ops[1], s) << cnt, s)
        elif mn in ('cmp', 'test', 'cmpw', 'cmpb', 'cmpl'):
            s = opsize(mn, ops); a = val(ops[1], s); b = val(ops[0], s)
            if mn.startswith('cmp'): F['c'] = int(a < b); F['z'] = int(a == b)
            else: F['z'] = int((a & b) == 0); F['c'] = 0
        elif mn == 'push': push16(getreg(ops[0]))
        elif mn == 'pop': setreg(ops[0], pop16())
        elif mn == 'call': push16(nxt); nxt = int(ops[0].split()[0], 16)
        elif mn == 'ret': nxt = pop16()
        elif mn == 'jmp': nxt = int(ops[0].split()[0], 16)
        elif mn == 'clc': F['c'] = 0
        elif mn == 'stc': F['c'] = 1
        elif mn in ('je', 'jne', 'jb', 'jae', 'jbe', 'ja', 'jz', 'jnz'):
            c, z = F['c'], F['z']
            take = {'je': z, 'jz': z, 'jnz': not z, 'jne': not z, 'jb': c, 'jae': not c, 'jbe': c or z, 'ja': not (c or z)}[mn]
            if take: nxt = int(ops[0].split()[0], 16)
        elif mn == 'int': bios_int(int(ops[0][1:], 0))
        elif mn == 'in':
            setreg('al', 0)
        elif mn == 'out': pass
        elif mn == 'lods':
            setreg('al', mem[SEG['ds'] * 16 + getreg('si')]); setreg('si', getreg('si') + 1)
        elif mn == 'ljmp':
            seg, off = [int(x.strip('$'), 0) for x in ops]
            if seg == 0 and off == 0x7E00 and stop_on_pe is False:
                return ('jump', 0x7E00)
            SEG['cs'] = seg; nxt = off
        elif mn == 'lgdtl':
            a = ea(ops[0]); limit = rd(a, 16); base = rd(a + 2, 32)
            gdt = {'limit': limit, 'base': base, 'entries': [rd(base + 8 * i, 64) for i in range((limit + 1) // 8)]}
            REGS['_gdt'] = gdt
        elif mn == 'ljmpl':
            sel, off = [int(x.strip('$'), 0) for x in ops]
            return ('pmjump', sel, off)
        else:
            raise SystemExit('emulator: unsupported %s %s at %x' % (mn, opstr, ip))
        ip = nxt


# ---------------------------------------------------------------- run
import struct
img_path, boot_bin, stage2_bin, iso_path = sys.argv[1], sys.argv[2], sys.argv[3], (sys.argv[4] if len(sys.argv) > 4 else None)
boot = disasm(boot_bin, 0x7C00, 0x7C40)
st2 = disasm(stage2_bin, 0x7E00)
kern_expected = img[4096:4096 + 512 * 1024]


def fresh():
    for k in REGS: REGS[k] = 0
    for k in SEG: SEG[k] = 0
    mem[:] = bytes(len(mem)); F.update(c=0, z=0); CHOSEN.clear(); trace_out.clear()
    REGS['esp'] = 0x7C00
    MODES.clear()
    mode(0x101, 640, 480, 8, model=4); mode(0x112, 640, 480, 32); mode(0x115, 800, 600, 24); mode(0x118, 1024, 768, 24)
    mode(0x144, 1024, 768, 32); mode(0x145, 1280, 1024, 32); mode(0x146, 1600, 1200, 32); mode(0x147, 1920, 1200, 32, red=0, blue=16)
    mode(0x148, 1366, 768, 32); mode(0x149, 1920, 1080, 32); mode(0x14A, 1920, 1200, 32); mode(0x14B, 2560, 1440, 32)   # laptop modes; 2560x1440 is over the cap


def check_kernel(tag):
    assert bytes(mem[0x10000:0x10000 + len(kern_expected)]) == kern_expected, tag + ': kernel image mismatch at 0x10000'
    assert bytes(mem[0x7E00:0x7E00 + 2048]) == img[512:512 + 2048], tag + ': stage2 mismatch'
    print('%s: stage 1 ok, stage 2 + kernel (%d KiB) in memory byte-exact' % (tag, len(kern_expected) // 1024))


def run_stage2(tag, flags, drive, want_mode, want_w, want_h, want_bpp):
    r = run(st2, 0x7E00)
    assert r[0] == 'pmjump' and r[1] == 0x08 and cr0 & 1, r
    bi = [rd(0x600 + 4 * i, 32) for i in range(8)]
    assert bi[0] == FB and bi[2] == want_w and bi[3] == want_h and bi[4] == want_bpp, bi
    assert bi[1] == want_w * want_bpp // 8, 'pitch'
    assert bi[5] == flags and bi[6] == drive, ('flags/drive', bi)
    assert bi[7] == 3 and rd(0x700, 64) == 0 and rd(0x718, 64) == 0x100000, 'e820 table'
    assert CHOSEN == [want_mode], CHOSEN
    g = REGS['_gdt']
    assert g['entries'][1] == 0x00CF9A000000FFFF and g['entries'][2] == 0x00CF92000000FFFF
    assert b'\xff\xe0' in bytes(mem[r[2]:r[2] + 30])
    print('%s: mode 0x%x -> %dx%dx%d, pitch %d, flags=%d, e820 entries=%d, PE set, jumps to 0x10000' % (tag, want_mode, want_w, want_h, want_bpp, bi[1], bi[5], bi[7]))


# ---- 1. boot from a hard disk / USB image
fresh()
DISK.update(img=img, ssz=512)
mem[0x7C00:0x7E00] = img[:512]
REGS['edx'] = 0x80
assert run(boot, 0x7C40) == ('jump', 0x7E00)
check_kernel('HDD')
run_stage2('HDD', 0, 0x80, 0x148, 1366, 768, 32)          # 1280x1024 and above are over the 1366x800 cap

# ---- 1b. only 24-bit modes -> falls back, and a smaller cap is honoured
fresh()
for m in (0x144, 0x145, 0x146, 0x147, 0x148, 0x149, 0x14A, 0x14B, 0x112): MODES.pop(m)
mode(0x11B, 1280, 720, 24); mode(0x115, 800, 600, 32)       # the Dell Wyse case: 800x600x32 exists, bigger modes only in 24 bpp
DISK.update(img=img, ssz=512); mem[0x7C00:0x7E00] = img[:512]; REGS['edx'] = 0x80
run(boot, 0x7C40)
run_stage2('HDD (800x600x32 vs 1280x720x24)', 0, 0x80, 0x11B, 1280, 720, 24)

# ---- 1c. only 16 bpp: 1024x768 RGB565 beats 800x600x32
fresh()
MODES.clear()
mode(0x117, 1024, 768, 16); mode(0x115, 800, 600, 32)
DISK.update(img=img, ssz=512); mem[0x7C00:0x7E00] = img[:512]; REGS['edx'] = 0x80
run(boot, 0x7C40)
run_stage2('HDD (RGB565 1024x768 vs 800x600x32)', 0, 0x80, 0x117, 1024, 768, 16)

# ---- 2. boot from the ISO: parse El Torito exactly like a BIOS would
if iso_path:
    iso = open(iso_path, 'rb').read()
    assert iso[17 * 2048 + 7:17 * 2048 + 30] == b'EL TORITO SPECIFICATION'
    cat = struct.unpack_from('<I', iso, 17 * 2048 + 71)[0]
    c = iso[cat * 2048:(cat + 1) * 2048]
    assert c[0] == 1 and c[30:32] == b'\x55\xAA' and sum(struct.unpack_from('<16H', c, 0)) & 0xFFFF == 0
    assert c[32] == 0x88 and c[33] == 0, 'not a bootable no-emulation entry'
    seg = struct.unpack_from('<H', c, 34)[0] or 0x7C0
    count = struct.unpack_from('<H', c, 38)[0]; lba = struct.unpack_from('<I', c, 40)[0]
    fresh()
    DISK.update(img=iso, ssz=2048)
    mem[seg * 16:seg * 16 + count * 512] = iso[lba * 2048:lba * 2048 + count * 512]     # what the BIOS loads
    REGS['edx'] = 0xE0
    assert run(boot, 0x7C40) == ('jump', 0x7E00)
    print('CD: BIOS loaded %d virtual sectors from LBA %d (boot-info table says %d)' % (count, lba, rd(0x7C0C, 32)))
    check_kernel('CD')
    run_stage2('CD', 2, 0xE0, 0x148, 1366, 768, 32)
# ---- 3. a destroyed kernel must stop with a clear message, not crash
fresh()
DISK.update(img=img, ssz=512); mem[0x7C00:0x7E00] = img[:512]; REGS['edx'] = 0x80
run(boot, 0x7C40)
mem[0x10000:0x10000 + 4096] = bytes(4096)                      # what deleting the kernel file leaves behind
try:
    run(st2, 0x7E00)
    raise AssertionError('stage 2 started a zeroed kernel')
except SystemExit as e:
    assert 'kernel is missing or damaged' in str(e), str(e)
print('damaged kernel: stage 2 prints "kernel is missing or damaged" and halts')
print('ALL BOOT CHECKS PASSED')
