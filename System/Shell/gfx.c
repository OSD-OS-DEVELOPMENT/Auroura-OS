/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - 2D renderer (software, 32-bit backbuffer) */
#include "aurora.h"

int SW, SH;
u32 *BB, *WALL, *BLUR;
static FbInfo FB;

/* ---------------------------------------------------------------- clip */
static int cl[8][4];
static int cd;
#define CX0 cl[cd][0]
#define CY0 cl[cd][1]
#define CX1 cl[cd][2]
#define CY1 cl[cd][3]

void clip_reset(void)
{
    cd = 0;
    cl[0][0] = 0; cl[0][1] = 0; cl[0][2] = SW; cl[0][3] = SH;
}

void clip_push(int x, int y, int w, int h)
{
    int x1 = x + w, y1 = y + h;
    if (x < CX0) x = CX0;
    if (y < CY0) y = CY0;
    if (x1 > CX1) x1 = CX1;
    if (y1 > CY1) y1 = CY1;
    if (cd < 7) cd++;
    cl[cd][0] = x; cl[cd][1] = y;
    cl[cd][2] = x1 > x ? x1 : x;
    cl[cd][3] = y1 > y ? y1 : y;
}

void clip_pop(void) { if (cd > 0) cd--; }

/* ---------------------------------------------------------- primitives */
static inline void plot(int x, int y, u32 c, int a)
{
    if (x < CX0 || x >= CX1 || y < CY0 || y >= CY1 || a <= 0) return;
    u32 *p = &BB[y * SW + x];
    *p = mix(*p, c, a);
}

static void span(int x0, int x1, int y, u32 c, int a)
{
    if (y < CY0 || y >= CY1) return;
    if (x0 < CX0) x0 = CX0;
    if (x1 > CX1) x1 = CX1;
    if (x0 >= x1 || a <= 0) return;
    u32 *p = &BB[y * SW + x0];
    int n = x1 - x0;
    if (a >= 255) {
#ifdef HOST
        for (int i = 0; i < n; i++) p[i] = c;
#else
        __asm__ volatile("cld; rep stosl" : "+D"(p), "+c"(n) : "a"(c) : "memory");
#endif
    } else {
        for (int i = 0; i < n; i++) p[i] = mix(p[i], c, a);
    }
}

void fill_rect(int x, int y, int w, int h, u32 c) { blend_rect(x, y, w, h, c, 255); }

void blend_rect(int x, int y, int w, int h, u32 c, int a)
{
    int y0 = y < CY0 ? CY0 : y, y1 = y + h > CY1 ? CY1 : y + h;
    for (int yy = y0; yy < y1; yy++) span(x, x + w, yy, c, a);
}

void blit(int x, int y, int w, int h, const u32 *src, int stride)
{
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < CY0 || yy >= CY1) continue;
        int x0 = x < CX0 ? CX0 : x, x1 = x + w > CX1 ? CX1 : x + w;
        if (x0 >= x1) continue;
        memcpy(&BB[yy * SW + x0], &src[j * stride + (x0 - x)], (size_t)(x1 - x0) * 4);
    }
}

void hline(int x, int y, int w, u32 c, int a) { span(x, x + w, y, c, a); }
void vline(int x, int y, int h, u32 c, int a) { for (int i = 0; i < h; i++) plot(x, y + i, c, a); }

