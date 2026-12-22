/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Minesweeper (WindowsApps package). 9x9, 10 mines, first click is always safe.
 * Left click opens, right click flags, R starts a new game. */
#include "aurora.h"

#define N 9
#define NM 10
typedef struct { u8 mine[N * N], cnt[N * N], st[N * N]; int placed, over, opened, flags; u32 t0, tend; } MSt;   /* st: 0 hidden, 1 open, 2 flag; over: 1 won, 2 lost */

static void ms_init(Window *w) { memset(w->st, 0, sizeof(MSt)); }

static int near(int a, int b) { int dx = a % N - b % N, dy = a / N - b / N; return dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1; }

static void place(MSt *s, int safe)
{
    for (int n = 0; n < NM;) {
        int i = (int)(krand() % (N * N));
        if (s->mine[i] || near(i, safe)) continue;
        s->mine[i] = 1; n++;
    }
    for (int i = 0; i < N * N; i++) { int c = 0; for (int j = 0; j < N * N; j++) c += s->mine[j] && j != i && near(i, j); s->cnt[i] = (u8)c; }
    s->placed = 1; s->t0 = NOW;
}

static void open_cell(MSt *s, int i)                       /* flood fill from an empty cell; each cell is queued at most once */
{
    int stack[N * N], sp = 0;
    if (s->st[i] || s->mine[i]) return;
    s->st[i] = 1; s->opened++; stack[sp++] = i;
    while (sp) {
        int c = stack[--sp];
        if (s->cnt[c]) continue;
        for (int j = 0; j < N * N; j++)
            if (near(c, j) && !s->st[j] && !s->mine[j]) { s->st[j] = 1; s->opened++; stack[sp++] = j; }
    }
}

static void click(MSt *s, int i)
{
    if (s->over || s->st[i]) return;
    if (!s->placed) place(s, i);
    if (s->mine[i]) {
        s->over = 2; s->tend = NOW;
        for (int j = 0; j < N * N; j++) if (s->mine[j]) s->st[j] = 1;
        return;
    }
    open_cell(s, i);
    if (s->opened == N * N - NM) { s->over = 1; s->tend = NOW; for (int j = 0; j < N * N; j++) if (s->mine[j]) s->st[j] = 2; s->flags = NM; }
}

static void flag(MSt *s, int i)
{
    if (s->over || s->st[i] == 1 || !s->placed) return;
    if (s->st[i] == 2) { s->st[i] = 0; s->flags--; } else { s->st[i] = 2; s->flags++; }
}

static void geom(int cw, int ch, int *cell, int *bx, int *by, int x, int y)
{
    int c = (cw - 32) / N < (ch - 120) / N ? (cw - 32) / N : (ch - 120) / N;
    if (c < 20) c = 20;
    *cell = c; *bx = x + (cw - c * N) / 2; *by = y + 84;
}

