/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Paint (WindowsApps package) */
#include "aurora.h"

#define PW 640
#define PH 400
#define TB 52
typedef struct { u8 px[PW * PH]; int color, size, drawing, lx, ly; } PaintSt;
static const u32 PAL[16] = { 0x111111, 0x6B7280, 0xEF4444, 0xF97316, 0xFACC15, 0x22C55E, 0x14B8A6, 0x3B82F6,
                             0x8B5CF6, 0xEC4899, 0x92400E, 0x166534, 0x1E3A8A, 0xD1D5DB, 0x22D3EE, 0xFFFFFF };
static const int SIZES[4] = { 1, 3, 6, 12 };

static void p_init(Window *w)
{
    PaintSt *s = w->st;
    memset(s->px, 15, sizeof s->px);
    s->color = 0; s->size = 1;
}

static void dab(PaintSt *s, int cx, int cy)
{
    int r = SIZES[s->size];
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++) {
            int x = cx + dx, y = cy + dy;
            if (dx * dx + dy * dy <= r * r + r && x >= 0 && y >= 0 && x < PW && y < PH) s->px[y * PW + x] = (u8)s->color;
        }
}

static void stroke(PaintSt *s, int x0, int y0, int x1, int y1)
{
    int n = (x1 > x0 ? x1 - x0 : x0 - x1) + (y1 > y0 ? y1 - y0 : y0 - y1);
    if (n < 1) n = 1;
    for (int i = 0; i <= n; i++) dab(s, x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n);
}

static void p_draw(Window *w, int x, int y, int cw, int ch)
{
    PaintSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.side);
    fill_rect(x, y, cw, TB, TH.window);
    hline(x, y + TB - 1, cw, TH.border, 255);
    for (int i = 0; i < 16; i++) {
        int sx = x + 12 + (i % 8) * 26, sy = y + 4 + (i / 8) * 22;
        fill_rrect(sx - 2, sy - 2, 22, 22, 5, s->color == i ? TH.accent : TH.window, 255);
        fill_rrect(sx, sy, 18, 18, 4, PAL[i], 255);
    }
    for (int i = 0; i < 4; i++) {
        int bx = x + 236 + i * 40;
        fill_rrect(bx, y + 8, 34, 34, 6, s->size == i ? mix(TH.window, TH.accent, 80) : (ui_hot(bx, y + 8, 34, 34) ? TH.hover : TH.field), 255);
        fill_circle(bx + 17, y + 25, SIZES[i] / 2 + 2, TH.text, 255);
    }
    ui_button(x + cw - 92, y + 10, 80, 32, "Clear", 0, GL_TRASH);
    static u32 row[PW];
    int cx = x + 12, cy = y + TB + 8;
    for (int j = 0; j < PH; j++) {
        for (int i = 0; i < PW; i++) row[i] = PAL[s->px[j * PW + i] & 15];
        blit(cx, cy + j, PW, 1, row, PW);
    }
}

static void p_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    PaintSt *s = w->st;
    int cx = e->a - (x + 12), cy = e->b - (y + TB + 8);
    if (e->type == EV_DOWN && e->c == 1) {
        if (e->b < y + TB) {
            for (int i = 0; i < 16; i++) {
                int sx = x + 12 + (i % 8) * 26, sy = y + 4 + (i / 8) * 22;
                if (e->a >= sx && e->a < sx + 18 && e->b >= sy && e->b < sy + 18) s->color = i;
            }
            for (int i = 0; i < 4; i++) if (e->a >= x + 236 + i * 40 && e->a < x + 270 + i * 40 && e->b >= y + 8 && e->b < y + 42) s->size = i;
            if (e->a >= x + cw - 92 && e->a < x + cw - 12) memset(s->px, 15, sizeof s->px);
        } else if (cx >= 0 && cy >= 0 && cx < PW && cy < PH) {
            s->drawing = 1; s->lx = cx; s->ly = cy; dab(s, cx, cy);
        }
    } else if (e->type == EV_MOVE && s->drawing) {
        stroke(s, s->lx, s->ly, cx, cy); s->lx = cx; s->ly = cy;
    } else if (e->type == EV_UP) s->drawing = 0;
    else return;
    request_redraw();
}

const App app_paint = { "Paint", IC_PAINT, 700, 520, 420, 300, (int)sizeof(PaintSt), p_init, p_draw, p_event, 0, 0 };