static u32 isqrt32(u32 v)
{
    u32 r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

static u8 CORN[25][24 * 24];
static u8 corn_ok[25];

static void corner_make(int r)
{
    for (int i = 0; i < r; i++)
        for (int j = 0; j < r; j++) {
            int dx = 2 * r - 2 * j - 1, dy = 2 * r - 2 * i - 1;
            int d16 = (int)isqrt32((u32)(64 * (dx * dx + dy * dy)));
            int cov = ((r * 16 + 8) - d16) * 16;
            CORN[r][i * 24 + j] = (u8)(cov < 0 ? 0 : cov > 255 ? 255 : cov);
        }
    corn_ok[r] = 1;
}

void fill_rrect(int x, int y, int w, int h, int r, u32 c, int a)
{
    if (w <= 0 || h <= 0 || a <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r > 24) r = 24;
    if (r <= 1) { blend_rect(x, y, w, h, c, a); return; }
    if (!corn_ok[r]) corner_make(r);
    const u8 *cm = CORN[r];
    for (int row = 0; row < h; row++) {
        int yy = y + row;
        if (yy < CY0 || yy >= CY1) continue;
        int ci = row < r ? row : (row >= h - r ? h - 1 - row : -1);
        int xs = x, xe = x + w;
        if (ci >= 0) {
            for (int j = 0; j < r; j++) {
                int cov = cm[ci * 24 + j];
                if (!cov) continue;
                int aa = a >= 255 ? cov : cov * a / 255;
                plot(x + j, yy, c, aa);
                plot(x + w - 1 - j, yy, c, aa);
            }
            xs = x + r; xe = x + w - r;
        }
        span(xs, xe, yy, c, a);
    }
}

void rrect_bordered(int x, int y, int w, int h, int r, u32 fill, u32 border)
{
    fill_rrect(x, y, w, h, r, border, 255);
    fill_rrect(x + 1, y + 1, w - 2, h - 2, r > 0 ? r - 1 : 0, fill, 255);
}

void fill_circle(int cx, int cy, int r, u32 c, int a)
{
    fill_rrect(cx - r, cy - r, 2 * r, 2 * r, r, c, a);
}

void gradient_v(int x, int y, int w, int h, u32 c1, u32 c2)
{
    for (int i = 0; i < h; i++) span(x, x + w, y + i, mix(c1, c2, h > 1 ? i * 255 / (h - 1) : 0), 255);
}

void acrylic(int x, int y, int w, int h, int r, u32 tint, int a)
{
    if (!CFG.transp) { fill_rrect(x, y, w, h, r, tint, 255); return; }
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r > 24) r = 24;
    if (r > 1 && !corn_ok[r]) corner_make(r);
    for (int row = 0; row < h; row++) {
        int yy = y + row;
        if (yy < CY0 || yy >= CY1 || yy < 0 || yy >= SH) continue;
        int ci = (r > 1) ? (row < r ? row : (row >= h - r ? h - 1 - row : -1)) : -1;
        int xs = x, xe = x + w;
        if (ci >= 0) {
            for (int j = 0; j < r; j++) {
                int cov = CORN[r][ci * 24 + j];
                int xl = x + j, xr = x + w - 1 - j;
                if (xl >= CX0 && xl < CX1) plot(xl, yy, mix(BLUR[yy * SW + xl], tint, a), cov);
                if (xr >= CX0 && xr < CX1) plot(xr, yy, mix(BLUR[yy * SW + xr], tint, a), cov);
            }
            xs = x + r; xe = x + w - r;
        }
        if (xs < CX0) xs = CX0;
        if (xe > CX1) xe = CX1;
        u32 *d = &BB[yy * SW];
        const u32 *b = &BLUR[yy * SW];
        for (int xx = xs; xx < xe; xx++) d[xx] = mix(b[xx], tint, a);
    }
}

void shadow(int x, int y, int w, int h, int S, int str, int yoff)
{
    int inset = 3;
    int bx0 = x + inset, bx1 = x + w - inset;
    int by0 = y + yoff + inset, by1 = y + yoff + h - inset;
    int R = S + inset;
    u8 f[40];
    if (R > 39) R = 39;
    for (int d = 0; d <= R; d++) {
        int t = R - d;
        f[d] = (u8)(255 * t * t / (R * R));
    }
    int y0 = by0 - R, y1 = by1 + R, x0 = bx0 - R, x1 = bx1 + R;
    if (y0 < CY0) y0 = CY0;
    if (y1 > CY1) y1 = CY1;
    for (int yy = y0; yy < y1; yy++) {
        int dy = yy < by0 ? by0 - yy : (yy >= by1 ? yy - by1 + 1 : 0);
        if (dy > R) continue;
        int fy = dy ? f[dy] : 255;
        for (int xx = x0 < CX0 ? CX0 : x0; xx < (x1 > CX1 ? CX1 : x1); xx++) {
            int dx = xx < bx0 ? bx0 - xx : (xx >= bx1 ? xx - bx1 + 1 : 0);
            if (yy >= y && yy < y + h && xx >= x && xx < x + w) {
                if (yy >= y + 12 && yy < y + h - 12) { xx = x + w - 1; continue; }
                if (xx >= x + 12 && xx < x + w - 12) { xx = x + w - 13; continue; }
            }
            if (dx > R) continue;
            int fx = dx ? f[dx] : 255;
            int al = str * fx * fy / (255 * 255);
            if (al > 0) { u32 *p = &BB[yy * SW + xx]; *p = mix(*p, 0, al); }
        }
    }
}

