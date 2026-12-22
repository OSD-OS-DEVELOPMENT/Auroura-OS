/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Calculator (WindowsApps package, installed from the Astro Store) */
#include "aurora.h"

typedef struct { char expr[64]; char res[48]; int len, shown; } CalcSt;
static const char *KEYS[20] = { "C", "(", ")", "/", "7", "8", "9", "*", "4", "5", "6", "-", "1", "2", "3", "+", "0", ".", "<", "=" };
#define DISP_H 130

static void press(CalcSt *s, const char *k)
{
    if (k[0] == 'C') { s->len = 0; s->expr[0] = s->res[0] = 0; s->shown = 0; return; }
    if (k[0] == '<') { if (s->len) s->expr[--s->len] = 0; s->res[0] = 0; return; }
    if (k[0] == '=') {
        if (eval_math(s->expr, s->res, sizeof s->res)) { s->shown = 1; }
        else kscopy(s->res, "Error", sizeof s->res);
        return;
    }
    if (s->shown && (kisdigit(k[0]) || k[0] == '(' || k[0] == '.')) { s->len = 0; s->expr[0] = 0; }
    if (s->shown && !kisdigit(k[0]) && s->res[0] != 'E') { kscopy(s->expr, s->res, sizeof s->expr); s->len = klen(s->expr); }
    s->shown = 0; s->res[0] = 0;
    if (s->len < 60) { s->expr[s->len++] = k[0]; s->expr[s->len] = 0; }
}

static void cell(int i, int x, int y, int cw, int ch, int *bx, int *by, int *bw, int *bh)
{
    int gh = ch - DISP_H - 24;
    *bw = (cw - 40) / 4; *bh = (gh - 4 * 8) / 5;
    *bx = x + 16 + (i % 4) * (*bw + 8); *by = y + DISP_H + 12 + (i / 4) * (*bh + 8);
}

static void c_draw(Window *w, int x, int y, int cw, int ch)
{
    CalcSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.window);
    fill_rrect(x + 16, y + 16, cw - 32, DISP_H - 24, 10, TH.card, 255);
    draw_text_r(&F_UI, x + cw - 32, y + 28, TH.dim, s->res[0] ? s->expr : "");
    const char *big = s->res[0] ? s->res : (s->expr[0] ? s->expr : "0");
    clip_push(x + 24, y + 16, cw - 48, DISP_H - 24);
    draw_text_r(&F_UIL, x + cw - 32, y + 64, s->res[0] == 'E' ? TH.danger : TH.text, big);
    clip_pop();
    for (int i = 0; i < 20; i++) {
        int bx, by, bw, bh;
        cell(i, x, y, cw, ch, &bx, &by, &bw, &bh);
        int op = i % 4 == 3 || i == 0 || i == 18;
        ui_button(bx, by, bw, bh, KEYS[i], i == 19 ? 1 : (op ? 0 : 2), -1);
        if (i != 19 && !op) rrect_bordered(bx, by, bw, bh, 6, ui_hot(bx, by, bw, bh) ? TH.hover : TH.field, TH.border), draw_text_c(&F_UIB, bx + bw / 2, by + (bh - F_UIB.line_h) / 2, TH.text, KEYS[i]);
    }
}

static void c_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    CalcSt *s = w->st;
    if (e->type == EV_DOWN && e->c == 1) {
        for (int i = 0; i < 20; i++) {
            int bx, by, bw, bh;
            cell(i, x, y, cw, ch, &bx, &by, &bw, &bh);
            if (e->a >= bx && e->a < bx + bw && e->b >= by && e->b < by + bh) press(s, KEYS[i]);
        }
    } else if (e->type == EV_KEY) {
        int k = e->a;
        if ((k >= '0' && k <= '9') || k == '+' || k == '-' || k == '*' || k == '/' || k == '(' || k == ')' || k == '.') { char t[2] = { (char)k, 0 }; press(s, t); }
        else if (k == 'x') press(s, "*");
        else if (k == K_ENTER || k == '=') press(s, "=");
        else if (k == K_BACKSPACE) press(s, "<");
        else if (k == K_ESC || k == 'c') press(s, "C");
        else return;
    } else return;
    request_redraw();
}

const App app_calc = { "Calculator", IC_CALC, 340, 480, 280, 400, (int)sizeof(CalcSt), 0, c_draw, c_event, 0, 0 };
