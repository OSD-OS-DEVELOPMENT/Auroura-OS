#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Auroura ISO builder: ISO 9660 + Joliet (long names with spaces) + El Torito no-emulation boot.

usage: mkiso.py STAGE_DIR BOOT_IMAGE_RELATIVE_PATH OUT.iso [VOLUME_LABEL]
       mkiso.py --verify OUT.iso

The boot image's El Torito boot-info table (bytes 8..23) is patched in place, exactly like
`mkisofs -boot-info-table`, because Auroura stage 1 reads the image LBA from it."""
import os, struct, sys

SS = 2048
DATE7 = bytes([126, 11, 26, 12, 0, 0, 0])             # 2026-11-26 12:00:00 UTC
DATE17 = b'2026112612000000' + b'\x00'
NODATE17 = b'0000000000000000' + b'\x00'


def b16(v): return struct.pack('<H', v) + struct.pack('>H', v)
def b32(v): return struct.pack('<I', v) + struct.pack('>I', v)
def pad(b, n, fill=b' '): return (b + fill * n)[:n]
def ucs(s): return s.encode('utf-16-be')


class N:
    def __init__(self, name, parent, isdir, data=b''):
        self.name, self.parent, self.isdir, self.data = name, parent, isdir, data
        self.kids = []
        self.iso = self.jol = None
        self.ext = {}       # tree -> extent LBA ('i' / 'j')
        self.size = len(data)
        self.lba = 0        # file data extent


def build_tree(path, parent=None, name=''):
    n = N(name, parent, True)
    for f in sorted(os.listdir(path)):
        p = os.path.join(path, f)
        if os.path.isdir(p): n.kids.append(build_tree(p, n, f))
        else: n.kids.append(N(f, n, False, open(p, 'rb').read()))
    return n


def iso_names(n):
    seen = set()
    for k in n.kids:
        base, ext = (k.name, '') if k.isdir else (os.path.splitext(k.name)[0], os.path.splitext(k.name)[1][1:])
        clean = lambda s: ''.join(c if c.isalnum() or c == '_' else '_' for c in s.upper())
        b, e = clean(base)[:8] or '_', clean(ext)[:3]
        cand, i = b, 1
        while (cand, e) in seen:
            i += 1
            cand = b[:8 - len(str(i))] + str(i)
        seen.add((cand, e))
        k.iso = cand if k.isdir else cand + ('.' + e if e else '.') + ';1'
        k.jol = k.name[:64]
        if k.isdir: iso_names(k)


def ident(n, t): return (n.iso if t == 'i' else None) if False else None


def namebytes(n, t):
    return n.iso.encode('ascii') if t == 'i' else ucs(n.jol)


def dirrec(ext, size, flags, nm):
    L = 33 + len(nm)
    padb = L % 2
    return bytes([L + padb, 0]) + b32(ext) + b32(size) + DATE7 + bytes([flags, 0, 0]) + b16(1) + bytes([len(nm)]) + nm + bytes(padb)


def dir_bytes(d, t):
    recs = [dirrec(d.ext[t], 0, 2, b'\x00'), dirrec((d.parent or d).ext[t], 0, 2, b'\x01')]
    kids = sorted(d.kids, key=lambda k: namebytes(k, t))
    return recs, kids


def layout_dir(d, t):
    """returns the packed bytes for directory d in tree t (needs extents assigned)"""
    own = [dirrec(d.ext[t], d.size_t[t], 2, b'\x00'), dirrec((d.parent or d).ext[t], (d.parent or d).size_t[t], 2, b'\x01')]
    for k in sorted(d.kids, key=lambda k: namebytes(k, t)):
        own.append(dirrec(k.ext[t] if k.isdir else k.lba, k.size_t[t] if k.isdir else k.size, 2 if k.isdir else 0, namebytes(k, t)))
    out, cur = b'', b''
    for r in own:
        if len(cur) + len(r) > SS: out += cur.ljust(SS, b'\0'); cur = b''
        cur += r
    return out + cur.ljust(SS, b'\0')


def dir_size(d, t):
    sizes = [len(dirrec(0, 0, 2, b'\x00')), len(dirrec(0, 0, 2, b'\x01'))] + \
            [len(dirrec(0, 0, 0, namebytes(k, t))) for k in d.kids]
    secs, cur = 1, 0
    for s in sizes:
        if cur + s > SS: secs += 1; cur = 0
        cur += s
    return secs * SS


def all_dirs_bfs(root, t):
    order, level = [], [root]
    while level:
        nxt = []
        for d in level:
            order.append(d)
            nxt += sorted([k for k in d.kids if k.isdir], key=lambda k: namebytes(k, t))
        level = nxt
    return order


def path_table(root, t, le):
    order = all_dirs_bfs(root, t)
    num = {id(d): i + 1 for i, d in enumerate(order)}
    pk = (lambda v: struct.pack('<I' if le else '>I', v))
    p2 = (lambda v: struct.pack('<H' if le else '>H', v))
    out = b''
    for d in order:
        nm = b'\x00' if d is root else namebytes(d, t)
        out += bytes([len(nm), 0]) + pk(d.ext[t]) + p2(num[id(d.parent)] if d.parent else 1) + nm + bytes(len(nm) % 2)
    return out


def descriptor(kind, vol, total, ptsize, lpt, mpt, rootrec, joliet):
    t = (lambda s: ucs(s.ljust(32 if len(s) < 32 else len(s))[:32]) if False else None)
    def f(s, n):
        return pad(ucs(s), n * 2, ucs(' ')) if False else None
    d = bytearray(SS)
    d[0] = 2 if joliet else 1
    d[1:6] = b'CD001'
    d[6] = 1
    txt = (lambda s, n: (ucs(s) + ucs(' ') * n)[:n]) if joliet else (lambda s, n: pad(s.encode(), n))
    d[8:40] = txt('', 32) if not joliet else (ucs('AURORA') + ucs(' ') * 32)[:32]
    d[40:72] = (ucs(vol) + ucs(' ') * 32)[:32] if joliet else pad(vol.encode(), 32)
    d[80:88] = b32(total)
    if joliet: d[88:91] = b'%/E'
    d[120:124] = b16(1); d[124:128] = b16(1); d[128:132] = b16(SS)
    d[132:140] = b32(ptsize)
    d[140:144] = struct.pack('<I', lpt); d[148:152] = struct.pack('>I', mpt)
    d[156:190] = rootrec
    for off, n in ((190, 128), (318, 128), (446, 128), (574, 128)):
        d[off:off + n] = (ucs(' ') * n)[:n] if joliet else b' ' * n
    for off in (702, 739, 776):
        d[off:off + 37] = (ucs(' ') * 37)[:37] if joliet else b' ' * 37
    d[813:830] = DATE17; d[830:847] = DATE17; d[847:864] = NODATE17; d[864:881] = DATE17
    d[881] = 1
    return bytes(d)


def make(stage, bootrel, out, label='AUROURA_SETUP'):
    root = build_tree(stage)
    iso_names(root)
    boot = None
    node = root
    for part in bootrel.split('/'):
        node = next(k for k in node.kids if k.name == part)
    boot = node
    # patch El Torito boot-info table placeholder later (needs LBAs)
    def walk(d):
        yield d
        for k in d.kids:
            if k.isdir: yield from walk(k)
    dirs = list(walk(root))
    for d in dirs:
        d.size_t = {'i': dir_size(d, 'i'), 'j': dir_size(d, 'j')}
    lba = 16 + 4                       # PVD, BRVD, SVD, terminator
    catalog = lba; lba += 1
    # path tables (sizes depend only on names)
    for d in dirs: d.ext = {'i': 0, 'j': 0}
    ptsz = {t: len(path_table(root, t, True)) for t in 'ij'}
    ptl = {}
    for t in 'ij':
        sec = (ptsz[t] + SS - 1) // SS
        ptl[t] = (lba, lba + sec); lba += 2 * sec
    for t in 'ij':
        for d in all_dirs_bfs(root, t):
            d.ext[t] = lba; lba += d.size_t[t] // SS
    files = [k for d in dirs for k in d.kids if not k.isdir]
    for f in files:
        f.lba = lba; lba += max(1, (f.size + SS - 1) // SS) if f.size else 0
        if not f.size: f.lba = 0
    total = lba
    # boot info table
    img = bytearray(boot.data)
    csum = sum(struct.unpack_from('<I', img, o)[0] for o in range(64, len(img) - len(img) % 4, 4)) & 0xFFFFFFFF
    struct.pack_into('<IIII', img, 8, 16, boot.lba, len(img), csum)
    boot.data = bytes(img)
    iso = bytearray(total * SS)
    def put(l, b): iso[l * SS:l * SS + len(b)] = b
    rootrec = {t: dirrec(root.ext[t], root.size_t[t], 2, b'\x00') for t in 'ij'}
    put(16, descriptor(1, label, total, ptsz['i'], ptl['i'][0], ptl['i'][1], rootrec['i'], False))
    brvd = bytearray(SS); brvd[1:6] = b'CD001'; brvd[6] = 1
    brvd[7:39] = pad(b'EL TORITO SPECIFICATION', 32, b'\0'); struct.pack_into('<I', brvd, 71, catalog)
    put(17, bytes(brvd))
    put(18, descriptor(2, label, total, ptsz['j'], ptl['j'][0], ptl['j'][1], rootrec['j'], True))
    term = bytearray(SS); term[0] = 255; term[1:6] = b'CD001'; term[6] = 1
    put(19, bytes(term))
    val = bytearray(32); val[0] = 1; val[4:4 + 6] = b'AURORA'; val[30] = 0x55; val[31] = 0xAA
    s = sum(struct.unpack('<16H', bytes(val))) & 0xFFFF
    struct.pack_into('<H', val, 28, (-s) & 0xFFFF)
    ent = bytearray(32); ent[0] = 0x88; ent[1] = 0; struct.pack_into('<H', ent, 6, 8); struct.pack_into('<I', ent, 8, boot.lba)
    put(catalog, bytes(val) + bytes(ent))
    for t in 'ij':
        pl = path_table(root, t, True); pm = path_table(root, t, False)
        put(ptl[t][0], pl); put(ptl[t][1], pm)
        for d in all_dirs_bfs(root, t): put(d.ext[t], layout_dir(d, t))
    for f in files:
        if f.size: put(f.lba, f.data)
    open(out, 'wb').write(iso)
    print('ISO: %d sectors (%d KiB), boot image at LBA %d (%d bytes), %d files, %d folders' %
          (total, total * 2, boot.lba, len(boot.data), len(files), len(dirs)))


# ---------------------------------------------------------------- verifier
def verify(path):
    iso = open(path, 'rb').read()
    sec = lambda n: iso[n * SS:(n + 1) * SS]
    assert sec(16)[1:6] == b'CD001' and sec(16)[0] == 1, 'PVD'
    assert sec(17)[7:30] == b'EL TORITO SPECIFICATION', 'BRVD'
    assert sec(18)[0] == 2 and sec(18)[88:91] == b'%/E', 'Joliet SVD'
    assert sec(19)[0] == 255, 'terminator'
    assert struct.unpack('<I', sec(16)[80:84])[0] * SS == len(iso), 'volume size'
    cat = struct.unpack_from('<I', sec(17), 71)[0]
    c = sec(cat)
    assert sum(struct.unpack_from('<16H', c, 0)) & 0xFFFF == 0 and c[30:32] == b'\x55\xAA', 'catalog checksum'
    assert c[32] == 0x88 and c[33] == 0, 'bootable no-emulation entry'
    count = struct.unpack_from('<H', c, 38)[0]; blba = struct.unpack_from('<I', c, 40)[0]
    img = iso[blba * SS:blba * SS + 4096]
    pvd_lba, file_lba, length, csum = struct.unpack_from('<IIII', img, 8)
    assert pvd_lba == 16 and file_lba == blba, 'boot info table'
    assert img[510:512] == b'\x55\xAA', 'boot signature in image'
    body = iso[blba * SS:blba * SS + length]
    assert sum(struct.unpack_from('<I', body, o)[0] for o in range(64, len(body) - len(body) % 4, 4)) & 0xFFFFFFFF == csum, 'table checksum'

    def read_dir(ext, size, depth=0, prefix=''):
        data = iso[ext * SS:ext * SS + size]
        o, out = 0, []
        while o < size:
            L = data[o]
            if L == 0: o = (o // SS + 1) * SS; continue
            rec = data[o:o + L]
            e, s = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0]
            fl, ln = rec[25], rec[32]
            nm = rec[33:33 + ln]
            o += L
            if nm in (b'\x00', b'\x01'): continue
            name = nm.decode('utf-16-be')
            out.append((prefix + name, fl & 2, e, s))
            if fl & 2: out += read_dir(e, s, depth + 1, prefix + name + '/')
        return out
    jr = sec(18)[156:190]
    tree = read_dir(struct.unpack_from('<I', jr, 2)[0], struct.unpack_from('<I', jr, 10)[0])
    names = [t[0] for t in tree]
    print('verify: PVD, El Torito catalog (load %d sectors @ LBA %d), Joliet tree: %d entries' % (count, blba, len(tree)))
    top = sorted({n.split('/')[0] for n in names})
    print('verify: top-level folders:', ', '.join(top))
    return names


if __name__ == '__main__':
    if sys.argv[1] == '--verify':
        verify(sys.argv[2])
    else:
        make(sys.argv[1], sys.argv[2], sys.argv[3], *(sys.argv[4:5] or []))
        verify(sys.argv[3])