/* ---------------------------------------------------------------- text */
static const Glyph *glyph_of(const Font *f, int ch)
{
    if (ch < f->first || ch > f->last) ch = '?';
    if (ch < f->first || ch > f->last) return 0;
    return &f->g[ch - f->first];
}

int text_wn(const Font *f, const char *s, int n)
{
    int w = 0;
    for (int i = 0; i < n && s[i]; i++) {
        const Glyph *g = glyph_of(f, (u8)s[i]);
        if (g) w += g->adv;
    }
    return w;
}
int text_w(const Font *f, const char *s) { return text_wn(f, s, 1 << 30); }

int draw_text_n(const Font *f, int x, int y, u32 c, const char *s, int n)
{
    for (int i = 0; i < n && s[i]; i++) {
        const Glyph *g = glyph_of(f, (u8)s[i]);
        if (!g) continue;
        if (g->w) {
            int gx = x + g->xo, gy = y + g->yo;
            if (gx < CX1 && gx + g->w > CX0 && gy < CY1 && gy + g->h > CY0) {
                const u8 *d = f->d + g->off;
                for (int j = 0; j < g->h; j++) {
                    int py = gy + j;
                    if (py < CY0 || py >= CY1) continue;
                    u32 *row = &BB[py * SW];
                    for (int k = 0; k < g->w; k++) {
                        int a = d[j * g->w + k];
                        int px = gx + k;
                        if (a && px >= CX0 && px < CX1) row[px] = mix(row[px], c, a);
                    }
                }
            }
        }
        x += g->adv;
    }
    return x;
}

int draw_text(const Font *f, int x, int y, u32 c, const char *s)
{
    return draw_text_n(f, x, y, c, s, 1 << 30);
}

void draw_text_c(const Font *f, int cx, int y, u32 c, const char *s)
{
    draw_text(f, cx - text_w(f, s) / 2, y, c, s);
}

void draw_text_r(const Font *f, int rx, int y, u32 c, const char *s)
{
    draw_text(f, rx - text_w(f, s), y, c, s);
}

void draw_text_fit(const Font *f, int x, int y, int maxw, u32 c, const char *s)
{
    if (text_w(f, s) <= maxw) { draw_text(f, x, y, c, s); return; }
    int dots = text_w(f, "...");
    int n = 0, w = 0;
    while (s[n]) {
        const Glyph *g = glyph_of(f, (u8)s[n]);
        int a = g ? g->adv : 0;
        if (w + a + dots > maxw) break;
        w += a; n++;
    }
    x = draw_text_n(f, x, y, c, s, n);
    draw_text(f, x, y, c, "...");
}

/* --------------------------------------------------------------- icons */
void draw_icon_a(const Icon *ic, int x, int y, int alpha)
{
    for (int j = 0; j < ic->h; j++) {
        int py = y + j;
        if (py < CY0 || py >= CY1) continue;
        for (int i = 0; i < ic->w; i++) {
            int px = x + i;
            if (px < CX0 || px >= CX1) continue;
            u32 s = ic->px[j * ic->w + i];
            int a = (int)(s >> 24);
            if (!a) continue;
            if (alpha < 255) a = a * alpha / 255;
            u32 *p = &BB[py * SW + px];
            *p = mix(*p, s & 0xFFFFFF, a);
        }
    }
}
void draw_icon(const Icon *ic, int x, int y) { draw_icon_a(ic, x, y, 255); }