static void ms_draw(Window *w, int x, int y, int cw, int ch)
{
    MSt *s = w->st;
    int cell, bx, by;
    geom(cw, ch, &cell, &bx, &by, x, y);
    fill_rect(x, y, cw, ch, TH.side);
    u32 secs = s->placed ? ((s->over ? s->tend : NOW) - s->t0) / 1000 : 0;
    char t[64];
    ksnprintf(t, sizeof t, "Mines  %d      Time  %d:%02d", NM - s->flags, (int)(secs / 60), (int)(secs % 60));
    draw_text(&F_UIB, x + 24, y + 20, TH.text, t);
    draw_text(&F_UIS, x + 24, y + 46, s->over == 1 ? TH.ok : s->over == 2 ? TH.danger : TH.dim,
              s->over == 1 ? "You cleared the field!" : s->over == 2 ? "Boom. Press New game to try again." : "Left click opens, right click flags.");
    ui_button(x + cw - 112, y + 16, 88, 32, "New game", 0, -1);
    static const u32 NC[] = { 0, 0x3B82F6, 0x22A55A, 0xE5484D, 0x5B5BD6, 0xB5483C, 0x14A39E, 0x222222, 0x777777 };
    for (int i = 0; i < N * N; i++) {
        int cx = bx + (i % N) * cell, cy = by + (i / N) * cell;
        if (s->st[i] == 1) {
            fill_rect(cx, cy, cell - 1, cell - 1, mix(TH.border, TH.window, 60));
            if (s->mine[i]) { fill_circle(cx + cell / 2, cy + cell / 2, cell / 4, i == 0 ? 0x111111 : 0x222222, 255); fill_circle(cx + cell / 2 - 2, cy + cell / 2 - 2, 2, 0xFFFFFF, 255); }
            else if (s->cnt[i]) { char d[2] = { (char)('0' + s->cnt[i]), 0 }; draw_text_c(&F_UIB, cx + cell / 2, cy + cell / 2 - F_UIB.line_h / 2, NC[s->cnt[i]], d); }
        } else {
            fill_rect(cx, cy, cell - 1, cell - 1, mix(TH.border, 0xFFFFFF, 40));
            fill_rect(cx + 2, cy + 2, cell - 5, cell - 5, mix(TH.border, TH.accent, 55));
            if (s->st[i] == 2) { fill_rect(cx + cell / 2 - 1, cy + cell / 4, 2, cell / 2, 0x222222); fill_rect(cx + cell / 2, cy + cell / 4, cell / 4, cell / 5, 0xE5484D); }
        }
    }
}

static void ms_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    MSt *s = w->st;
    if (e->type == EV_KEY && (e->a == 'r' || e->a == K_F2)) { memset(s, 0, sizeof *s); request_redraw(); return; }
    if (e->type != EV_DOWN) return;
    if (e->c == 1 && e->a >= x + cw - 112 && e->a < x + cw - 24 && e->b >= y + 16 && e->b < y + 48) { memset(s, 0, sizeof *s); request_redraw(); return; }
    int cell, bx, by;
    geom(cw, ch, &cell, &bx, &by, x, y);
    int cx = (e->a - bx) / cell, cy = (e->b - by) / cell;
    if (e->a < bx || e->b < by || cx >= N || cy >= N) return;
    if (e->c == 1) click(s, cy * N + cx); else if (e->c == 2) flag(s, cy * N + cx);
    request_redraw();
}

static int ms_tick(Window *w) { MSt *s = w->st; return s->placed && !s->over; }

#ifdef HOST
int ms_selftest(void)                                       /* many random games: mines, safe first click, flood fill, win/lose */
{
    for (int g = 0; g < 400; g++) {
        MSt s; memset(&s, 0, sizeof s);
        int first = (int)(krand() % (N * N));
        click(&s, first);
        int mines = 0;
        for (int i = 0; i < N * N; i++) mines += s.mine[i];
        if (mines != NM || s.mine[first] || s.over) return 1;
        for (int i = 0; i < N * N; i++) if (s.st[i] == 1 && s.mine[i]) return 2;                 /* opened a mine */
        for (int i = 0; i < N * N; i++) if (s.st[i] == 1 && s.cnt[i] == 0)                      /* an opened empty cell opens all its neighbours */
            for (int j = 0; j < N * N; j++) if (near(i, j) && !s.mine[j] && s.st[j] != 1) return 3;
        for (int i = 0; i < N * N; i++) if (!s.mine[i]) click(&s, i);                            /* open everything safe -> win */
        if (s.over != 1) return 4;
        MSt l; memset(&l, 0, sizeof l); click(&l, first);
        for (int i = 0; i < N * N; i++) if (l.mine[i]) { click(&l, i); break; }
        if (l.over != 2) return 5;
    }
    return 0;
}
#endif

const App app_minesweeper = { "Minesweeper", IC_MINES, 440, 540, 340, 420, (int)sizeof(MSt), ms_init, ms_draw, ms_event, ms_tick, 0 };
