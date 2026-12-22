/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Clock: clock face, stopwatch and timer (WindowsApps package) */
#include "aurora.h"

typedef struct { int tab; u32 sw_start, sw_acc; int sw_run; int tmin, tsec; u32 t_end; int t_run; } ClockSt;
static const short S15[16] = { 0, 105, 208, 309, 407, 500, 588, 669, 743, 809, 866, 914, 951, 978, 995, 1000 };

static int isin(int i)
{
    i = ((i % 60) + 60) % 60;
    int q = i / 15, r = i % 15;
    return q == 0 ? S15[r] : q == 1 ? S15[15 - r] : q == 2 ? -S15[r] : -S15[15 - r];
}
static int icos(int i) { return isin(i + 15); }

static void line(int x0, int y0, int x1, int y1, u32 c, int th)
{
    int n = (x1 > x0 ? x1 - x0 : x0 - x1) + (y1 > y0 ? y1 - y0 : y0 - y1);
    for (int i = 0; i <= n; i++) fill_circle(x0 + (x1 - x0) * i / (n ? n : 1), y0 + (y1 - y0) * i / (n ? n : 1), th, c, 255);
}

static int c_tick(Window *w)
{
    ClockSt *s = w->st;
    if (s->t_run && NOW >= s->t_end) { s->t_run = 0; notify("Timer", "Time's up!"); }
    return s->tab == 0 || s->sw_run || s->t_run;
}

static void c_draw(Window *w, int x, int y, int cw, int ch)
{
    ClockSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.window);
    static const char *tabs[3] = { "Clock", "Stopwatch", "Timer" };
    for (int i = 0; i < 3; i++) ui_button(x + 16 + i * 108, y + 12, 100, 32, tabs[i], s->tab == i ? 1 : 0, -1);
    int cx = x + cw / 2, cy = y + 60 + (ch - 60) / 2 - 20;
    char t[40];
    if (s->tab == 0) {
        DateTime d;
        os_local_time(&d);
        int R = (ch - 170) / 2 < 130 ? (ch - 170) / 2 : 130;
        if (R < 50) R = 50;
        fill_circle(cx, cy - 10, R + 4, TH.border, 255);
        fill_circle(cx, cy - 10, R, TH.card, 255);
        for (int i = 0; i < 60; i += 5) { int a = R - 6, b = R - (i % 15 ? 10 : 16); line(cx + isin(i) * a / 1000, cy - 10 - icos(i) * a / 1000, cx + isin(i) * b / 1000, cy - 10 - icos(i) * b / 1000, TH.dim, 1); }
        int hh = (d.hour % 12) * 5 + d.min / 12;
        line(cx, cy - 10, cx + isin(hh) * R * 5 / 10 / 1000, cy - 10 - icos(hh) * R * 5 / 10 / 1000, TH.text, 3);
        line(cx, cy - 10, cx + isin(d.min) * R * 78 / 100 / 1000, cy - 10 - icos(d.min) * R * 78 / 100 / 1000, TH.text, 2);
        line(cx, cy - 10, cx + isin(d.sec) * R * 88 / 100 / 1000, cy - 10 - icos(d.sec) * R * 88 / 100 / 1000, TH.accent, 1);
        fill_circle(cx, cy - 10, 5, TH.accent, 255);
        os_fmt_time(t, sizeof t, &d, 1);
        draw_text_c(&F_UIL, cx, cy + R + 8, TH.text, t);
    } else if (s->tab == 1) {
        u32 el = s->sw_acc + (s->sw_run ? NOW - s->sw_start : 0);
        ksnprintf(t, sizeof t, "%02d:%02d.%02d", (int)(el / 60000), (int)(el / 1000 % 60), (int)(el / 10 % 100));
        draw_text_c(&F_HUGE, cx, cy - 60, TH.text, t);
        ui_button(cx - 110, cy + 50, 100, 38, s->sw_run ? "Stop" : "Start", 1, -1);
        ui_button(cx + 10, cy + 50, 100, 38, "Reset", 0, -1);
    } else {
        int left = s->t_run ? (int)((s->t_end - NOW) / 1000) + 1 : s->tmin * 60 + s->tsec;
        ksnprintf(t, sizeof t, "%02d:%02d", left / 60, left % 60);
        draw_text_c(&F_HUGE, cx, cy - 60, TH.text, t);
        ui_button(cx - 160, cy + 50, 60, 38, "-1m", 0, -1); ui_button(cx - 94, cy + 50, 60, 38, "+1m", 0, -1);
        ui_button(cx - 28, cy + 50, 90, 38, s->t_run ? "Cancel" : "Start", 1, -1);
        ui_button(cx + 68, cy + 50, 90, 38, "Reset", 0, -1);
    }
}

static void c_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    ClockSt *s = w->st;
    if (e->type != EV_DOWN || e->c != 1) return;
    int cx = x + cw / 2, cy = y + 60 + (ch - 60) / 2 - 20;
    if (e->b >= y + 12 && e->b < y + 44) for (int i = 0; i < 3; i++) if (e->a >= x + 16 + i * 108 && e->a < x + 116 + i * 108) s->tab = i;
    if (e->b >= cy + 50 && e->b < cy + 88) {
        if (s->tab == 1) {
            if (e->a >= cx - 110 && e->a < cx - 10) { if (s->sw_run) { s->sw_acc += NOW - s->sw_start; s->sw_run = 0; } else { s->sw_start = NOW; s->sw_run = 1; } }
            else if (e->a >= cx + 10 && e->a < cx + 110) { s->sw_acc = 0; s->sw_run = 0; }
        } else if (s->tab == 2) {
            if (e->a >= cx - 160 && e->a < cx - 100 && s->tmin > 0) s->tmin--;
            else if (e->a >= cx - 94 && e->a < cx - 34 && s->tmin < 99) s->tmin++;
            else if (e->a >= cx - 28 && e->a < cx + 62) { if (s->t_run) s->t_run = 0; else if (s->tmin || s->tsec) { s->t_end = NOW + (u32)(s->tmin * 60 + s->tsec) * 1000; s->t_run = 1; } }
            else if (e->a >= cx + 68 && e->a < cx + 158) { s->tmin = s->tsec = 0; s->t_run = 0; }
        }
    }
    request_redraw();
}

const App app_clock = { "Clock", IC_CLOCK, 520, 520, 420, 440, (int)sizeof(ClockSt), 0, c_draw, c_event, c_tick, 0 };