void draw_mask_a(int glyph, int x, int y, u32 c, int al)
{
    const Mask *m = &GLYPHS[glyph];
    for (int j = 0; j < m->h; j++)
        for (int i = 0; i < m->w; i++) {
            int a = m->a[j * m->w + i];
            if (a) plot(x + i, y + j, c, al >= 255 ? a : a * al / 255);
        }
}
void draw_mask(int glyph, int x, int y, u32 c) { draw_mask_a(glyph, x, y, c, 255); }

/* ----------------------------------------------------------- wallpapers */
typedef struct { int x, y, r; u32 col; int str; } Glow;
typedef struct { const char *name; int light; u32 top, bot; Glow g[4]; } WallDef;

static const WallDef WALLS[WALL_COUNT] = {
    { "Auroura", 0, 0x0A1022, 0x1A1040, { {250,350,550,0x16D1B0,150}, {760,300,600,0x7C3AED,170}, {500,950,700,0x2563EB,140}, {900,800,400,0xEC4899,70} } },
    { "Sunset", 0, 0x1A0B24, 0x2B0F1C, { {200,850,600,0xFF7A18,170}, {800,300,600,0xE11D74,150}, {550,120,450,0xFFB347,90}, {500,500,400,0x7C3AED,60} } },
    { "Forest", 0, 0x05120E, 0x0A1F1A, { {300,300,600,0x22C55E,120}, {750,700,600,0x14B8A6,140}, {500,100,400,0xA3E635,60}, {100,900,400,0x0EA5E9,60} } },
    { "Graphite", 0, 0x0F1114, 0x1B1E23, { {300,250,600,0x475569,130}, {800,800,600,0x334155,150}, {600,300,300,0x64748B,60}, {200,800,300,0x1E293B,100} } },
    { "Dawn", 1, 0xDBEAFE, 0xFCE7F3, { {250,300,600,0x93C5FD,160}, {800,250,550,0xF9A8D4,160}, {500,900,700,0xC4B5FD,150}, {900,800,400,0xFDE68A,100} } },
    { "Mint", 1, 0xD1FAE5, 0xE0F2FE, { {300,250,600,0x6EE7B7,150}, {800,700,600,0x7DD3FC,150}, {550,100,400,0xFDE68A,100}, {100,900,400,0xA7F3D0,120} } },
};

const char *wall_name(int s) { return WALLS[s % WALL_COUNT].name; }
int wall_is_light(int s) { return WALLS[s % WALL_COUNT].light; }

#define GRID_MAX 140000                     /* enough for 3840x2160 (the grid has one cell per 8x8 pixels) */
static u32 *grid;

void wall_render(int style, u32 *out, int w, int h, int stride)
{
    const WallDef *wd = &WALLS[style % WALL_COUNT];
    if (!grid) grid = kalloc(GRID_MAX * sizeof(u32));
    if (!grid) return;
    int gw = (w + 7) / 8 + 2, gh = (h + 7) / 8 + 2;
    if (gw * gh > GRID_MAX) return;
    for (int gy = 0; gy < gh; gy++)
        for (int gx = 0; gx < gw; gx++) {
            int px = gx * 8, py = gy * 8;
            int Y = py * 1000 / h;
            Y = Y > 1000 ? 1000 : Y;
            u32 col = mix(wd->top, wd->bot, Y * 255 / 1000);
            for (int k = 0; k < 4; k++) {
                const Glow *g = &wd->g[k];
                int dx = px - g->x * w / 1000, dy = py - g->y * h / 1000;
                int rp = g->r * w / 1000;
                int d2 = dx * dx + dy * dy, r2 = rp * rp;
                if (d2 >= r2 || r2 == 0) continue;
                int t = 1000 - ((d2 >> 4) * 1000) / ((r2 >> 4) + 1);
                int wgt = t * t / 1000;
                col = mix(col, g->col, wgt * g->str / 1000);
            }
            grid[gy * gw + gx] = col;
        }
    for (int y = 0; y < h; y++) {
        if (gfx_busy_cb && (y & 15) == 0) gfx_busy_cb();
        int gy = y >> 3, fy = (y & 7) * 32;
        u32 *o = out + y * stride;
        for (int x = 0; x < w; x++) {
            int gx = x >> 3, fx = (x & 7) * 32;
            const u32 *g0 = &grid[gy * gw + gx], *g1 = g0 + gw;
            u32 t = mix(g0[0], g0[1], fx), b = mix(g1[0], g1[1], fx);
            u32 c = mix(t, b, fy);
            u32 n = ((u32)x * 1103515245u + (u32)y * 12345u) >> 13 & 1;
            o[x] = ((c >> 1) & 0x7F7F7F) * 2 + n * 0x010101;
        }
    }
}

