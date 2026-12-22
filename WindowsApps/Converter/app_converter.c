/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Unit Converter (WindowsApps package): length, mass, volume, speed, temperature, data.
 * Integer fixed-point (3 decimals) with a 64-bit-safe division: the kernel has no floating point. */
#include "aurora.h"
#ifdef HOST
#include <stdio.h>
#include <string.h>
#endif

typedef struct { int cat, from, to; TI in; } CSt;
typedef struct { const char *n; s32 f; } Un;                 /* f = size of one unit in the category's base, times 1,000,000 */
static const struct { const char *name; int nu; Un u[8]; } CAT[] = {
    { "Length", 8, { { "mm", 1000 }, { "cm", 10000 }, { "m", 1000000 }, { "km", 1000000000 }, { "in", 25400 }, { "ft", 304800 }, { "yd", 914400 }, { "mi", 1609344000 } } },
    { "Mass", 6, { { "mg", 1 }, { "g", 1000 }, { "kg", 1000000 }, { "oz", 28350 }, { "lb", 453592 }, { "tonne", 1000000000 } } },
    { "Volume", 6, { { "ml", 1000 }, { "l", 1000000 }, { "tsp", 4929 }, { "tbsp", 14787 }, { "cup", 236588 }, { "gal", 3785410 } } },
    { "Speed", 4, { { "m/s", 1000000 }, { "km/h", 277778 }, { "mph", 447040 }, { "knot", 514444 } } },
    { "Temp", 3, { { "C", 0 }, { "F", 1 }, { "K", 2 } } },
    { "Data", 5, { { "B", 1 }, { "KB", 1000 }, { "KiB", 1024 }, { "MB", 1000000 }, { "GB", 1000000000 } } },
};
#define NCAT 6

static u64 udiv64(u64 n, u32 d)                              /* no libgcc: binary long division */
{
    u64 q = 0, r = 0;
    for (int i = 63; i >= 0; i--) { r = (r << 1) | ((n >> i) & 1); if (r >= d) { r -= d; q |= (u64)1 << i; } }
    return q;
}

static int parse_milli(const char *s, s32 *v)                /* "-12.345" -> -12345 */
{
    int neg = 0, any = 0;
    s64 ip = 0, fp = 0;
    int fd = 0;
    if (*s == '-') { neg = 1; s++; }
    while (kisdigit(*s)) { if (ip < 2000000) ip = ip * 10 + (*s - '0'); any = 1; s++; }
    if (*s == '.') { s++; while (kisdigit(*s)) { if (fd < 3) { fp = fp * 10 + (*s - '0'); fd++; } any = 1; s++; } }
    while (fd++ < 3) fp *= 10;
    if (!any) return 0;
    s64 m = ip * 1000 + fp;
    *v = (s32)(neg ? -m : m);
    return 1;
}

static void fmt_milli(char *out, int cap, int neg, u64 m)
{
    u64 ip = udiv64(m, 1000);
    int fp = (int)(m - ip * 1000), n = 0;
    char d[24];
    if (!ip) d[n++] = '0';
    while (ip) { u64 q = udiv64(ip, 10); d[n++] = (char)('0' + (int)(ip - q * 10)); ip = q; }
    int o = 0;
    if (neg && m && o < cap - 1) out[o++] = '-';
    while (n && o < cap - 1) out[o++] = d[--n];
    if (fp && o < cap - 5) {
        char f[4] = { (char)('0' + fp / 100), (char)('0' + fp / 10 % 10), (char)('0' + fp % 10), 0 };
        int l = 3;
        while (l > 1 && f[l - 1] == '0') l--;
        out[o++] = '.';
        for (int i = 0; i < l; i++) out[o++] = f[i];
    }
    out[o] = 0;
}

static void convert(int cat, int from, int to, s32 v, char *out, int cap)
{
    if (cat == 4) {                                           /* temperature (milli-degrees) */
        s32 c = CAT[4].u[from].f == 0 ? v : CAT[4].u[from].f == 1 ? muldiv(v - 32000, 5, 9) : v - 273150;
        s32 r = CAT[4].u[to].f == 0 ? c : CAT[4].u[to].f == 1 ? muldiv(c, 9, 5) + 32000 : c + 273150;
        fmt_milli(out, cap, r < 0, (u64)(r < 0 ? -(s64)r : r));
        return;
    }
    int neg = v < 0;
    u64 a = (u64)(neg ? -(s64)v : v) * (u64)CAT[cat].u[from].f;
    u32 d = (u32)CAT[cat].u[to].f;
    fmt_milli(out, cap, neg, udiv64(a + d / 2, d));
}

static void c_init(Window *w) { CSt *s = w->st; memset(s, 0, sizeof *s); ti_init(&s->in, 12); ti_set(&s->in, "1"); s->to = 1; }

static void result_text(CSt *s, char *out, int cap)
{
    s32 v;
    if (!parse_milli(s->in.b, &v)) { kscopy(out, "-", cap); return; }
    convert(s->cat, s->from, s->to, v, out, cap);
}

