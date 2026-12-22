/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Monitor: live CPU graph, memory and a task list (WindowsApps package) */
#include "aurora.h"

typedef struct { int cpu[80], n, sel; u32 last; } MonSt;

static int m_tick(Window *w)
{
    MonSt *s = w->st;
    if (NOW - s->last < 1000 && s->n) return 0;
    s->last = NOW;
    if (s->n == 80) { memmove(s->cpu, s->cpu + 1, 79 * sizeof(int)); s->n--; }
    s->cpu[s->n++] = hal_cpu_pct();
    return 1;
}

static void m_init(Window *w) { ((MonSt *)w->st)->sel = -1; m_tick(w); }

static void m_draw(Window *w, int x, int y, int cw, int ch)
{
    MonSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.window);
    char t[80];
    fill_rrect(x + 16, y + 16, cw - 32, 150, 10, TH.card, 255);
    ksnprintf(t, sizeof t, "CPU  %d%%", s->n ? s->cpu[s->n - 1] : 0);
    draw_text(&F_UIB, x + 32, y + 26, TH.text, t);
    int gx = x + 32, gy = y + 54, gw = cw - 64, gh = 98;
    fill_rect(gx, gy, gw, gh, mix(TH.card, TH.border, 90));
    int bw = gw / 80 > 0 ? gw / 80 : 1;
    for (int i = 0; i < s->n; i++) {
        int h = s->cpu[i] * gh / 100;
        if (h < 2) h = 2;
        fill_rect(gx + gw - (s->n - i) * bw, gy + gh - h, bw > 1 ? bw - 1 : 1, h, TH.accent);
    }
    int used = (int)(kheap_used() / 1024), total = (int)(kheap_size() / 1024);
    fill_rrect(x + 16, y + 178, cw - 32, 62, 10, TH.card, 255);
    ksnprintf(t, sizeof t, "Memory   %d MB of %d MB in use  (%d MB installed)", used / 1024, total / 1024, hal_ram_mb());
    draw_text(&F_UI, x + 32, y + 188, TH.text, t);
    fill_rrect(x + 32, y + 216, cw - 64, 8, 4, TH.border, 255);
    fill_rrect(x + 32, y + 216, (cw - 64) * used / (total ? total : 1) + 4, 8, 4, TH.ok, 255);
    int ty = y + 254;
    draw_text(&F_UIS, x + 32, ty, TH.faint, "Task");
    draw_text(&F_UIS, x + cw / 2, ty, TH.faint, "State");
    draw_text(&F_UIS, x + cw - 150, ty, TH.faint, "Window size");
    for (int i = 0; i < nz; i++) {
        int ry = ty + 20 + i * 28;
        if (ry + 28 > y + ch - 56) break;
        const Window *p = zorder[i];
        if (i == s->sel) fill_rrect(x + 16, ry, cw - 32, 26, 6, mix(TH.window, TH.accent, 55), 255);
        else if (ui_hot(x + 16, ry, cw - 32, 26)) fill_rrect(x + 16, ry, cw - 32, 26, 6, TH.hover, 255);
        draw_icon(&ICONS16[p->app->icon], x + 28, ry + 5);
        draw_text(&F_UI, x + 52, ry + 4, TH.text, p->app->name);
        draw_text(&F_UI, x + cw / 2, ry + 4, TH.dim, p->minimized ? "Minimized" : "Running");
        ksnprintf(t, sizeof t, "%d x %d", p->w, p->h);
        draw_text(&F_UI, x + cw - 150, ry + 4, TH.dim, t);
    }
    ui_button(x + cw - 128, y + ch - 46, 112, 34, "End task", 3, -1);
}

static void m_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    MonSt *s = w->st;
    if (e->type != EV_DOWN || e->c != 1) return;
    int ty = y + 254;
    if (e->b >= ty + 20 && e->b < y + ch - 56) {
        int i = (e->b - ty - 20) / 28;
        s->sel = i < nz ? i : -1;
    } else if (e->a >= x + cw - 128 && e->b >= y + ch - 46 && s->sel >= 0 && s->sel < nz) {
        Window *victim = zorder[s->sel];
        if (victim != w) { wm_close(victim); s->sel = -1; }
    }
    request_redraw();
}

const App app_monitor = { "Monitor", IC_MONITOR, 600, 520, 460, 440, (int)sizeof(MonSt), m_init, m_draw, m_event, m_tick, 0 };