#define BR 20
#define BD (2 * BR + 1)

static void blur_pass(const u32 *src, u32 *dst, int n, int se, int lines, int ls)
{
    for (int l = 0; l < lines; l++) {
        if (gfx_busy_cb && (l & 31) == 0) gfx_busy_cb();
        const u32 *p = src + l * ls;
        u32 *q = dst + l * ls;
        int sr = 0, sg = 0, sb = 0;
        for (int k = -BR; k <= BR; k++) {
            int i = k < 0 ? 0 : (k > n - 1 ? n - 1 : k);
            u32 c = p[i * se];
            sr += (c >> 16) & 255; sg += (c >> 8) & 255; sb += c & 255;
        }
        for (int i = 0; i < n; i++) {
            q[i * se] = RGB(sr / BD, sg / BD, sb / BD);
            int ia = i + BR + 1; if (ia > n - 1) ia = n - 1;
            int ib = i - BR;     if (ib < 0) ib = 0;
            u32 a = p[ia * se], b = p[ib * se];
            sr += ((a >> 16) & 255) - ((b >> 16) & 255);
            sg += ((a >> 8) & 255) - ((b >> 8) & 255);
            sb += (a & 255) - (b & 255);
        }
    }
}

void wall_build(int style)
{
    wall_render(style, WALL, SW, SH, SW);
    if (gfx_busy_cb) gfx_busy_cb();
    blur_pass(WALL, BB, SW, 1, SH, SW);     /* horizontal -> BB (scratch) */
    blur_pass(BB, BLUR, SH, SW, SW, 1);     /* vertical   -> BLUR */
}

/* -------------------------------------------------------------- cursors */
#define CS 24
static u32 spr[CUR_COUNT][CS * CS];
static const int hot[CUR_COUNT][2] = { {0,0}, {12,12}, {12,12}, {12,12}, {12,12}, {12,12} };
static int cur_kind, cur_vis, cur_x, cur_y;

static const char *ARROW[19] = {
    "X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X",
    "X.......X", "X........X", "X.....XXXXX", "X..X..X", "X.X X..X", "XX  X..X",
    "X    X..X", "     X..X", "      X..X", "      X..X", "       XX"
};

static void spr_outline(int k, const u8 *m)
{
    for (int y = 0; y < CS; y++)
        for (int x = 0; x < CS; x++) {
            u32 v = 0;
            if (m[y * CS + x]) v = 0xFFFFFFFF;
            else {
                for (int j = -1; j <= 1 && !v; j++)
                    for (int i = -1; i <= 1; i++) {
                        int xx = x + i, yy = y + j;
                        if (xx >= 0 && yy >= 0 && xx < CS && yy < CS && m[yy * CS + xx]) { v = 0xFF000000; break; }
                    }
            }
            spr[k][y * CS + x] = v;
        }
}

