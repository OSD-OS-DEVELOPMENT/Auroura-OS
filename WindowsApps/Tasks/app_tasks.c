/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Tasks: a to-do list saved to Documents/Tasks.txt (WindowsApps package) */
#include "aurora.h"

#define MAXT 24
typedef struct { char t[MAXT][60]; u8 done[MAXT]; int n, scroll; TI ti; } TaskSt;

static int file_node(int create)
{
    int d = fs_user_dir("Documents");
    int f = fs_find(d, "Tasks.txt");
    if (f < 0 && create) f = fs_create(d, "Tasks.txt");
    return f;
}

static void save(TaskSt *s)
{
    char buf[MAXT * 64];
    int o = 0;
    for (int i = 0; i < s->n; i++) o += ksnprintf(buf + o, (int)sizeof buf - o, "[%c] %s\n", s->done[i] ? 'x' : ' ', s->t[i]);
    int f = file_node(1);
    if (f > 0) fs_write(f, buf, o);
}

static void t_init(Window *w)
{
    TaskSt *s = w->st;
    ti_init(&s->ti, 56);
    int f = file_node(0);
    if (f > 0 && fs_nodes[f].data) {
        const char *p = fs_nodes[f].data;
        while (*p && s->n < MAXT) {
            if (p[0] == '[' && p[2] == ']') {
                s->done[s->n] = p[1] == 'x';
                int k = 0;
                for (const char *q = p + 4; *q && *q != '\n' && k < 59; q++) s->t[s->n][k++] = *q;
                s->n++;
            }
            while (*p && *p != '\n') p++;
            if (*p) p++;
        }
    }
}

static void t_draw(Window *w, int x, int y, int cw, int ch)
{
    TaskSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.window);
    draw_text(&F_UIL, x + 24, y + 16, TH.text, "My tasks");
    int left = 0;
    for (int i = 0; i < s->n; i++) left += !s->done[i];
    char t[40];
    ksnprintf(t, sizeof t, "%d to do, %d done", left, s->n - left);
    draw_text(&F_UIS, x + 24, y + 48, TH.dim, t);
    for (int i = 0; i < s->n; i++) {
        int ry = y + 76 + i * 40;
        if (ry + 36 > y + ch - 64) break;
        fill_rrect(x + 16, ry, cw - 32, 36, 8, TH.card, 255);
        rrect_bordered(x + 28, ry + 8, 20, 20, 5, s->done[i] ? TH.accent : TH.field, s->done[i] ? TH.accent : TH.faint);
        if (s->done[i]) draw_mask(GL_CHECK, x + 30, ry + 10, TH.on_accent);
        draw_text_fit(&F_UI, x + 60, ry + 9, cw - 140, s->done[i] ? TH.faint : TH.text, s->t[i]);
        ui_icon_button(x + cw - 56, ry + 2, 32, 32, GL_TRASH, 1);
    }
    ti_draw(&s->ti, x + 16, y + ch - 52, cw - 130, 36, 1, "Add a task and press Enter");
    ui_button(x + cw - 106, y + ch - 52, 90, 36, "Add", 1, -1);
}

static void add(TaskSt *s)
{
    if (!s->ti.len || s->n >= MAXT) return;
    kscopy(s->t[s->n], s->ti.b, 60);
    s->done[s->n++] = 0;
    ti_set(&s->ti, "");
    save(s);
}

static void t_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    TaskSt *s = w->st;
    if (e->type == EV_KEY) { int r = ti_key(&s->ti, e); if (r == 2) add(s); if (r) request_redraw(); return; }
    if (e->type != EV_DOWN || e->c != 1) return;
    if (e->b >= y + ch - 52 && e->b < y + ch - 16) {
        if (e->a >= x + cw - 106) add(s); else ti_click(&s->ti, x + 16, cw - 130, e->a);
    }
    for (int i = 0; i < s->n; i++) {
        int ry = y + 76 + i * 40;
        if (e->b < ry || e->b >= ry + 36) continue;
        if (e->a >= x + cw - 56) { memmove(s->t[i], s->t[i + 1], (size_t)(s->n - i - 1) * 60); memmove(s->done + i, s->done + i + 1, (size_t)(s->n - i - 1)); s->n--; save(s); }
        else if (e->a >= x + 28 && e->a < x + 220) { s->done[i] = !s->done[i]; save(s); }
        break;
    }
    request_redraw();
}

const App app_tasks = { "Tasks", IC_TASKS, 480, 540, 380, 340, (int)sizeof(TaskSt), t_init, t_draw, t_event, 0, 1 };
