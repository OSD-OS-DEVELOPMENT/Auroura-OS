/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - HID (Human Interface Device) layer.
 *
 * Transport-independent: a bus driver (USB, I2C-HID, Bluetooth...) hands over a device's report
 * descriptor with hid_attach() and every input report with hid_report(). This file parses the
 * descriptor (short items, report IDs, usage ranges, arrays), works out what the device is and
 * turns reports into the same events the PS/2 driver produces:
 *   keyboard   boot or full-descriptor keyboards, modifiers, 6-key arrays, software key repeat
 *   mouse      relative X/Y/wheel, buttons 1-3
 *   pointer    absolute X/Y (tablets, touch screens, touchpads in absolute mode), tip switch/buttons
 * Reports it does not understand (consumer keys, vendor pages) are ignored, never trusted. */
#include "aurora.h"

#define HF_MAX 40
#define HD_MAX 8
enum { HK_NONE, HK_KBD, HK_MOUSE, HK_ABS };

typedef struct { u8 rid, size, count, page, array, rel; u16 usage, umin, bitoff; s32 lmin, lmax; } HidField;
typedef struct {
    int used, kind, use_ids, nf, desc_len, btn, prev_mods;
    char name[40];
    HidField f[HF_MAX];
    u8 prev[16]; int nprev;
    int rep_key, rep_mods; u32 rep_next;
} HidDev;

static HidDev dev[HD_MAX];
static int caps, numlk = 1;

const char *hid_kind_name(int k) { return k == HK_KBD ? "keyboard" : k == HK_MOUSE ? "mouse" : k == HK_ABS ? "pointer (absolute)" : "other"; }

/* ------------------------------------------------------------- parser */
static void parse(HidDev *d, const u8 *p, int n)
{
    int page = 0, rsz = 0, rcnt = 0, rid = 0, nu = 0, range = 0, nids = 1;
    s32 lmin = 0, lmax = 0;
    u16 us[16], umin = 0, umax = 0, off[8] = { 0 };
    u8 ids[8] = { 0 };
    for (int i = 0; i < n;) {
        u8 b = p[i++];
        if (b == 0xFE) { if (i >= n) break; i += 2 + p[i]; continue; }          /* long item: skip */
        int sz = b & 3, type = (b >> 2) & 3, tag = b >> 4;
        if (sz == 3) sz = 4;
        if (i + sz > n) break;
        u32 v = 0;
        for (int k = 0; k < sz; k++) v |= (u32)p[i + k] << (8 * k);
        s32 sv = sz == 1 ? (s8)v : sz == 2 ? (s16)v : (s32)v;
        i += sz;
        if (type == 1) {                                                           /* global */
            if (tag == 0) page = (int)v;
            else if (tag == 1) lmin = sv;
            else if (tag == 2) lmax = sv;
            else if (tag == 7) rsz = v > 256 ? 256 : (int)v;                  /* absurd sizes from a bad descriptor are clamped */
            else if (tag == 8) { rid = (int)v & 255; d->use_ids = 1; }
            else if (tag == 9) rcnt = v > 255 ? 255 : (int)v;
        } else if (type == 2) {                                                    /* local */
            if (tag == 0 && nu < 16) us[nu++] = (u16)v;
            else if (tag == 1) { umin = (u16)v; range = 1; }
            else if (tag == 2) { umax = (u16)v; range = 1; }
        } else if (type == 0) {                                                    /* main */
            if (tag == 8) {                                                        /* Input */
                int slot = -1;
                for (int s = 0; s < nids; s++) if (ids[s] == rid) slot = s;
                if (slot < 0 && nids < 8) { ids[nids] = (u8)rid; off[nids] = 0; slot = nids++; }
                if (slot >= 0 && !(v & 1) && rsz > 0 && rsz <= 32 && rcnt > 0 && rcnt <= 255) {      /* not constant padding */
                    if (v & 2) {                                                   /* variable: one field per element */
                        for (int e = 0; e < rcnt && d->nf < HF_MAX; e++) {
                            HidField *f = &d->f[d->nf++];
                            f->rid = (u8)rid; f->size = (u8)rsz; f->count = 1; f->page = (u8)page; f->array = 0; f->rel = (v >> 2) & 1;
                            f->usage = range ? (u16)(umin + e > umax && umax >= umin ? umax : umin + e) : nu ? us[e < nu ? e : nu - 1] : 0;
                            f->bitoff = (u16)(off[slot] + e * rsz); f->lmin = lmin; f->lmax = lmax; f->umin = 0;
                        }
                    } else if (d->nf < HF_MAX) {                                   /* array: each element is an index into the usage range */
                        HidField *f = &d->f[d->nf++];
                        f->rid = (u8)rid; f->size = (u8)rsz; f->count = (u8)rcnt; f->page = (u8)page; f->array = 1; f->rel = 0;
                        f->usage = 0; f->umin = range ? umin : nu ? us[0] : 0; f->bitoff = off[slot]; f->lmin = lmin; f->lmax = lmax;
                    }
                }
                if (slot >= 0) off[slot] = (u16)(off[slot] + rsz * rcnt);
            }
            if (tag == 8 || tag == 9 || tag == 11 || tag == 10 || tag == 12) { nu = 0; range = 0; umin = umax = 0; }   /* locals reset after every main item */
        }
    }
    int kbd = 0, rel = 0, abs = 0;
    for (int i = 0; i < d->nf; i++) {
        HidField *f = &d->f[i];
        if (f->page == 7 && (f->array || (f->usage >= 0xE0 && f->usage <= 0xE7))) kbd = 1;
        if ((f->page == 1 || f->page == 0x0D) && (f->usage == 0x30 || f->usage == 0x31)) { if (f->rel) rel = 1; else abs = 1; }
    }
    d->kind = kbd ? HK_KBD : rel ? HK_MOUSE : abs ? HK_ABS : HK_NONE;
}

