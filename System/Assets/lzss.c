/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - LZSS decoder for the compressed fonts and icons (see gen_assets.py).
 * Format: groups of 8 items behind a flag byte; bit set = literal byte, clear = 2-byte match
 * (low 8 bits of the offset, then high 4 bits of the offset | length-3). */
#include "aurora.h"

int lzss_decode(const u8 *s, int sl, u8 *d, int dl)
{
    int si = 0, di = 0;
    while (si < sl && di < dl) {
        u8 f = s[si++];
        for (int b = 0; b < 8 && di < dl && si < sl; b++) {
            if (f & (1 << b)) d[di++] = s[si++];
            else {
                int off = ((s[si + 1] & 0xF0) << 4) | s[si], len = (s[si + 1] & 15) + 3;
                si += 2;
                for (int k = 0; k < len && di < dl; k++, di++) d[di] = (off <= di) ? d[di - off] : 0;
            }
        }
    }
    return di;
}

const u8 *asset_unpack(const u8 *z, int zl, int raw, int delta)
{
    u8 *b = kalloc((size_t)raw);
    if (!b) return z;
    lzss_decode(z, zl, b, raw);
    if (delta) for (int i = delta; i < raw; i++) b[i] = (u8)(b[i] + b[i - delta]);
    return b;
}
