/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Snake (WindowsApps package) */
#include "aurora.h"

#define GW 24
#define GH 16
#define CELL 22
typedef struct { u8 bx[GW * GH], by[GW * GH]; int len, dx, dy, ndx, ndy, fx, fy, score, best, over, started; u32 next; } SnakeSt;

static void food(SnakeSt *s)
{
    for (int tries = 0; tries < 200; tries++) {
        int x = (int)(krand() % GW), y = (int)(krand() % GH), ok = 1;
        for (int i = 0; i < s->len; i++) if (s->bx[i] == x && s->by[i] == y) ok = 0;
        if (ok) { s->fx = x; s->fy = y; return; }
    }
}

static void reset(SnakeSt *s)
{
    int best = s->best;
    memset(s, 0, sizeof *s);
    s->best = best;
    s->len = 3; s->dx = s->ndx = 1;
    for (int i = 0; i < 3; i++) { s->bx[i] = (u8)(8 - i); s->by[i] = GH / 2; }
    food(s);
}

static void sn_init(Window *w) { reset(w->st); }

static int sn_tick(Window *w)
{
    SnakeSt *s = w->st;
    if (!s->started || s->over || NOW < s->next) return 0;
    int sp = 150 - s->score * 4;
    s->next = NOW + (u32)(sp < 70 ? 70 : sp);
    s->dx = s->ndx; s->dy = s->ndy;
    int nx = s->bx[0] + s->dx, ny = s->by[0] + s->dy;
    if (nx < 0 || ny < 0 || nx >= GW || ny >= GH) { s->over = 1; return 1; }
    for (int i = 0; i < s->len - 1; i++) if (s->bx[i] == nx && s->by[i] == ny) { s->over = 1; return 1; }
    int eat = nx == s->fx && ny == s->fy;
    int n = eat ? s->len : s->len - 1;
    memmove(s->bx + 1, s->bx, (size_t)n);
    memmove(s->by + 1, s->by, (size_t)n);
    s->bx[0] = (u8)nx; s->by[0] = (u8)ny;
    if (eat) { s->len++; s->score++; if (s->score > s->best) s->best = s->score; food(s); }
    return 1;
}

static void sn_draw(Window *w, int x, int y, int cw, int ch)
{
    SnakeSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.side);
    int bx = x + (cw - GW * CELL) / 2, by = y + 56;
    char t[48];
    ksnprintf(t, sizeof t, "Score  %d      Best  %d", s->score, s->best);
    draw_text(&F_UIB, bx, y + 18, TH.text, t);
    fill_rrect(bx - 4, by - 4, GW * CELL + 8, GH * CELL + 8, 8, TH.border, 255);
    for (int j = 0; j < GH; j++)
        for (int i = 0; i < GW; i++) fill_rect(bx + i * CELL, by + j * CELL, CELL, CELL, (i + j) & 1 ? mix(TH.window, TH.side, 60) : TH.window);
    fill_circle(bx + s->fx * CELL + CELL / 2, by + s->fy * CELL + CELL / 2, CELL / 2 - 3, 0xF43F5E, 255);
    for (int i = s->len - 1; i >= 0; i--)
        fill_rrect(bx + s->bx[i] * CELL + 1, by + s->by[i] * CELL + 1, CELL - 2, CELL - 2, i ? 5 : 8, i ? mix(TH.accent, TH.window, i * 2 > 90 ? 90 : i * 2) : TH.accent_hi, 255);
    if (!s->started || s->over) {
        fill_rrect(bx + 60, by + GH * CELL / 2 - 40, GW * CELL - 120, 80, 12, TH.card, 240);
        draw_text_c(&F_UIL, bx + GW * CELL / 2, by + GH * CELL / 2 - 30, TH.text, s->over ? "Game over" : "Snake");
        draw_text_c(&F_UI, bx + GW * CELL / 2, by + GH * CELL / 2 + 6, TH.dim, "Press Enter to play. Arrow keys or WASD to steer.");
    }
}

static void sn_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    SnakeSt *s = w->st;
    if (e->type != EV_KEY) return;
    int k = e->a;
    if (k == K_ENTER || k == ' ') { if (s->over || !s->started) { reset(s); s->started = 1; s->next = NOW + 200; } }
    else if ((k == K_UP || k == 'w') && s->dy == 0) { s->ndx = 0; s->ndy = -1; }
    else if ((k == K_DOWN || k == 's') && s->dy == 0) { s->ndx = 0; s->ndy = 1; }
    else if ((k == K_LEFT || k == 'a') && s->dx == 0) { s->ndx = -1; s->ndy = 0; }
    else if ((k == K_RIGHT || k == 'd') && s->dx == 0) { s->ndx = 1; s->ndy = 0; }
    request_redraw();
}

const App app_snake = { "Snake", IC_SNAKE, 620, 470, 560, 450, (int)sizeof(SnakeSt), sn_init, sn_draw, sn_event, sn_tick, 0 };