static void c_draw(Window *w, int x, int y, int cw, int ch)
{
    CSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.side);
    int tw = (cw - 48 - 5 * 6) / 6;
    for (int c = 0; c < NCAT; c++) ui_button(x + 24 + c * (tw + 6), y + 18, tw, 32, CAT[c].name, c == s->cat ? 1 : 0, -1);
    ti_draw(&s->in, x + 24, y + 66, cw - 48 - 100, 40, 1, "Enter a number");
    ui_button(x + cw - 112, y + 68, 88, 36, "Swap", 0, -1);
    int colw = (cw - 48 - 16) / 2;
    draw_text(&F_UIS, x + 24, y + 120, TH.dim, "From");
    draw_text(&F_UIS, x + 24 + colw + 16, y + 120, TH.dim, "To");
    for (int i = 0; i < CAT[s->cat].nu; i++) {
        ui_button(x + 24, y + 140 + i * 34, colw, 30, CAT[s->cat].u[i].n, i == s->from ? 1 : 0, -1);
        ui_button(x + 24 + colw + 16, y + 140 + i * 34, colw, 30, CAT[s->cat].u[i].n, i == s->to ? 1 : 0, -1);
    }
    char r[40], t[80];
    result_text(s, r, sizeof r);
    int ry = y + ch - 92;
    fill_rrect(x + 24, ry, cw - 48, 70, 10, TH.card, 255);
    ksnprintf(t, sizeof t, "%s %s =", s->in.b, CAT[s->cat].u[s->from].n);
    draw_text(&F_UIS, x + 40, ry + 10, TH.dim, t);
    ksnprintf(t, sizeof t, "%s %s", r, CAT[s->cat].u[s->to].n);
    draw_text_fit(&F_UIL, x + 40, ry + 30, cw - 48 - 130, TH.text, t);
    ui_button(x + cw - 112, ry + 18, 80, 34, "Copy", 0, -1);
}

static void c_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    CSt *s = w->st;
    if (e->type == EV_KEY) { if (ti_key(&s->in, e)) request_redraw(); return; }
    if (e->type != EV_DOWN || e->c != 1) return;
    int px = e->a, py = e->b, tw = (cw - 48 - 5 * 6) / 6, colw = (cw - 48 - 16) / 2;
    if (py >= y + 18 && py < y + 50) for (int c = 0; c < NCAT; c++) if (px >= x + 24 + c * (tw + 6) && px < x + 24 + c * (tw + 6) + tw) { s->cat = c; s->from = 0; s->to = 1; }
    if (py >= y + 68 && py < y + 104 && px >= x + cw - 112) { int t = s->from; s->from = s->to; s->to = t; }
    for (int i = 0; i < CAT[s->cat].nu; i++) if (py >= y + 140 + i * 34 && py < y + 170 + i * 34) {
        if (px >= x + 24 && px < x + 24 + colw) s->from = i;
        else if (px >= x + 24 + colw + 16 && px < x + 24 + 2 * colw + 16) s->to = i;
    }
    if (py >= y + ch - 74 && py < y + ch - 40 && px >= x + cw - 112) { char r[40]; result_text(s, r, sizeof r); clip_set(r, klen(r)); notify("Converter", "Result copied"); }
    if (py >= y + 66 && py < y + 106 && px < x + cw - 124) ti_click(&s->in, x + 24, cw - 48 - 100, px);
    request_redraw();
}

#ifdef HOST
static int check(int cat, int f, int t, const char *in, const char *want)
{
    char out[40];
    s32 v;
    if (!parse_milli(in, &v)) return 1;
    convert(cat, f, t, v, out, sizeof out);
    if (strcmp(out, want)) { fprintf(stderr, "[converter] %s: got %s wanted %s\n", in, out, want); return 1; }
    return 0;
}

int conv_selftest(void)
{
    int bad = 0;
    bad += check(0, 7, 3, "1", "1.609");            /* 1 mi in km (3 decimals) */
    bad += check(0, 3, 0, "5", "5000000");          /* 5 km in mm: bigger than 32 bits of milli-units */
    bad += check(0, 5, 2, "10", "3.048");           /* 10 ft in m */
    bad += check(1, 4, 2, "2.2", "0.998");          /* 2.2 lb in kg */
    bad += check(4, 0, 1, "100", "212");            /* 100 C in F */
    bad += check(4, 1, 0, "-40", "-40");            /* -40 F = -40 C */
    bad += check(4, 0, 2, "0", "273.15");           /* 0 C in K */
    bad += check(5, 4, 3, "1", "1000");             /* 1 GB in MB */
    bad += check(5, 2, 0, "1", "1024");             /* 1 KiB in B */
    bad += check(3, 1, 2, "100", "62.137");         /* 100 km/h in mph */
    bad += check(2, 5, 0, "1", "3785.41");          /* 1 gal in ml */
    bad += check(0, 2, 2, "-12.5", "-12.5");        /* same unit */
    bad += check(0, 2, 3, "0", "0");
    s32 v;
    if (parse_milli("abc", &v)) bad++;
    if (!parse_milli("7.1239", &v) || v != 7123) bad++;
    return bad;
}
#endif

const App app_converter = { "Converter", IC_CONV, 480, 560, 420, 520, (int)sizeof(CSt), c_init, c_draw, c_event, 0, 1 };
