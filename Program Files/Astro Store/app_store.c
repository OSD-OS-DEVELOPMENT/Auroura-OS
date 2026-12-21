/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Astro Store.
 * Packages are manifests under /ProgramData/Store/Packages. Installing one creates
 * /WindowsApps/<Name>/manifest.txt on the (persistent) volume; uninstalling removes the folder.
 * The app code itself is still linked into the kernel in this release; the package system
 * is the real part: install state, files, and per-app folders survive reboots. */
#include "aurora.h"

typedef struct { int app; const char *cat, *desc, *size; } Pkg;
static const Pkg PK[] = {
    { APP_CALC,    "Productivity", "Calculator with keyboard input and decimal maths.", "28 KB" },
    { APP_PAINT,   "Creativity",   "Draw with round brushes and a 16-colour palette.", "31 KB" },
    { APP_MONITOR, "System",       "Live CPU graph, memory use and a task list with End task.", "24 KB" },
    { APP_SNAKE,   "Games",        "The classic. Arrow keys or WASD, speeds up as you grow.", "18 KB" },
    { APP_CLOCK,   "Productivity", "Clock face, stopwatch and a timer that notifies you.", "22 KB" },
    { APP_CALENDAR,"Productivity", "Month calendar with today highlighted.", "14 KB" },
    { APP_TASKS,   "Productivity", "To-do list saved to Documents/Tasks.txt.", "16 KB" },
    { APP_2048,    "Games",        "Slide and merge tiles. Can you reach 2048?", "15 KB" },
    { APP_MINES,   "Games",        "Minesweeper: 9x9, 10 mines. The first click is always safe.", "9 KB" },
    { APP_TTT,     "Games",        "Tic-Tac-Toe against a computer that never loses.", "7 KB" },
    { APP_POMO,    "Productivity", "Pomodoro timer with breaks and notifications.", "8 KB" },
    { APP_CONV,    "Productivity", "Convert length, mass, volume, speed, temperature and data.", "10 KB" },
    { APP_FILES,   "Included",     "Browse and manage files and folders.", "-" },
    { APP_NOTES,   "Included",     "Plain text editor.", "-" },
    { APP_TERM,    "Included",     "Command shell for files, system and look-and-feel.", "-" },
    { APP_SETTINGS,"Included",     "Personalization, system, privacy and account.", "-" },
    { APP_LUMI,    "Included",     "On-device assistant. Offline and private.", "-" },
};
#define NPK (int)(sizeof PK / sizeof PK[0])
#define HEAD 96
#define ROWH 88

typedef struct { int tab, scroll, busy, busy_install; u32 until; char msg[64]; int want, want_install; } StoreSt;

static int is_core(int app) { return app <= APP_STORE; }

static void do_install(StoreSt *s, int app)
{
    int wa = fs_resolve(0, "/WindowsApps");
    const char *nm = APPS[app]->name;
    int d = fs_find(wa, nm);
    if (d < 0) d = fs_mkdir(wa, nm);
    char path[96], text[200];
    ksnprintf(path, sizeof path, "/ProgramData/Store/Packages/%s/manifest.txt", nm);
    int src = fs_resolve(0, path);
    if (src > 0 && fs_nodes[src].data) kscopy(text, fs_nodes[src].data, sizeof text);
    else ksnprintf(text, sizeof text, "name = %s\nversion = 1.0.0\nsandbox = true\n", nm);
    int f = fs_find(d, "manifest.txt");
    if (f < 0) f = fs_create(d, "manifest.txt");
    if (f > 0) fs_write(f, text, klen(text));
    ksnprintf(s->msg, sizeof s->msg, "%s installed", nm);
}

static void do_uninstall(StoreSt *s, int app)
{
    int wa = fs_resolve(0, "/WindowsApps");
    int d = fs_find(wa, APPS[app]->name);
    for (int i = nz - 1; i >= 0; i--) if (zorder[i]->app == APPS[app]) wm_close(zorder[i]);
    if (d > 0) fs_remove(d);
    ksnprintf(s->msg, sizeof s->msg, "%s removed", APPS[app]->name);
}

static void store_ok(int ok, void *ctx)
{
    Window *w = ctx;
    StoreSt *s = w->st;
    if (!ok) { kscopy(s->msg, "Cancelled", sizeof s->msg); return; }
    s->busy = s->want + 1; s->busy_install = s->want_install; s->until = NOW + (s->want_install ? 700 : 500); s->msg[0] = 0;
}

static void ask_store(Window *w, int app, int install)
{
    StoreSt *s = w->st;
    char t[96];
    s->want = app; s->want_install = install;
    ksnprintf(t, sizeof t, "%s %s", install ? "Install" : "Remove", APPS[app]->name);
    uac_ask(t, store_ok, w);
}

static void req_cb(int ok, void *ctx)
{
    StoreSt tmp;
    memset(&tmp, 0, sizeof tmp);
    int v = (int)(intptr_t)ctx, app = v >> 1, install = v & 1;
    if (!ok) return;
    if (install) do_install(&tmp, app); else do_uninstall(&tmp, app);
    notify("Astro Store", tmp.msg);
}

void store_request(int app, int install)
{
    char t[96];
    ksnprintf(t, sizeof t, "%s %s", install ? "Install" : "Remove", APPS[app]->name);
    uac_ask(t, req_cb, (void *)(intptr_t)((app << 1) | install));
}

static int list(int tab, int *out)
{
    int n = 0;
    for (int i = 0; i < NPK; i++)
        if (!tab || os_app_installed(PK[i].app)) out[n++] = i;
    return n;
}

