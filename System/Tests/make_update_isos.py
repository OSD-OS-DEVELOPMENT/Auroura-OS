#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds fixture ISOs for the update tests from the real boot image:
   upd_ok.iso (claims 0.5), upd_nomagic.iso (not an Auroura kernel), upd_badver.iso (stamp 0.6), upd_small.iso (too small)."""
import importlib.util, os, shutil, sys, tempfile
out, boot = sys.argv[1], sys.argv[2]
spec = importlib.util.spec_from_file_location('mkiso', os.path.join(os.path.dirname(__file__), '..', 'Tools', 'mkiso.py'))
mk = importlib.util.module_from_spec(spec); spec.loader.exec_module(mk)
img = open(boot, 'rb').read()
import re
m = re.search(rb'AURORA-BUILD:(\d+)\.(\d+)', img)
assert m, 'build stamp missing from the kernel image'
stamp = m.group(0)
maj, mino = int(m.group(1)), int(m.group(2))
NEW = b'AURORA-BUILD:%d.%d' % (maj, mino + 1)      # the fixtures pretend to be the next release
BAD = b'AURORA-BUILD:%d.%d' % (maj, mino + 2)

def build(name, data):
    d = tempfile.mkdtemp()
    os.makedirs(d + '/Boot'); os.makedirs(d + '/System')
    open(d + '/Boot/auroura-boot.img', 'wb').write(data)
    open(d + '/System/version.txt', 'w').write('Auroura OS %d.%d\n' % (maj, mino + 1))
    mk.make(d, 'Boot/auroura-boot.img', os.path.join(out, name))
    shutil.rmtree(d)

build('upd_ok.iso', img.replace(stamp, NEW))
build('upd_nomagic.iso', img.replace(stamp, NEW).replace(b'AURORAK1', b'XXXXXXXX', 1))
build('upd_badver.iso', img.replace(stamp, BAD))
build('upd_small.iso', img[:120 * 1024].replace(stamp, NEW))