static void cursors_build(void)
{
    for (int y = 0; y < 19; y++)
        for (int x = 0; ARROW[y][x]; x++) {
            char ch = ARROW[y][x];
            spr[CUR_ARROW][y * CS + x] = ch == 'X' ? 0xFF000000 : ch == '.' ? 0xFFFFFFFF : 0;
        }
    static u8 m[CS * CS];
    memset(m, 0, sizeof m);
    for (int y = 3; y <= 20; y++) { m[y * CS + 11] = 1; m[y * CS + 12] = 1; }
    for (int x = 9; x <= 14; x++) { m[3 * CS + x] = 1; m[20 * CS + x] = 1; }
    spr_outline(CUR_IBEAM, m);
    memset(m, 0, sizeof m);
    for (int x = 5; x <= 18; x++) { m[11 * CS + x] = 1; m[12 * CS + x] = 1; }
    for (int k = 0; k < 5; k++)
        for (int j = 11 - k; j <= 12 + k; j++) { m[j * CS + 2 + k] = 1; m[j * CS + 21 - k] = 1; }
    spr_outline(CUR_EW, m);
    memset(m, 0, sizeof m);
    for (int y = 5; y <= 18; y++) { m[y * CS + 11] = 1; m[y * CS + 12] = 1; }
    for (int k = 0; k < 5; k++)
        for (int i = 11 - k; i <= 12 + k; i++) { m[(2 + k) * CS + i] = 1; m[(21 - k) * CS + i] = 1; }
    spr_outline(CUR_NS, m);
    for (int dir = 0; dir < 2; dir++) {
        memset(m, 0, sizeof m);
        for (int y = 0; y < CS; y++)
            for (int x = 0; x < CS; x++) {
                int u = 2 * x + 1 - CS, v = 2 * y + 1 - CS;
                int a = dir ? u - v : u + v, p = dir ? u + v : u - v;
                int aa = a < 0 ? -a : a, pp = p < 0 ? -p : p;
                if ((pp <= 4 && aa <= 24) || (aa > 24 && aa <= 36 && pp <= 36 - aa)) m[y * CS + x] = 1;
            }
        spr_outline(dir ? CUR_NESW : CUR_NWSE, m);
    }
}

/* write one sprite pixel straight to the framebuffer */
static void fb_put(int x, int y, u32 c)
{
    u8 *row = (u8 *)FB.fb + y * FB.pitch;
    if (FB.bpp == 32) ((u32 *)row)[x] = c;
    else if (FB.bpp == 16) ((u16 *)row)[x] = (u16)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
    else { row[x * 3] = (u8)c; row[x * 3 + 1] = (u8)(c >> 8); row[x * 3 + 2] = (u8)(c >> 16); }
}

static void cursor_paint(int x, int y)
{
    const u32 *s = spr[cur_kind];
    int ox = x - hot[cur_kind][0], oy = y - hot[cur_kind][1];
    for (int j = 0; j < CS; j++) {
        int py = oy + j;
        if (py < 0 || py >= SH) continue;
        for (int i = 0; i < CS; i++) {
            u32 c = s[j * CS + i];
            int px = ox + i;
            if (!(c >> 24) || px < 0 || px >= SW) continue;
            fb_put(px, py, c & 0xFFFFFF);
        }
    }
    shadow_invalidate(ox, oy, CS, CS);                      /* the sprite is on the screen but not in SHADOW: repair it on the next present */
    cur_vis = 1; cur_x = x; cur_y = y;
}

void cursor_kind_set(int k) { cur_kind = (k >= 0 && k < CUR_COUNT) ? k : 0; }

void cursor_move(int x, int y)
{
    if (cur_vis) present_rect(cur_x - 14, cur_y - 14, 2 * CS, 2 * CS);
    cursor_paint(x, y);
}

void cursor_draw_after_present(int x, int y) { cursor_paint(x, y); }

/* ----------------------------------------------------------- fade helper */
static u32 *fade_buf;
static int fa_x0, fa_y0, fa_x1, fa_y1;

void fade_begin(int x, int y, int w, int h)
{
    fa_x0 = x < 0 ? 0 : x; fa_y0 = y < 0 ? 0 : y;
    fa_x1 = x + w > SW ? SW : x + w; fa_y1 = y + h > SH ? SH : y + h;
    if (!fade_buf) fade_buf = kalloc((size_t)SW * SH * 4);
    if (!fade_buf || fa_x1 <= fa_x0) { fa_x1 = fa_x0; return; }
    for (int yy = fa_y0; yy < fa_y1; yy++) memcpy(&fade_buf[yy * SW + fa_x0], &BB[yy * SW + fa_x0], (size_t)(fa_x1 - fa_x0) * 4);
}