static s32 get_bits(const u8 *r, int len, int bit, int size, int sgn)
{
    u32 v = 0;
    for (int i = 0; i < size; i++) {
        int p = bit + i;
        if ((p >> 3) >= len) return 0;
        v |= (u32)((r[p >> 3] >> (p & 7)) & 1) << i;
    }
    if (sgn && size < 32 && (v & (1u << (size - 1)))) v |= ~0u << size;
    return (s32)v;
}

/* ------------------------------------------------------- key tables */
static const char LOW[] = "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\\0;'`,./";
static const char UPP[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\n\x1b\b\t _+{}|\0:\"~<>?";

static int translate(int u, int shift, int ctrl)
{
    if (u >= 0x04 && u <= 0x38) {
        int c = (shift || (caps && u <= 0x1D)) && !(ctrl && 0) ? UPP[u - 4] : LOW[u - 4];
        if (caps && shift && u <= 0x1D) c = LOW[u - 4];                           /* caps + shift = lower case, like PS/2 */
        if (ctrl && u <= 0x1D) c = LOW[u - 4] + (shift ? 'A' - 'a' : 0);
        return c;
    }
    if (u >= 0x3A && u <= 0x45) return K_F1 + (u - 0x3A);
    switch (u) {
    case 0x49: return K_INS;  case 0x4A: return K_HOME; case 0x4B: return K_PGUP; case 0x4C: return K_DELETE;
    case 0x4D: return K_END;  case 0x4E: return K_PGDN; case 0x4F: return K_RIGHT; case 0x50: return K_LEFT;
    case 0x51: return K_DOWN; case 0x52: return K_UP;
    case 0x54: return '/'; case 0x55: return '*'; case 0x56: return '-'; case 0x57: return '+'; case 0x58: return K_ENTER;
    }
    if (u >= 0x59 && u <= 0x63) {                                                   /* keypad 1-9 0 . (nav keys when Num Lock is off) */
        static const char N[] = "1234567890.";
        static const int NAV[] = { K_END, K_DOWN, K_PGDN, K_LEFT, 0, K_RIGHT, K_HOME, K_UP, K_PGUP, K_INS, K_DELETE };
        return numlk ? N[u - 0x59] : NAV[u - 0x59];
    }
    return 0;
}

static int mods_of(int m) { return ((m & 0x22) ? MOD_SHIFT : 0) | ((m & 0x11) ? MOD_CTRL : 0) | ((m & 0x44) ? MOD_ALT : 0) | ((m & 0x88) ? MOD_WIN : 0); }

static void keyboard(HidDev *d, const u8 *r, int len, int rid, int base)
{
    int mods = 0, nk = 0, seen = 0;
    u8 keys[16];
    for (int i = 0; i < d->nf; i++) {
        HidField *f = &d->f[i];
        if (f->rid != rid || f->page != 7) continue;
        if (!f->array && f->usage >= 0xE0 && f->usage <= 0xE7) { seen = 1; if (get_bits(r, len, base + f->bitoff, 1, 0)) mods |= 1 << (f->usage - 0xE0); }
        else if (f->array) {
            seen = 1;
            for (int e = 0; e < f->count && nk < 16; e++) {
                s32 v = get_bits(r, len, base + f->bitoff + e * f->size, f->size, 0);
                int code = (int)(v - f->lmin + f->umin);
                if (v && code >= 4 && code <= 0x65) keys[nk++] = (u8)code;          /* 1 = rollover error, 0 = empty */
            }
        }
    }
    if (!seen) return;
    int m = mods_of(mods);
    if ((mods & 0x88) && !(d->prev_mods & 0x88)) input_push(EV_KEY, K_WIN, m & ~MOD_WIN, 0);
    d->prev_mods = mods;
    for (int i = 0; i < nk; i++) {
        int was = 0;
        for (int j = 0; j < d->nprev; j++) if (d->prev[j] == keys[i]) was = 1;
        if (was) continue;                                                           /* still held */
        if (keys[i] == 0x39) { caps ^= 1; continue; }
        if (keys[i] == 0x53) { numlk ^= 1; continue; }
        int c = translate(keys[i], m & MOD_SHIFT, m & MOD_CTRL);
        if (!c) continue;
        input_push(EV_KEY, c, m, 0);
        d->rep_key = c; d->rep_mods = m; d->rep_next = hal_ms() + 500;
    }
    int held = 0;
    for (int i = 0; i < nk; i++) if (translate(keys[i], 0, 0) == d->rep_key || translate(keys[i], 1, 0) == d->rep_key) held = 1;
    if (!held) d->rep_key = 0;
    d->nprev = nk;
    memcpy(d->prev, keys, (size_t)nk);
}

static void pointer(HidDev *d, const u8 *r, int len, int rid, int base)
{
    int dx = 0, dy = 0, wh = 0, btn = d->btn, have_abs = 0, seen = 0;
    u32 ax = 0, ay = 0;
    for (int i = 0; i < d->nf; i++) {
        HidField *f = &d->f[i];
        if (f->rid != rid || f->array) continue;
        if (f->page == 9 && f->usage >= 1 && f->usage <= 3) {
            seen = 1;
            int bit = f->usage == 1 ? 1 : f->usage == 2 ? 2 : 4;
            if (get_bits(r, len, base + f->bitoff, 1, 0)) btn |= bit; else btn &= ~bit;
        } else if (f->page == 0x0D && f->usage == 0x42) {                           /* digitizer tip switch = left button */
            seen = 1;
            if (get_bits(r, len, base + f->bitoff, 1, 0)) btn |= 1; else btn &= ~1;
        } else if ((f->page == 1 || f->page == 0x0D) && (f->usage == 0x30 || f->usage == 0x31 || f->usage == 0x38)) {
            seen = 1;
            s32 v = get_bits(r, len, base + f->bitoff, f->size, f->lmin < 0);
            if (f->rel) { if (f->usage == 0x30) dx += v; else if (f->usage == 0x31) dy += v; else wh += v; }
            else if (f->usage != 0x38 && f->lmax > f->lmin) {
                u32 span = (u32)(f->lmax - f->lmin), n = (u32)(v - f->lmin);
                if (n > span) n = span;
                u32 norm = span > 65535 ? (n >> 8) * 32767 / (span >> 8) : n * 32767 / span;
                if (f->usage == 0x30) ax = norm; else ay = norm;
                have_abs = 1;
            }
        }
    }
    if (!seen) return;
    d->btn = btn;
    if (have_abs) input_mouse_abs((int)ax, (int)ay, btn);
    else input_mouse_move(dx, dy, btn, -wh);
}

/* -------------------------------------------------------------- API */
int hid_attach(const u8 *desc, int len, const char *name)
{
    if (!desc || len <= 0 || len > 4096) return -1;
    for (int i = 0; i < HD_MAX; i++) if (!dev[i].used) {
        memset(&dev[i], 0, sizeof dev[i]);
        dev[i].used = 1; dev[i].desc_len = len;
        kscopy(dev[i].name, name ? name : "HID device", sizeof dev[i].name);
        parse(&dev[i], desc, len);
        klog("hid: attached %d '%s': %s, %d input fields", i, dev[i].name, hid_kind_name(dev[i].kind), dev[i].nf);
        return i;
    }
    return -1;
}

void hid_detach(int id) { if (id >= 0 && id < HD_MAX) dev[id].used = 0; }

void hid_report(int id, const u8 *r, int len)
{
    if (id < 0 || id >= HD_MAX || !dev[id].used || !r || len <= 0) return;
    HidDev *d = &dev[id];
    int rid = 0, base = 0;
    if (d->use_ids) { rid = r[0]; base = 8; }
    if (d->kind == HK_KBD) keyboard(d, r, len, rid, base);
    else if (d->kind == HK_MOUSE || d->kind == HK_ABS) pointer(d, r, len, rid, base);
}

void hid_tick(void)                                         /* software key repeat: USB keyboards do not repeat by themselves */
{
    u32 now = hal_ms();
    for (int i = 0; i < HD_MAX; i++)
        if (dev[i].used && dev[i].rep_key && now >= dev[i].rep_next) { input_push(EV_KEY, dev[i].rep_key, dev[i].rep_mods, 0); dev[i].rep_next = now + 33; }
}

int hid_count(void) { int n = 0; for (int i = 0; i < HD_MAX; i++) n += dev[i].used; return n; }

int hid_info(int idx, char *out, int cap)                   /* idx-th attached device -> one line */
{
    for (int i = 0, k = 0; i < HD_MAX; i++) if (dev[i].used && k++ == idx) {
        ksnprintf(out, cap, "%d  %-28s %-20s descriptor %d bytes, %d fields", i, dev[i].name, hid_kind_name(dev[i].kind), dev[i].desc_len, dev[i].nf);
        return 1;
    }
    return 0;
}
