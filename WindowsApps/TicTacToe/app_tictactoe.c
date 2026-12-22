/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Tic-Tac-Toe (WindowsApps package). You are X; the computer plays perfectly (minimax) and
 * the first move alternates each game. Click a square or press 1-9. */
#include "aurora.h"

typedef struct { s8 b[9]; int res, w, l, d, round; } TT;      /* b: 0 empty, 1 you, 2 computer; res: 0 playing, 1 you won, 2 computer won, 3 draw */

static const u8 LN[8][3] = { { 0, 1, 2 }, { 3, 4, 5 }, { 6, 7, 8 }, { 0, 3, 6 }, { 1, 4, 7 }, { 2, 5, 8 }, { 0, 4, 8 }, { 2, 4, 6 } };

static int winner(const s8 *b) { for (int i = 0; i < 8; i++) if (b[LN[i][0]] && b[LN[i][0]] == b[LN[i][1]] && b[LN[i][1]] == b[LN[i][2]]) return b[LN[i][0]]; return 0; }
static int full(const s8 *b) { for (int i = 0; i < 9; i++) if (!b[i]) return 0; return 1; }

static int minimax(s8 *b, int player, int depth)           /* + for the computer (2), - for you (1); faster wins score higher */
{
    int wv = winner(b);
    if (wv == 2) return 10 - depth;
    if (wv == 1) return depth - 10;
    if (full(b)) return 0;
    int best = player == 2 ? -100 : 100;
    for (int i = 0; i < 9; i++) if (!b[i]) {
        b[i] = (s8)player;
        int sc = minimax(b, 3 - player, depth + 1);
        b[i] = 0;
        if (player == 2 ? sc > best : sc < best) best = sc;
    }
    return best;
}

static void finish(TT *s)
{
    int wv = winner(s->b);
    if (wv == 1) { s->res = 1; s->w++; } else if (wv == 2) { s->res = 2; s->l++; } else if (full(s->b)) { s->res = 3; s->d++; }
}

static void ai_move(TT *s)
{
    int best = -1000, cand[9], nc = 0;
    for (int i = 0; i < 9; i++) if (!s->b[i]) {
        s->b[i] = 2;
        int sc = minimax(s->b, 1, 1);
        s->b[i] = 0;
        if (sc > best) { best = sc; nc = 0; }
        if (sc == best) cand[nc++] = i;
    }
    if (nc) s->b[cand[krand() % (u32)nc]] = 2;
    finish(s);
}

static void newgame(TT *s)
{
    int w = s->w, l = s->l, d = s->d, r = s->round + 1;
    memset(s, 0, sizeof *s);
    s->w = w; s->l = l; s->d = d; s->round = r;
    if (r & 1) ai_move(s);                                    /* the computer starts every other game */
}

static void play(TT *s, int i)
{
    if (s->res || s->b[i]) return;
    s->b[i] = 1;
    finish(s);
    if (!s->res) ai_move(s);
}

static void t_init(Window *w) { TT *s = w->st; memset(s, 0, sizeof *s); }

static void t_draw(Window *w, int x, int y, int cw, int ch)
{
    TT *s = w->st;
    fill_rect(x, y, cw, ch, TH.side);
    int sz = cw - 64 < ch - 150 ? cw - 64 : ch - 150, cell = sz / 3;
    int bx = x + (cw - cell * 3) / 2, by = y + 96;
    char t[64];
    ksnprintf(t, sizeof t, "You %d      Computer %d      Draws %d", s->w, s->l, s->d);
    draw_text(&F_UIB, x + 24, y + 20, TH.text, t);
    draw_text(&F_UIS, x + 24, y + 46, s->res == 1 ? TH.ok : s->res == 2 ? TH.danger : TH.dim,
              s->res == 1 ? "You won! (that should not be possible...)" : s->res == 2 ? "The computer won." : s->res == 3 ? "A draw. Well played." : "You are X. Can you get a draw?");
    ui_button(x + cw - 112, y + 16, 88, 32, "New game", 0, -1);
    fill_rrect(bx - 6, by - 6, cell * 3 + 12, cell * 3 + 12, 12, TH.border, 255);
    for (int i = 0; i < 9; i++) {
        int cx = bx + (i % 3) * cell, cy = by + (i / 3) * cell;
        fill_rrect(cx + 3, cy + 3, cell - 6, cell - 6, 8, mix(TH.border, TH.window, 70), 255);
        int mx = cx + cell / 2, my = cy + cell / 2, r = cell / 3;
        if (s->b[i] == 1) for (int k = -r; k <= r; k += 2) { fill_circle(mx + k, my + k, 4, TH.accent, 255); fill_circle(mx + k, my - k, 4, TH.accent, 255); }
        else if (s->b[i] == 2) { fill_circle(mx, my, r + 2, 0xE5984D, 255); fill_circle(mx, my, r - 6, mix(TH.border, TH.window, 70), 255); }
    }
    if (s->res) for (int i = 0; i < 8; i++) {                                           /* mark the winning line */
        int a = LN[i][0];
        if (s->b[a] && s->b[a] == s->b[LN[i][1]] && s->b[a] == s->b[LN[i][2]]) {
            for (int k = 0; k < 3; k++) { int c = LN[i][k]; fill_circle(bx + (c % 3) * cell + cell / 2, by + (c / 3) * cell + cell - 14, 5, TH.ok, 255); }
        }
    }
}

static void t_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    TT *s = w->st;
    if (e->type == EV_KEY) {
        if (e->a == 'n' || e->a == 'r') newgame(s);
        else if (e->a >= '1' && e->a <= '9') play(s, e->a - '1');
        request_redraw();
        return;
    }
    if (e->type != EV_DOWN || e->c != 1) return;
    if (e->a >= x + cw - 112 && e->a < x + cw - 24 && e->b >= y + 16 && e->b < y + 48) { newgame(s); request_redraw(); return; }
    int sz = cw - 64 < ch - 150 ? cw - 64 : ch - 150, cell = sz / 3, bx = x + (cw - cell * 3) / 2, by = y + 96;
    int cx = (e->a - bx) / cell, cy = (e->b - by) / cell;
    if (e->a >= bx && e->b >= by && cx < 3 && cy < 3) { play(s, cy * 3 + cx); request_redraw(); }
}

#ifdef HOST
static int human_all(TT *s, int *games)                       /* try every possible move of a human; the computer must never lose */
{
    if (s->res) { (*games)++; return s->res == 1 ? 1 : 0; }
    for (int i = 0; i < 9; i++) if (!s->b[i]) {
        TT c = *s;
        play(&c, i);
        if (human_all(&c, games)) return 1;
    }
    return 0;
}

int ttt_selftest(void)
{
    for (int first = 0; first < 2; first++) {
        TT s; memset(&s, 0, sizeof s);
        if (first) ai_move(&s);
        int games = 0;
        if (human_all(&s, &games)) return 1;                  /* a human found a win: the AI is beatable */
        if (games < 30) return 2;                            /* sanity: the search really covered the game tree */
    }
    return 0;
}
#endif

const App app_tictactoe = { "Tic-Tac-Toe", IC_TTT, 420, 520, 340, 420, (int)sizeof(TT), t_init, t_draw, t_event, 0, 0 };
