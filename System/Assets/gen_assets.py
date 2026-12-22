#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Auroura OS asset generator.

Bakes anti-aliased fonts, app icons and UI glyph masks into C arrays so the
kernel needs no filesystem, no image decoder and no font engine at runtime.

usage: gen_assets.py <kernel-dir> [--sheet preview.png]
"""
import os, sys, math
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS = os.path.join(HERE, '..', '..', 'ProgramData', 'Fonts')
KDIR = HERE
HDIR = os.path.join(HERE, '..', 'Include')
SHEET = None
if '--sheet' in sys.argv:
    SHEET = sys.argv[sys.argv.index('--sheet') + 1]

C = []   # assets.c
H = []   # assets.h


# --------------------------------------------------------------------------
# fonts
# --------------------------------------------------------------------------

def lzss(data):
    """LZSS: flag byte per 8 items (bit set = literal); match = off&255, (off>>8)<<4 | len-3 (len 3..18, off 1..4095)"""
    data = bytes(data)
    n, i, items, table = len(data), 0, [], {}
    while i < n:
        bl = bo = 0
        if i + 3 <= n:
            for q in reversed(table.get(data[i:i + 3], ())):
                off = i - q
                if off > 4095: break
                l = 0
                while l < 18 and i + l < n and data[q + l] == data[i + l]: l += 1
                if l > bl: bl, bo = l, off
                if l == 18: break
        step = bl if bl >= 3 else 1
        items.append((1, bo, bl) if bl >= 3 else (0, data[i]))
        for k in range(step):
            if i + k + 3 <= n:
                lst = table.setdefault(data[i + k:i + k + 3], [])
                lst.append(i + k)
                if len(lst) > 24: del lst[0]
        i += step
    out = bytearray()
    for g in range(0, len(items), 8):
        flags, body = 0, bytearray()
        for b, it in enumerate(items[g:g + 8]):
            if it[0] == 0: flags |= 1 << b; body.append(it[1])
            else: body += bytes([it[1] & 255, ((it[1] >> 8) << 4) | (it[2] - 3)])
        out.append(flags); out += body
    return bytes(out)


def emit_bytes(sym, data):
    C.append(f'static const u8 {sym}[] = {{')
    for i in range(0, len(data), 32):
        C.append('  ' + ','.join(str(b) for b in data[i:i + 32]) + ',')
    C.append('};')


ICON_RAW = {}
BLOBS = []

def gen_font(sym, ttf, size, first=32, last=126, charset=None, mono=False,
             gamma=0.85, tabular_digits=False):
    f = ImageFont.truetype(os.path.join(FONTS, ttf), size)
    asc, desc = f.getmetrics()
    line_h = asc + desc
    mono_adv = round(f.getlength('M')) if mono else 0
    space_adv = mono_adv if mono else round(f.getlength(' '))
    digit_adv = max(round(f.getlength(str(d))) for d in range(10))
    lut = [int(255 * ((i / 255.0) ** gamma) + 0.5) for i in range(256)]
    glyphs, data = [], bytearray()
    for code in range(first, last + 1):
        ch = chr(code)
        if mono:
            adv = mono_adv
        elif tabular_digits and ch.isdigit():
            adv = digit_adv
        else:
            adv = round(f.getlength(ch) + (0.7 if ch == ' ' else 0))
        if charset is not None and ch not in charset:
            glyphs.append((0, 0, 0, 0, space_adv if ch == ' ' else 0, 0))
            continue
        pad = int(size) // 2 + 2
        img = Image.new('L', (adv + 2 * pad, line_h + int(size) // 2), 0)
        ImageDraw.Draw(img).text((pad, 0), ch, font=f, fill=255, anchor='la')
        bb = img.getbbox()
        if not bb:
            glyphs.append((0, 0, 0, 0, adv, 0))
            continue
        crop = img.crop(bb)
        # centre tabular digits inside their advance
        xo = bb[0] - pad
        if tabular_digits and ch.isdigit():
            xo = (adv - (bb[2] - bb[0])) // 2
        w, h = crop.size
        off = len(data)
        data += bytes(lut[v] for v in crop.tobytes())
        assert off < 65536, sym + ' glyph data overflows u16 offset'
        glyphs.append((xo, bb[1], w, h, adv, off))
    C.append(f'/* {sym}: {ttf} {size}px, {len(data)} bytes */')
    C.append(f'static const Glyph {sym}_G[] = {{')
    for i in range(0, len(glyphs), 4):
        C.append('  ' + ','.join('{%d,%d,%d,%d,%d,%d}' % g for g in glyphs[i:i + 4]) + ',')
    C.append('};')
    emit_bytes(f'{sym}_Dz', lzss(data))
    BLOBS.append((f'{sym}.d', f'{sym}_Dz', len(data), 0))
    C.append(f'Font {sym} = {{{first},{last},{line_h},{asc},{1 if mono else 0},{sym}_G,0}};')
    C.append('')
    H.append(f'extern Font {sym};')
    return len(data)


# --------------------------------------------------------------------------
# icons
# --------------------------------------------------------------------------
SS = 4


def gradient(n, c1, c2, kx=0.35, ky=0.65):
    S = n * SS
    y, x = np.mgrid[0:S, 0:S].astype(np.float32)
    t = np.clip((kx * x + ky * y) / S, 0, 1)[..., None]
    a = np.array(c1, np.float32)
    b = np.array(c2, np.float32)
    arr = (a * (1 - t) + b * t).astype(np.uint8)
    return Image.fromarray(np.dstack([arr, np.full((S, S, 1), 255, np.uint8)]), 'RGBA')


def rr_mask(n, rad):
    S = n * SS
    m = Image.new('L', (S, S), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, S - 1, S - 1], radius=rad * S, fill=255)
    return m


def tile(n, c1, c2, rad=0.24):
    """glossy rounded app tile"""
    S = n * SS
    t = gradient(n, c1, c2)
    # soft top highlight
    hl = np.zeros((S, S, 4), np.uint8)
    yy = np.linspace(0, 1, S, dtype=np.float32)[:, None]
    a = np.clip(1 - yy / 0.55, 0, 1) * 46
    hl[..., :3] = 255
    hl[..., 3] = np.broadcast_to(a, (S, S)).astype(np.uint8)
    t = Image.alpha_composite(t, Image.fromarray(hl, 'RGBA'))
    # inner rim
    rim = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(rim).rounded_rectangle([0, 0, S - 1, S - 1], radius=rad * S,
                                          outline=(255, 255, 255, 38), width=max(1, SS // 2))
    t = Image.alpha_composite(t, rim)
    out = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    out.paste(t, (0, 0), rr_mask(n, rad))
    return out


def P(n, *v):
    return [x * n * SS for x in v]


def line_round(d, pts, width, fill):
    if pts and not isinstance(pts[0], (tuple, list)):
        pts = list(zip(pts[0::2], pts[1::2]))
    d.line(pts, fill=fill, width=int(width), joint='curve')
    r = width / 2
    for (x, y) in (pts[0], pts[-1]):
        d.ellipse([x - r, y - r, x + r, y + r], fill=fill)


def icon_files(n):
    S = n * SS
    im = tile(n, (86, 176, 255), (28, 104, 226))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle(P(n, .18, .27, .46, .40), radius=.04 * S, fill=(255, 255, 255, 190))
    d.rounded_rectangle(P(n, .16, .33, .84, .72), radius=.05 * S, fill=(255, 255, 255, 215))
    d.rounded_rectangle(P(n, .14, .42, .86, .76), radius=.06 * S, fill=(255, 255, 255, 255))
    return im


def icon_notes(n):
    S = n * SS
    im = tile(n, (255, 214, 82), (255, 150, 26))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle(P(n, .26, .17, .74, .83), radius=.06 * S, fill=(255, 255, 255, 255))
    for i in range(4):
        y = .34 + i * .12
        x2 = .64 if i < 3 else .52
        line_round(d, P(n, .34, y, x2, y), .045 * S, (224, 150, 40, 255))
    return im


def icon_terminal(n):
    S = n * SS
    im = tile(n, (52, 58, 74), (14, 17, 24))
    d = ImageDraw.Draw(im)
    line_round(d, P(n, .26, .36, .42, .5, .26, .64), .075 * S, (74, 222, 128, 255))
    line_round(d, P(n, .50, .66, .72, .66), .075 * S, (125, 211, 252, 255))
    return im


def icon_settings(n):
    S = n * SS
    im = tile(n, (150, 160, 178), (78, 88, 106))
    d = ImageDraw.Draw(im)
    cx = cy = S / 2
    R, r = .27 * S, .19 * S
    pts = []
    teeth = 8
    for i in range(teeth * 2):
        a0 = (i / (teeth * 2)) * 2 * math.pi
        a1 = ((i + 1) / (teeth * 2)) * 2 * math.pi
        rad = R if i % 2 == 0 else r
        for a in (a0 + 0.02, a1 - 0.02):
            pts.append((cx + rad * math.cos(a), cy + rad * math.sin(a)))
    d.polygon(pts, fill=(255, 255, 255, 255))
    d.ellipse([cx - .11 * S, cy - .11 * S, cx + .11 * S, cy + .11 * S], fill=(96, 106, 124, 255))
    return im


def star(d, cx, cy, ro, ri, fill):
    pts = []
    for i in range(8):
        a = i * math.pi / 4 - math.pi / 2
        r = ro if i % 2 == 0 else ri
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    d.polygon(pts, fill=fill)


def icon_lumi(n):
    S = n * SS
    im = tile(n, (150, 100, 255), (236, 72, 153), 0.24)
    d = ImageDraw.Draw(im)
    star(d, .45 * S, .56 * S, .27 * S, .07 * S, (255, 255, 255, 255))
    star(d, .72 * S, .27 * S, .12 * S, .035 * S, (255, 255, 255, 235))
    return im


def icon_logo(n, rad=0.24):
    S = n * SS
    base = gradient(n, (7, 12, 36), (30, 14, 70), 0.2, 0.8)
    rib = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(rib)

    def ribbon(col, y0, amp, ph, th, al, d=d):
        top, bot = [], []
        for i in range(0, S + 1, 2):
            t = i / S
            y = y0 * S + amp * S * math.sin(t * 2 * math.pi * 0.85 + ph) \
                + .03 * S * math.sin(t * 2 * math.pi * 2.2 + ph * 2)
            top.append((i, y - th * S / 2))
            bot.append((i, y + th * S / 2))
        d.polygon(top + bot[::-1], fill=col + (al,))

    ribbon((16, 230, 190), .40, .10, .4, .20, 210)
    ribbon((130, 70, 240), .54, .09, 2.0, .24, 215)
    ribbon((60, 130, 250), .68, .08, 3.5, .16, 190)
    glow = rib.filter(ImageFilter.GaussianBlur(radius=.045 * S))
    core = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    dc = ImageDraw.Draw(core)
    for i in range(0, S, 2):
        t = i / S
        y = .40 * S + .10 * S * math.sin(t * 2 * math.pi * .85 + .4) \
            + .03 * S * math.sin(t * 2 * math.pi * 2.2 + .8)
        dc.ellipse([i - .012 * S, y - .012 * S, i + .012 * S, y + .012 * S], fill=(190, 255, 240, 120))
    core = core.filter(ImageFilter.GaussianBlur(radius=.01 * S))
    im = Image.alpha_composite(base, glow)
    im = Image.alpha_composite(im, glow)
    im = Image.alpha_composite(im, core)
    st = ImageDraw.Draw(im)
    for (x, y, r) in [(.16, .16, .012), (.38, .1, .009), (.7, .15, .011), (.86, .3, .008), (.12, .38, .008)]:
        st.ellipse([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], fill=(255, 255, 255, 200))
    rim = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(rim).rounded_rectangle([0, 0, S - 1, S - 1], radius=rad * S,
                                          outline=(255, 255, 255, 46), width=max(1, SS // 2))
    im = Image.alpha_composite(im, rim)
    out = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    out.paste(im, (0, 0), rr_mask(n, rad))
    return out


def icon_folder(n):
    S = n * SS
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle(P(n, .06, .16, .44, .38), radius=.06 * S, fill=(235, 168, 34, 255))
    d.rounded_rectangle(P(n, .06, .24, .94, .84), radius=.08 * S, fill=(244, 190, 60, 255))
    d.rounded_rectangle(P(n, .06, .34, .94, .84), radius=.08 * S, fill=(255, 211, 96, 255))
    return im


def icon_file(n):
    S = n * SS
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    pts = P(n, .18, .06, .62, .06, .84, .28, .84, .94, .18, .94)
    d.polygon(pts, fill=(238, 241, 246, 255), outline=(170, 178, 192, 255))
    d.polygon(P(n, .62, .06, .62, .28, .84, .28), fill=(190, 198, 212, 255))
    for i in range(4):
        y = .44 + i * .12
        line_round(d, P(n, .28, y, .72 if i < 3 else .55, y), .035 * S, (150, 160, 178, 255))
    return im



def icon_calc(n):
    S = n * SS
    im = tile(n, (70, 215, 160), (14, 130, 110))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle(P(n, .2, .17, .8, .38), radius=.04 * S, fill=(255, 255, 255, 235))
    for r in range(3):
        for c in range(3):
            x, y = .2 + c * .21, .47 + r * .15
            d.rounded_rectangle(P(n, x, y, x + .17, y + .11), radius=.03 * S, fill=(255, 255, 255, 235 if (r, c) != (2, 2) else 255))
    return im


def icon_paint(n):
    S = n * SS
    im = tile(n, (255, 150, 80), (232, 60, 140))
    d = ImageDraw.Draw(im)
    d.ellipse(P(n, .2, .22, .8, .8), fill=(255, 255, 255, 245))
    for (x, y, col) in [(.36, .4, (236, 72, 153)), (.54, .36, (59, 130, 246)), (.62, .54, (34, 197, 94)), (.42, .58, (250, 204, 21))]:
        d.ellipse(P(n, x - .06, y - .06, x + .06, y + .06), fill=col + (255,))
    d.ellipse(P(n, .58, .64, .72, .78), fill=(232, 60, 140, 255))
    return im


def icon_monitor(n):
    S = n * SS
    im = tile(n, (40, 52, 78), (12, 18, 30))
    d = ImageDraw.Draw(im)
    for i in range(1, 4):
        line_round(d, P(n, .18, .2 + i * .15, .82, .2 + i * .15), .012 * S, (255, 255, 255, 40))
    line_round(d, P(n, .18, .68, .34, .5, .48, .6, .62, .3, .82, .42), .06 * S, (56, 220, 190, 255))
    return im


def icon_snake(n):
    S = n * SS
    im = tile(n, (120, 215, 90), (24, 120, 60))
    d = ImageDraw.Draw(im)
    line_round(d, P(n, .3, .72, .7, .72, .7, .5, .3, .5, .3, .3, .62, .3), .11 * S, (255, 255, 255, 245))
    d.ellipse(P(n, .56, .24, .68, .36), fill=(20, 80, 40, 255))
    return im


def icon_store(n):
    S = n * SS
    im = tile(n, (120, 130, 255), (150, 70, 230))
    d = ImageDraw.Draw(im)
    d.arc(P(n, .34, .2, .66, .56), start=180, end=360, fill=(255, 255, 255, 255), width=int(.055 * S))
    d.rounded_rectangle(P(n, .22, .38, .78, .8), radius=.07 * S, fill=(255, 255, 255, 250))
    star(d, .5 * S, .6 * S, .13 * S, .045 * S, (150, 70, 230, 255))
    return im


def icon_clock(n):
    S = n * SS
    im = tile(n, (90, 170, 255), (40, 90, 220))
    d = ImageDraw.Draw(im)
    d.ellipse(P(n, .17, .17, .83, .83), fill=(255, 255, 255, 250))
    for i in range(12):
        a = i * math.pi / 6
        r1, r2 = .30 * S, (.35 if i % 3 == 0 else .33) * S
        d.line([(S / 2 + r1 * math.sin(a), S / 2 - r1 * math.cos(a)), (S / 2 + r2 * math.sin(a), S / 2 - r2 * math.cos(a))], fill=(120, 130, 150, 255), width=int(.02 * S))
    line_round(d, P(n, .5, .5, .5, .27), .045 * S, (30, 40, 70, 255))
    line_round(d, P(n, .5, .5, .66, .56), .045 * S, (30, 40, 70, 255))
    d.ellipse(P(n, .47, .47, .53, .53), fill=(236, 72, 100, 255))
    return im


def icon_calendar(n):
    S = n * SS
    im = tile(n, (255, 255, 255), (232, 236, 244))
    d = ImageDraw.Draw(im)
    d.rectangle(P(n, .0, .0, 1.0, .3), fill=(238, 70, 80, 255))
    f = ImageFont.truetype(os.path.join(FONTS, 'InstrumentSans-Bold.ttf'), int(.46 * S))
    d.text((S / 2, .66 * S), '26', font=f, fill=(40, 46, 60, 255), anchor='mm')
    m = Image.new('L', (S, S), 0)
    m.paste(rr_mask(n, .24), (0, 0))
    out = Image.new('RGBA', (S, S), (0, 0, 0, 0)); out.paste(im, (0, 0), m)
    return out


def icon_2048(n):
    S = n * SS
    im = tile(n, (255, 190, 90), (240, 110, 40))
    d = ImageDraw.Draw(im)
    cols = [(255, 255, 255, 235), (255, 236, 200, 255), (255, 214, 150, 255), (255, 255, 255, 120)]
    for r in range(2):
        for c in range(2):
            x, y = .2 + c * .32, .2 + r * .32
            d.rounded_rectangle(P(n, x, y, x + .28, y + .28), radius=.04 * S, fill=cols[r * 2 + c])
    return im


def icon_tasks(n):
    S = n * SS
    im = tile(n, (90, 210, 130), (20, 140, 90))
    d = ImageDraw.Draw(im)
    for i in range(3):
        y = .22 + i * .22
        d.rounded_rectangle(P(n, .2, y, .34, y + .14), radius=.03 * S, fill=(255, 255, 255, 255))
        if i < 2: line_round(d, P(n, .225, y + .07, .265, y + .115, .315, y + .03), .025 * S, (20, 140, 90, 255))
        line_round(d, P(n, .42, y + .07, .8, y + .07), .05 * S, (255, 255, 255, 235 if i < 2 else 150))
    return im

def icon_mines(n):
    S = n * SS
    im = tile(n, (120, 135, 160), (45, 52, 78))
    d = ImageDraw.Draw(im)
    for a in range(0, 180, 45):
        import math
        dx, dy = math.cos(math.radians(a)) * .3, math.sin(math.radians(a)) * .3
        line_round(d, P(n, .5 - dx, .5 - dy, .5 + dx, .5 + dy), .05 * S, (235, 235, 240, 255))
    d.ellipse(P(n, .27, .27, .73, .73), fill=(30, 32, 42, 255))
    d.ellipse(P(n, .38, .36, .46, .44), fill=(255, 255, 255, 230))
    return im


def icon_ttt(n):
    S = n * SS
    im = tile(n, (170, 120, 255), (95, 60, 200))
    d = ImageDraw.Draw(im)
    for t in (.4, .6):
        line_round(d, P(n, t, .2, t, .8), .035 * S, (255, 255, 255, 200))
        line_round(d, P(n, .2, t, .8, t), .035 * S, (255, 255, 255, 200))
    line_round(d, P(n, .24, .24, .36, .36), .05 * S, (255, 255, 255, 255))
    line_round(d, P(n, .36, .24, .24, .36), .05 * S, (255, 255, 255, 255))
    d.ellipse(P(n, .62, .62, .76, .76), outline=(255, 205, 120, 255), width=int(.045 * S))
    return im


def icon_pomo(n):
    S = n * SS
    im = tile(n, (255, 125, 105), (205, 50, 60))
    d = ImageDraw.Draw(im)
    d.ellipse(P(n, .2, .24, .8, .84), fill=(255, 255, 255, 255))
    d.ellipse(P(n, .27, .31, .73, .77), fill=(235, 70, 70, 255))
    line_round(d, P(n, .5, .54, .5, .38), .045 * S, (255, 255, 255, 255))
    line_round(d, P(n, .5, .54, .62, .6), .045 * S, (255, 255, 255, 255))
    line_round(d, P(n, .5, .26, .56, .14), .04 * S, (70, 190, 110, 255))
    return im


def icon_conv(n):
    S = n * SS
    im = tile(n, (70, 210, 200), (20, 120, 160))
    d = ImageDraw.Draw(im)
    line_round(d, P(n, .22, .38, .76, .38), .055 * S, (255, 255, 255, 255))
    line_round(d, P(n, .64, .26, .78, .38, .64, .5), .05 * S, (255, 255, 255, 255))
    line_round(d, P(n, .78, .64, .24, .64), .055 * S, (255, 255, 255, 215))
    line_round(d, P(n, .36, .52, .22, .64, .36, .76), .05 * S, (255, 255, 255, 215))
    return im

def file_page(n):
    S = n * SS
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.polygon(P(n, .18, .06, .62, .06, .84, .28, .84, .94, .18, .94), fill=(238, 241, 246, 255), outline=(170, 178, 192, 255))
    d.polygon(P(n, .62, .06, .62, .28, .84, .28), fill=(190, 198, 212, 255))
    return im, d, S


def icon_file_img(n):
    im, d, S = file_page(n)
    d.rectangle(P(n, .26, .40, .76, .80), fill=(120, 190, 255, 255))
    d.polygon(P(n, .26, .80, .45, .56, .58, .72, .66, .62, .76, .80), fill=(60, 160, 110, 255))
    d.ellipse(P(n, .56, .44, .68, .56), fill=(255, 214, 90, 255))
    return im


def icon_file_code(n):
    im, d, S = file_page(n)
    c = (60, 110, 230, 255)
    line_round(d, P(n, .42, .50, .30, .64, .42, .78), .06 * S, c)
    line_round(d, P(n, .58, .50, .70, .64, .58, .78), .06 * S, c)
    line_round(d, P(n, .54, .46, .46, .82), .045 * S, (240, 140, 60, 255))
    return im


def icon_file_cfg(n):                       # the gear used for .adm, .cfg, .ini
    import math
    im, d, S = file_page(n)
    cx, cy, c = .50, .66, (240, 150, 40, 255)
    for k in range(8):
        a = math.radians(k * 45)
        line_round(d, P(n, cx + math.cos(a) * .10, cy + math.sin(a) * .10, cx + math.cos(a) * .19, cy + math.sin(a) * .19), .07 * S, c)
    d.ellipse(P(n, cx - .14, cy - .14, cx + .14, cy + .14), fill=c)
    d.ellipse(P(n, cx - .06, cy - .06, cx + .06, cy + .06), fill=(238, 241, 246, 255))
    return im


def icon_file_data(n):
    im, d, S = file_page(n)
    c = (40, 160, 100, 255)
    d.rectangle(P(n, .26, .44, .76, .82), outline=c, width=max(1, int(.03 * S)))
    for t in (.60, .72): line_round(d, P(n, .26, t, .76, t), .03 * S, c)
    line_round(d, P(n, .46, .44, .46, .82), .03 * S, c)
    return im


def icon_file_web(n):
    im, d, S = file_page(n)
    c = (30, 150, 190, 255)
    d.ellipse(P(n, .28, .44, .74, .88), outline=c, width=max(1, int(.035 * S)))
    d.ellipse(P(n, .42, .44, .60, .88), outline=c, width=max(1, int(.03 * S)))
    line_round(d, P(n, .28, .66, .74, .66), .03 * S, c)
    return im

ICONS = [  # (enum, fn)
    ('FILES', icon_files), ('NOTES', icon_notes), ('TERM', icon_terminal),
    ('SETTINGS', icon_settings), ('LUMI', icon_lumi), ('LOGO', icon_logo),
    ('FOLDER', icon_folder), ('FILE', icon_file), ('FILE_IMG', icon_file_img), ('FILE_CODE', icon_file_code), ('FILE_CFG', icon_file_cfg), ('FILE_DATA', icon_file_data), ('FILE_WEB', icon_file_web),
    ('CALC', icon_calc), ('PAINT', icon_paint), ('MONITOR', icon_monitor), ('SNAKE', icon_snake), ('STORE', icon_store),
    ('CLOCK', icon_clock), ('CALENDAR', icon_calendar), ('G2048', icon_2048), ('TASKS', icon_tasks), ('MINES', icon_mines), ('TTT', icon_ttt), ('POMO', icon_pomo), ('CONV', icon_conv),
]


def to_argb(im):
    a = np.array(im.convert('RGBA'), dtype=np.uint32)
    return ((a[..., 3] << 24) | (a[..., 0] << 16) | (a[..., 1] << 8) | a[..., 2]).flatten()


def emit_icon(sym, im):
    raw = to_argb(im).astype('<u4').tobytes()
    arr = np.frombuffer(raw, dtype=np.uint8).astype(np.int16)
    d = arr.copy()
    d[4:] = (arr[4:] - arr[:-4]) & 255                  # per-channel delta against the pixel on the left
    emit_bytes(sym + '_z', lzss(bytes(d.astype(np.uint8))))
    ICON_RAW[sym] = len(raw)


# --------------------------------------------------------------------------
# 16px monochrome glyph masks
# --------------------------------------------------------------------------
G = 8  # supersample for 16px glyphs
GLYPHS = []


def glyph(name):
    def deco(fn):
        GLYPHS.append((name, fn))
        return fn
    return deco


def gcanvas():
    im = Image.new('L', (16 * G, 16 * G), 0)
    return im, ImageDraw.Draw(im)


def gl(*v):
    return [x * G for x in v]


def gline(d, pts, w=1.6):
    pts = [(x * G, y * G) for (x, y) in pts]
    line_round(d, pts, w * G, 255)


@glyph('SEARCH')
def _(d):
    d.ellipse(gl(2.2, 2.2, 10.2, 10.2), outline=255, width=int(1.7 * G))
    gline(d, [(9.3, 9.3), (13.8, 13.8)], 1.9)


@glyph('POWER')
def _(d):
    d.arc(gl(2.6, 3, 13.4, 13.8), start=300, end=240, fill=255, width=int(1.7 * G))
    gline(d, [(8, 1.8), (8, 7.6)], 1.8)


@glyph('RESTART')
def _(d):
    d.arc(gl(2.6, 2.6, 13.4, 13.4), start=-40, end=250, fill=255, width=int(1.7 * G))
    d.polygon(gl(9.4, 0.6, 13.8, 3.4, 8.8, 5.6), fill=255)


@glyph('LOCK')
def _(d):
    d.rounded_rectangle(gl(3, 7, 13, 14.6), radius=1.6 * G, fill=255)
    d.arc(gl(4.8, 1.8, 11.2, 10.2), start=180, end=360, fill=255, width=int(1.6 * G))
    gline(d, [(5.6, 6), (5.6, 7.5)], 1.6)
    gline(d, [(10.4, 6), (10.4, 7.5)], 1.6)


@glyph('SHIELD')
def _(d):
    pts = gl(8, 1.4, 13.4, 3.4, 13, 8.6, 8, 14.6, 3, 8.6, 2.6, 3.4)
    d.polygon(pts, fill=255)
    # check cut-out
    cut = Image.new('L', d._image.size, 0)
    dc = ImageDraw.Draw(cut)
    line_round(dc, [(x * G, y * G) for x, y in [(5.4, 8), (7.3, 9.9), (10.8, 5.9)]], 1.7 * G, 255)
    d._image.paste(0, (0, 0), cut)


@glyph('LEFT')
def _(d):
    gline(d, [(9.5, 3), (4.8, 8), (9.5, 13)], 1.8)
    gline(d, [(5, 8), (13, 8)], 1.6)


@glyph('UP')
def _(d):
    gline(d, [(3, 9.5), (8, 4.8), (13, 9.5)], 1.8)
    gline(d, [(8, 5), (8, 13)], 1.6)


@glyph('CHEV')
def _(d):
    gline(d, [(6, 3), (11, 8), (6, 13)], 1.8)


@glyph('PLUS')
def _(d):
    gline(d, [(8, 3), (8, 13)], 1.8)
    gline(d, [(3, 8), (13, 8)], 1.8)


@glyph('FOLDERPLUS')
def _(d):
    d.rounded_rectangle(gl(1.5, 3, 12.5, 12.5), radius=1.2 * G, outline=255, width=int(1.4 * G))
    gline(d, [(7, 6.2), (7, 10)], 1.4)
    gline(d, [(5.1, 8.1), (8.9, 8.1)], 1.4)
    gline(d, [(13, 11), (13, 15)], 1.4)
    gline(d, [(11, 13), (15, 13)], 1.4)


@glyph('FILEPLUS')
def _(d):
    d.polygon(gl(2.5, 1.5, 9, 1.5, 12, 4.5, 12, 14.5, 2.5, 14.5), outline=255, width=int(1.4 * G))
    gline(d, [(5, 9), (9.6, 9)], 1.4)
    gline(d, [(7.3, 6.8), (7.3, 11.2)], 1.4)


@glyph('TRASH')
def _(d):
    gline(d, [(2.5, 4.2), (13.5, 4.2)], 1.6)
    gline(d, [(6, 4), (6.4, 2.2), (9.6, 2.2), (10, 4)], 1.4)
    d.polygon(gl(3.8, 5.4, 12.2, 5.4, 11.4, 14.4, 4.6, 14.4), outline=255, width=int(1.5 * G))
    gline(d, [(6.8, 7), (6.9, 12.6)], 1.2)
    gline(d, [(9.2, 7), (9.1, 12.6)], 1.2)


@glyph('SEND')
def _(d):
    d.polygon(gl(1.6, 1.8, 14.6, 8, 1.6, 14.2, 3.6, 8.8), fill=255)
    cut = Image.new('L', d._image.size, 0)
    dc = ImageDraw.Draw(cut)
    line_round(dc, [(x * G, y * G) for x, y in [(4, 8), (9.6, 8)]], 1.1 * G, 255)
    d._image.paste(0, (0, 0), cut)


@glyph('USER')
def _(d):
    d.ellipse(gl(5, 1.8, 11, 7.8), fill=255)
    d.pieslice(gl(2.4, 9.2, 13.6, 20.8), start=180, end=360, fill=255)


@glyph('BRUSH')
def _(d):
    d.ellipse(gl(1.6, 1.6, 14.4, 14.4), outline=255, width=int(1.5 * G))
    for (x, y) in [(5.2, 6), (8.6, 4.6), (11, 7.6), (6.2, 10.4)]:
        d.ellipse(gl(x - 1, y - 1, x + 1, y + 1), fill=255)


@glyph('MONITOR')
def _(d):
    d.rounded_rectangle(gl(1.6, 2.4, 14.4, 11.4), radius=1.4 * G, outline=255, width=int(1.5 * G))
    gline(d, [(8, 11.6), (8, 14)], 1.5)
    gline(d, [(4.8, 14.2), (11.2, 14.2)], 1.5)


@glyph('INFO')
def _(d):
    d.ellipse(gl(1.6, 1.6, 14.4, 14.4), outline=255, width=int(1.5 * G))
    d.ellipse(gl(7.1, 4, 8.9, 5.8), fill=255)
    gline(d, [(8, 7.4), (8, 11.6)], 1.6)


@glyph('CHECK')
def _(d):
    gline(d, [(3, 8.6), (6.6, 12.2), (13, 4.6)], 2.0)


@glyph('MIN')
def _(d):
    gline(d, [(3.5, 8), (12.5, 8)], 1.3)


@glyph('MAX')
def _(d):
    d.rounded_rectangle(gl(3.5, 3.5, 12.5, 12.5), radius=1.4 * G, outline=255, width=int(1.3 * G))


@glyph('RESTORE')
def _(d):
    d.rounded_rectangle(gl(3.2, 5.2, 10.8, 12.8), radius=1.2 * G, outline=255, width=int(1.3 * G))
    gline(d, [(5.6, 3.2), (12.8, 3.2), (12.8, 10.4)], 1.3)


@glyph('CLOSE')
def _(d):
    gline(d, [(3.5, 3.5), (12.5, 12.5)], 1.4)
    gline(d, [(12.5, 3.5), (3.5, 12.5)], 1.4)


@glyph('ARROW')
def _(d):
    gline(d, [(3, 8), (13, 8)], 1.8)
    gline(d, [(9, 4), (13, 8), (9, 12)], 1.8)


def gen_glyphs():
    names = []
    sheet = []
    for name, fn in GLYPHS:
        im, d = gcanvas()
        d._image = im
        fn(d)
        small = im.resize((16, 16), Image.LANCZOS)
        sheet.append(small)
        arr = list(small.tobytes())
        C.append(f'static const u8 GM_{name}[256] = {{')
        for i in range(0, 256, 32):
            C.append('  ' + ','.join(str(v) for v in arr[i:i + 32]) + ',')
        C.append('};')
        names.append(name)
    C.append('const Mask GLYPHS[GL_COUNT] = {')
    for n in names:
        C.append(f'  {{16,16,GM_{n}}},')
    C.append('};')
    H.append('enum { ' + ', '.join('GL_' + n for n in names) + ', GL_COUNT };')
    return sheet


# --------------------------------------------------------------------------
def main():
    C.append('/* SPDX-License-Identifier: GPL-3.0-or-later */')
    C.append('/* GENERATED by tools/gen_assets.py - do not edit */')
    C.append('#include "aurora.h"')
    C.append('')
    H.append('/* GENERATED by tools/gen_assets.py - do not edit */')

    total = 0
    total += gen_font('F_UI', 'InstrumentSans-Regular.ttf', 14)
    total += gen_font('F_UIB', 'InstrumentSans-Bold.ttf', 14)
    total += gen_font('F_UIS', 'InstrumentSans-Regular.ttf', 12)
    total += gen_font('F_UIL', 'InstrumentSans-Bold.ttf', 22)
    total += gen_font('F_HUGE', 'InstrumentSans-Regular.ttf', 92, last=58,
                      charset=set('0123456789: '), tabular_digits=True)
    total += gen_font('F_MONO', 'JetBrainsMono-Regular.ttf', 13.333, mono=True, gamma=0.8)
    sys.stderr.write('font data: %d bytes\n' % total)

    # icons
    sizes = {32: [], 16: []}
    sheet = Image.new('RGBA', (16 * 12, 160), (40, 44, 56, 255))
    x = 8
    for (name, fn) in ICONS:
        for n in (32, 16):
            im = fn(n * 1)
            im = im.resize((n, n), Image.LANCZOS)
            emit_icon(f'IC_{name}_{n}', im)
            sizes[n].append(f'IC_{name}_{n}')
            if n == 32:
                sheet.alpha_composite(im, (x, 8))
            else:
                sheet.alpha_composite(im, (x, 48))
        x += 40
    big = icon_logo(128).resize((96, 96), Image.LANCZOS)
    emit_icon('IC_LOGO_96', big)
    C.append('Icon ICONS32[IC_COUNT] = {')
    for s in sizes[32]:
        C.append('  {32,32,0},')
    C.append('};')
    C.append('Icon ICONS16[IC_COUNT] = {')
    for s in sizes[16]:
        C.append('  {16,16,0},')
    C.append('};')
    C.append('Icon IC_LOGO_BIG = {96,96,0};')
    C.append('const u8 *asset_unpack(const u8 *z, int zl, int raw, int delta);')
    C.append('void assets_init(void)\n{')
    for k, sym in enumerate(sizes[32]): C.append(f'    ICONS32[{k}].px = (const u32 *)asset_unpack({sym}_z, sizeof {sym}_z, {ICON_RAW[sym]}, 4);')
    for k, sym in enumerate(sizes[16]): C.append(f'    ICONS16[{k}].px = (const u32 *)asset_unpack({sym}_z, sizeof {sym}_z, {ICON_RAW[sym]}, 4);')
    C.append(f'    IC_LOGO_BIG.px = (const u32 *)asset_unpack(IC_LOGO_96_z, sizeof IC_LOGO_96_z, {ICON_RAW["IC_LOGO_96"]}, 4);')
    for tgt, arr, raw, dl in BLOBS: C.append(f'    {tgt} = asset_unpack({arr}, sizeof {arr}, {raw}, {dl});')
    C.append('}')
    H.append('enum { ' + ', '.join('IC_' + n for n, _ in ICONS) + ', IC_COUNT };')
    H.append('extern Icon ICONS32[IC_COUNT], ICONS16[IC_COUNT], IC_LOGO_BIG;')
    H.append('void assets_init(void);')

    gsheet = gen_glyphs()
    H.append('extern const Mask GLYPHS[GL_COUNT];')

    with open(os.path.join(KDIR, 'assets.c'), 'w') as f:
        f.write('\n'.join(C) + '\n')
    with open(os.path.join(HDIR, 'assets.h'), 'w') as f:
        f.write('#pragma once\n' + '\n'.join(H) + '\n')

    if SHEET:
        # preview contact sheet
        W = 16 * 24 + 16
        sh = Image.new('RGBA', (max(W, 560), 300), (40, 44, 56, 255))
        sh.alpha_composite(sheet.crop((0, 0, 400, 80)), (0, 0))
        sh.alpha_composite(big.resize((96, 96)), (8, 90))
        for i, g in enumerate(gsheet):
            m = Image.new('RGBA', (16, 16), (255, 255, 255, 255))
            m.putalpha(g)
            sh.alpha_composite(m.resize((32, 32), Image.NEAREST), (120 + (i % 11) * 38, 100 + (i // 11) * 38))
        sh.save(SHEET)
    sys.stderr.write('wrote assets.c/assets.h\n')


main()