void fade_end(int a)
{
    if (a >= 255 || fa_x1 <= fa_x0 || !fade_buf) return;
    for (int yy = fa_y0; yy < fa_y1; yy++)
        for (int xx = fa_x0; xx < fa_x1; xx++) BB[yy * SW + xx] = mix(fade_buf[yy * SW + xx], BB[yy * SW + xx], a);
}

/* -------------------------------------------------------------- present */
/* Video memory is slow to write (uncached or write-combined) and very slow to read. So the last frame that was
 * sent is mirrored in ordinary cached RAM (SHADOW); a frame is compared against it block by block and only the
 * blocks that really changed are written to the screen. Anything that paints straight onto the screen (the
 * mouse pointer) marks its area stale in SHADOW so the next present repairs it. */
static u32 *SHADOW;
#define STALE 0xFF000000u                                /* never equal to a back-buffer pixel (their top byte is 0) */
#define BLK 16                                           /* pixels per compared block */

static void fb_write(int y, int x, int n, const u32 *s)  /* n pixels from the back buffer to the screen */
{
    u8 *d = (u8 *)FB.fb + y * FB.pitch;
    if (FB.bpp == 32) memcpy(d + x * 4, s, (size_t)n * 4);
    else if (FB.bpp == 16) {
        u16 *w = (u16 *)(d + x * 2);
        for (int i = 0; i < n; i++) { u32 c = s[i]; w[i] = (u16)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F)); }
    } else {
        d += x * 3;
        for (int i = 0; i < n; i++) { d[0] = (u8)s[i]; d[1] = (u8)(s[i] >> 8); d[2] = (u8)(s[i] >> 16); d += 3; }
    }
}

void shadow_invalidate(int x, int y, int w, int h)
{
    if (!SHADOW) return;
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > SW) x1 = SW;
    if (y1 > SH) y1 = SH;
    for (int yy = y; yy < y1; yy++) for (int xx = x; xx < x1; xx++) SHADOW[yy * SW + xx] = STALE;
}

void present_rect(int x, int y, int w, int h)
{
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > SW) x1 = SW;
    if (y1 > SH) y1 = SH;
    if (x >= x1 || y >= y1) return;
    for (int yy = y; yy < y1; yy++) {
        const u32 *s = &BB[yy * SW];
        u32 *sh = SHADOW ? &SHADOW[yy * SW] : 0;
        if (!sh) { fb_write(yy, x, x1 - x, s + x); continue; }
        int xx = x;
        while (xx < x1) {
            int e = xx + BLK < x1 ? xx + BLK : x1;
            int same = 1;
            for (int i = xx; i < e; i++) if (s[i] != sh[i]) { same = 0; break; }
            if (same) { xx = e; continue; }
            int run = e;                                           /* extend the run over following changed blocks */
            while (run < x1) {
                int re = run + BLK < x1 ? run + BLK : x1, diff = 0;
                for (int i = run; i < re; i++) if (s[i] != sh[i]) { diff = 1; break; }
                if (!diff) break;
                run = re;
            }
            fb_write(yy, xx, run - xx, s + xx);
            memcpy(sh + xx, s + xx, (size_t)(run - xx) * 4);
            xx = run;
        }
    }
}

void present_full(void)
{
    present_rect(0, 0, SW, SH);
    cur_vis = 0;
}

void gfx_init(const FbInfo *fb, u32 *bb, u32 *wall, u32 *blur)
{
    FB = *fb;
    SW = fb->w; SH = fb->h;
    BB = bb; WALL = wall; BLUR = blur;
    SHADOW = kalloc((size_t)SW * SH * 4);
    if (SHADOW) for (size_t i = 0; i < (size_t)SW * SH; i++) SHADOW[i] = STALE;      /* what is on the screen now is unknown */
    clip_reset();
    cursors_build();
}