static int s_tick(Window *w)
{
    StoreSt *s = w->st;
    if (!s->busy) return 0;
    if (NOW >= s->until) {
        if (s->busy_install) do_install(s, s->busy - 1); else do_uninstall(s, s->busy - 1);
        s->busy = 0;
    }
    return 1;
}

static void s_draw(Window *w, int x, int y, int cw, int ch)
{
    StoreSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.window);
    gradient_v(x, y, cw, HEAD, mix(TH.window, TH.accent, 70), TH.window);
    draw_icon(&ICONS32[IC_STORE], x + 24, y + 22);
    draw_text(&F_UIL, x + 68, y + 16, TH.text, "Astro Store");
    draw_text(&F_UIS, x + 68, y + 46, TH.dim, "Apps for Auroura. Installed on your device. Nothing is tracked.");
    ui_button(x + cw - 230, y + 24, 104, 34, "All apps", s->tab == 0 ? 1 : 0, -1);
    ui_button(x + cw - 118, y + 24, 104, 34, "Installed", s->tab == 1 ? 1 : 0, -1);
    int items[NPK], n = list(s->tab, items);
    int area = ch - HEAD;
    int maxs = n * ROWH - area + 16;
    if (s->scroll > maxs) s->scroll = maxs > 0 ? maxs : 0;
    clip_push(x, y + HEAD, cw, area);
    for (int r = 0; r < n; r++) {
        const Pkg *p = &PK[items[r]];
        int ry = y + HEAD + 8 + r * ROWH - s->scroll;
        if (ry > y + ch || ry + ROWH < y) continue;
        int inst = os_app_installed(p->app), busy = s->busy == p->app + 1;
        fill_rrect(x + 16, ry, cw - 32, ROWH - 10, 10, TH.card, 255);
        draw_icon(&ICONS32[APPS[p->app]->icon], x + 34, ry + 18);
        draw_text(&F_UIB, x + 82, ry + 12, TH.text, APPS[p->app]->name);
        int tw = text_w(&F_UIS, p->cat);
        fill_rrect(x + 92 + text_w(&F_UIB, APPS[p->app]->name), ry + 13, tw + 14, 18, 9, mix(TH.card, TH.accent, 60), 255);
        draw_text(&F_UIS, x + 99 + text_w(&F_UIB, APPS[p->app]->name), ry + 14, TH.accent_hi, p->cat);
        draw_text_fit(&F_UI, x + 82, ry + 38, cw - 330, TH.dim, p->desc);
        draw_text(&F_UIS, x + 82, ry + 56, TH.faint, p->size);
        int bx = x + cw - 32 - 104;
        if (busy) {
            fill_rrect(bx - 60, ry + 28, 164, 8, 4, TH.border, 255);
            int pct = (int)(100 - (s->until - NOW) / 7);
            fill_rrect(bx - 60, ry + 28, 164 * (pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100 + 4, 8, 4, TH.accent, 255);
            draw_text_r(&F_UIS, bx + 104, ry + 44, TH.dim, s->busy_install ? "Installing..." : "Removing...");
        } else if (is_core(p->app)) {
            ui_button(bx, ry + 22, 104, 32, "Open", 0, -1);
        } else if (inst) {
            ui_button(bx - 12, ry + 22, 52, 32, "Open", 0, -1);
            ui_button(bx + 46, ry + 22, 58, 32, "Remove", 3, GL_SHIELD);
        } else ui_button(bx, ry + 22, 104, 32, "Install", 1, GL_SHIELD);
    }
    clip_pop();
    if (s->msg[0]) { draw_text_r(&F_UIS, x + cw - 24, y + ch - 24, TH.ok, s->msg); }
    ui_scrollbar(x + cw - 10, y + HEAD + 4, area - 8, n * ROWH + 16, area, s->scroll);
}

static void s_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    StoreSt *s = w->st;
    if (e->type == EV_WHEEL) { s->scroll += e->c * 40; if (s->scroll < 0) s->scroll = 0; request_redraw(); return; }
    if (e->type != EV_DOWN || e->c != 1) return;
    if (e->b < y + HEAD) {
        if (e->b >= y + 24 && e->b < y + 58) {
            if (e->a >= x + cw - 230 && e->a < x + cw - 126) { s->tab = 0; s->scroll = 0; }
            else if (e->a >= x + cw - 118 && e->a < x + cw - 14) { s->tab = 1; s->scroll = 0; }
        }
        request_redraw();
        return;
    }
    int items[NPK], n = list(s->tab, items);
    for (int r = 0; r < n; r++) {
        const Pkg *p = &PK[items[r]];
        int ry = y + HEAD + 8 + r * ROWH - s->scroll;
        if (e->b < ry + 22 || e->b >= ry + 54 || s->busy) continue;
        int bx = x + cw - 32 - 104, inst = os_app_installed(p->app);
        if (is_core(p->app)) { if (e->a >= bx && e->a < bx + 104) os_open_app(p->app); }
        else if (inst) {
            if (e->a >= bx - 12 && e->a < bx + 40) os_open_app(p->app);
            else if (e->a >= bx + 46 && e->a < bx + 104) ask_store(w, p->app, 0);
        } else if (e->a >= bx && e->a < bx + 104) ask_store(w, p->app, 1);
    }
    request_redraw();
}

const App app_store = { "Astro Store", IC_STORE, 760, 540, 560, 360, (int)sizeof(StoreSt), 0, s_draw, s_event, s_tick, 0 };
