/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - 2048 (WindowsApps package) */
#include "aurora.h"

typedef struct { int g[16], score, best, over; } GSt;

static void spawn(GSt *s)
{
    int free_[16], n = 0;
    for (int i = 0; i < 16; i++) if (!s->g[i]) free_[n++] = i;
    if (n) s->g[free_[krand() % (u32)n]] = (krand() % 10) ? 2 : 4;
}

static void reset(GSt *s) { int b = s->best; memset(s, 0, sizeof *s); s->best = b; spawn(s); spawn(s); }
static void g_init(Window *w) { reset(w->st); }

static int slide(GSt *s, int dx, int dy)
{
    int moved = 0;
    for (int line = 0; line < 4; line++) {
        int v[4], n = 0;
        for (int k = 0; k < 4; k++) {
            int x = dx ? (dx > 0 ? 3 - k : k) : line, y = dy ? (dy > 0 ? 3 - k : k) : line;
            if (s->g[y * 4 + x]) v[n++] = s->g[y * 4 + x];
        }
        int out[4] = { 0, 0, 0, 0 }, o = 0;
        for (int k = 0; k < n; k++) {
            if (k + 1 < n && v[k] == v[k + 1]) { out[o++] = v[k] * 2; s->score += v[k] * 2; k++; }
            else out[o++] = v[k];
        }
        for (int k = 0; k < 4; k++) {
            int x = dx ? (dx > 0 ? 3 - k : k) : line, y = dy ? (dy > 0 ? 3 - k : k) : line;
            if (s->g[y * 4 + x] != out[k]) moved = 1;
            s->g[y * 4 + x] = out[k];
        }
    }
    return moved;
}

static int can_move(const GSt *s)
{
    for (int i = 0; i < 16; i++) {
        if (!s->g[i]) return 1;
        if (i % 4 < 3 && s->g[i] == s->g[i + 1]) return 1;
        if (i < 12 && s->g[i] == s->g[i + 4]) return 1;
    }
    return 0;
}

static u32 tile_col(int v)
{
    static const u32 C[] = { 0xEEE4DA, 0xEDE0C8, 0xF2B179, 0xF59563, 0xF67C5F, 0xF65E3B, 0xEDCF72, 0xEDCC61, 0xEDC850, 0xEDC53F, 0xEDC22E };
    int k = 0;
    for (int t = v; t > 2; t >>= 1) k++;
    return C[k > 10 ? 10 : k];
}

static void g_draw(Window *w, int x, int y, int cw, int ch)
{
    GSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.side);
    int sz = (cw - 48 < ch - 120 ? cw - 48 : ch - 120), cell = (sz - 5 * 8) / 4;
    int bx = x + (cw - sz) / 2, by = y + 90;
    char t[48];
    ksnprintf(t, sizeof t, "Score  %d      Best  %d", s->score, s->best);
    draw_text(&F_UIB, x + 24, y + 20, TH.text, t);
    draw_text(&F_UIS, x + 24, y + 46, TH.dim, "Arrow keys or WASD. Merge tiles to reach 2048.");
    ui_button(x + cw - 112, y + 16, 88, 32, "New game", 0, -1);
    fill_rrect(bx, by, sz, sz, 10, TH.border, 255);
    for (int i = 0; i < 16; i++) {
        int tx = bx + 8 + (i % 4) * (cell + 8), ty = by + 8 + (i / 4) * (cell + 8);
        fill_rrect(tx, ty, cell, cell, 8, s->g[i] ? tile_col(s->g[i]) : mix(TH.border, TH.window, 70), 255);
        if (s->g[i]) { ksnprintf(t, sizeof t, "%d", s->g[i]); draw_text_c(&F_UIL, tx + cell / 2, ty + cell / 2 - F_UIL.line_h / 2, s->g[i] <= 4 ? 0x5A4A3A : 0xFFFFFF, t); }
    }
    if (s->over) { blend_rect(bx, by, sz, sz, 0xFFFFFF, 120); draw_text_c(&F_UIL, bx + sz / 2, by + sz / 2 - 12, 0x222222, "Game over"); }
}

static void g_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    GSt *s = w->st;
    if (e->type == EV_DOWN && e->c == 1 && e->a >= x + cw - 112 && e->b >= y + 16 && e->b < y + 48) { reset(s); request_redraw(); return; }
    if (e->type != EV_KEY || s->over) return;
    int k = e->a, dx = 0, dy = 0;
    if (k == K_LEFT || k == 'a') dx = -1; else if (k == K_RIGHT || k == 'd') dx = 1;
    else if (k == K_UP || k == 'w') dy = -1; else if (k == K_DOWN || k == 's') dy = 1; else return;
    if (slide(s, dx, dy)) { spawn(s); if (s->score > s->best) s->best = s->score; if (!can_move(s)) s->over = 1; }
    request_redraw();
}

const App app_2048 = { "2048", IC_G2048, 480, 560, 380, 440, (int)sizeof(GSt), g_init, g_draw, g_event, 0, 0 };
