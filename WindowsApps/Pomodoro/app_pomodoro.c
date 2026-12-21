/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Pomodoro (WindowsApps package): focus sessions with short and long breaks.
 * It keeps counting while the window is in the background and sends a notification when a session ends. */
#include "aurora.h"

typedef struct { int mode, running, focus_min, done; u32 end, left; } PSt;      /* mode: 0 focus, 1 short break, 2 long break */

static u32 len_ms(const PSt *s) { return (u32)(s->mode == 0 ? s->focus_min : s->mode == 1 ? 5 : 15) * 60000u; }
static u32 remaining(const PSt *s) { return s->running ? (s->end > NOW ? s->end - NOW : 0) : s->left; }

static void p_init(Window *w) { PSt *s = w->st; memset(s, 0, sizeof *s); s->focus_min = 25; s->left = len_ms(s); }

static void set_mode(PSt *s, int m) { s->mode = m; s->running = 0; s->left = len_ms(s); }

static int p_tick(Window *w)
{
    PSt *s = w->st;
    if (s->running && NOW >= s->end) {
        s->running = 0;
        if (s->mode == 0) { s->done++; set_mode(s, s->done % 4 == 0 ? 2 : 1); notify("Pomodoro", s->mode == 2 ? "Focus session done. Take a long break." : "Focus session done. Take a short break."); }
        else { set_mode(s, 0); notify("Pomodoro", "Break over. Ready to focus?"); }
        return 1;
    }
    return s->running;
}

static void p_draw(Window *w, int x, int y, int cw, int ch)
{
    PSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.side);
    static const char *MN[] = { "Focus", "Short break", "Long break" };
    int bw = (cw - 48 - 16) / 3;
    for (int m = 0; m < 3; m++) ui_button(x + 24 + m * (bw + 8), y + 20, bw, 34, MN[m], m == s->mode ? 1 : 0, -1);
    u32 rem = remaining(s), secs = (rem + 999) / 1000;
    char t[16];
    ksnprintf(t, sizeof t, "%02d:%02d", (int)(secs / 60), (int)(secs % 60));
    int cy = y + 78 + (ch - 300) / 3;
    fill_circle(x + cw / 2, cy + 74, 96, mix(TH.border, TH.window, 60), 255);
    fill_circle(x + cw / 2, cy + 74, 86, TH.side, 255);
    draw_text_c(&F_UIL, x + cw / 2, cy + 74 - F_UIL.line_h / 2, TH.text, t);
    draw_text_c(&F_UIS, x + cw / 2, cy + 74 + 26, s->mode == 0 ? TH.accent : TH.ok, MN[s->mode]);
    int total = (int)len_ms(s), done = total - (int)rem;
    fill_rrect(x + 24, cy + 190, cw - 48, 8, 4, TH.border, 255);
    fill_rrect(x + 24, cy + 190, (cw - 48) * done / (total ? total : 1) + 4, 8, 4, s->mode == 0 ? TH.accent : TH.ok, 255);
    ui_button(x + 24, cy + 212, 130, 40, s->running ? "Pause" : "Start", 1, -1);
    ui_button(x + 164, cy + 212, 100, 40, "Reset", 0, -1);
    ui_button(x + 274, cy + 212, 90, 40, "Skip", 0, -1);
    ksnprintf(t, sizeof t, "Focus %d min", s->focus_min);
    draw_text(&F_UI, x + 24, cy + 272, TH.dim, t);
    ui_button(x + 150, cy + 266, 34, 30, "-", 0, -1);
    ui_button(x + 190, cy + 266, 34, 30, "+", 0, -1);
    ksnprintf(t, sizeof t, "Sessions done: %d", s->done);
    draw_text_r(&F_UI, x + cw - 24, cy + 272, TH.dim, t);
}

static void p_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    PSt *s = w->st;
    int cy = y + 78 + (ch - 300) / 3;
    Event space = { EV_DOWN, x + 30, cy + 220, 1 };                 /* the space bar presses Start/Pause */
    if (e->type == EV_KEY && e->a == ' ') e = &space;
    if (e->type != EV_DOWN || e->c != 1) return;
    int bw = (cw - 48 - 16) / 3, px = e->a, py = e->b;
    if (py >= y + 20 && py < y + 54) for (int m = 0; m < 3; m++) if (px >= x + 24 + m * (bw + 8) && px < x + 24 + m * (bw + 8) + bw) set_mode(s, m);
    if (py >= cy + 212 && py < cy + 252) {
        if (px >= x + 24 && px < x + 154) {
            if (s->running) { s->left = s->end > NOW ? s->end - NOW : 0; s->running = 0; }
            else { s->end = NOW + (s->left ? s->left : len_ms(s)); s->running = 1; }
        } else if (px >= x + 164 && px < x + 264) { s->running = 0; s->left = len_ms(s); }
        else if (px >= x + 274 && px < x + 364) { if (s->mode == 0) { s->done++; set_mode(s, s->done % 4 == 0 ? 2 : 1); } else set_mode(s, 0); }
    }
    if (py >= cy + 266 && py < cy + 296 && !s->running && s->mode == 0) {
        if (px >= x + 150 && px < x + 184 && s->focus_min > 1) s->focus_min = s->focus_min > 5 ? s->focus_min - 5 : s->focus_min - 1;
        else if (px >= x + 190 && px < x + 224 && s->focus_min < 90) s->focus_min += s->focus_min >= 5 ? 5 : 1;
        s->left = len_ms(s);
    }
    request_redraw();
}

#ifdef HOST
int pomo_selftest(void)                                     /* cycle: focus -> short break -> focus ... long break after 4 sessions */
{
    PSt s; memset(&s, 0, sizeof s); s.focus_min = 25; s.left = len_ms(&s);
    if (len_ms(&s) != 25u * 60000u) return 1;
    for (int i = 1; i <= 4; i++) {
        s.done++; set_mode(&s, s.done % 4 == 0 ? 2 : 1);
        if (s.mode != (i == 4 ? 2 : 1) || len_ms(&s) != (i == 4 ? 15u : 5u) * 60000u) return 2;
        set_mode(&s, 0);
    }
    return 0;
}
#endif

const App app_pomodoro = { "Pomodoro", IC_POMO, 400, 540, 380, 500, (int)sizeof(PSt), p_init, p_draw, p_event, p_tick, 0 };
