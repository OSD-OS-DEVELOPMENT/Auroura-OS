/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Calendar (WindowsApps package) */
#include "aurora.h"

typedef struct { int year, month; } CalSt;
static const char *MN[] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };

static int dim(int y, int m) { static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; return (m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0)) ? 29 : d[m - 1]; }
static int wday(int y, int m, int d) { static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 }; if (m < 3) y--; return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7; }

static void cal_init(Window *w)
{
    CalSt *s = w->st;
    DateTime d;
    os_local_time(&d);
    s->year = d.year; s->month = d.month;
}

static void cal_draw(Window *w, int x, int y, int cw, int ch)
{
    CalSt *s = w->st;
    DateTime now;
    os_local_time(&now);
    fill_rect(x, y, cw, ch, TH.window);
    char t[40];
    ksnprintf(t, sizeof t, "%s %d", MN[s->month - 1], s->year);
    draw_text(&F_UIL, x + 24, y + 18, TH.text, t);
    ui_icon_button(x + cw - 96, y + 16, 36, 34, GL_LEFT, 1);
    ui_icon_button(x + cw - 56, y + 16, 36, 34, GL_ARROW, 1);
    static const char *wd[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    int gw = (cw - 48) / 7, gh = (ch - 130) / 6;
    for (int i = 0; i < 7; i++) draw_text_c(&F_UIS, x + 24 + i * gw + gw / 2, y + 70, TH.faint, wd[i]);
    int first = wday(s->year, s->month, 1), n = dim(s->year, s->month);
    for (int d = 1; d <= n; d++) {
        int idx = first + d - 1, cx = x + 24 + (idx % 7) * gw, cy = y + 94 + (idx / 7) * gh;
        int today = d == now.day && s->month == now.month && s->year == now.year;
        if (today) fill_rrect(cx + 3, cy + 3, gw - 6, gh - 6, 8, TH.accent, 255);
        else if (ui_hot(cx, cy, gw, gh)) fill_rrect(cx + 3, cy + 3, gw - 6, gh - 6, 8, TH.hover, 255);
        ksnprintf(t, sizeof t, "%d", d);
        draw_text_c(&F_UI, cx + gw / 2, cy + gh / 2 - F_UI.line_h / 2, today ? TH.on_accent : TH.text, t);
    }
}

static void cal_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    CalSt *s = w->st;
    if (e->type != EV_DOWN || e->c != 1 || e->b < y + 16 || e->b >= y + 50) return;
    if (e->a >= x + cw - 96 && e->a < x + cw - 60) { if (--s->month < 1) { s->month = 12; s->year--; } }
    else if (e->a >= x + cw - 56 && e->a < x + cw - 20) { if (++s->month > 12) { s->month = 1; s->year++; } }
    request_redraw();
}

const App app_calendar = { "Calendar", IC_CALENDAR, 560, 520, 420, 400, (int)sizeof(CalSt), cal_init, cal_draw, cal_event, 0, 0 };
