/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - the shell: boot splash, lock/login, desktop, taskbar, Start */
#include "aurora.h"

enum { M_LOCK, M_LOGIN, M_DESK, M_OFF, M_SETUP, M_BSOD, M_RECOVERY };
static int mode = M_LOCK;
static int g_dirty = 1, cur_dirty;
static u32 boot_ms, last_draw, last_sec;
static int last_min = -1;
static u32 last_flush, last_input, doom_t0, bs_t0, lock_until, curse_t0, rec_t0;
static int curse_armed, rec_auto;
#define CURSE_BOOTS 3          /* boots that blue-screen before Startup Repair removes the reserved files */
static int login_fails, rec_ok;
static char bs_code[40], bs_detail[96], rec_reason[120], rec_result[64];
static u32 bs_hex;

/* Windows-style stop screen. Flushes first so whatever caused it is really on disk. */
void bugcheck(const char *code, u32 hexcode, const char *detail)
{
    klog("BUGCHECK %s (0x%08x): %s", code, hexcode, detail);
    afs_flush();
    kscopy(bs_code, code, sizeof bs_code);
    kscopy(bs_detail, detail, sizeof bs_detail);
    bs_hex = hexcode;
    bs_t0 = NOW;
    mode = M_BSOD;
    request_redraw();
}

static void draw_recovery(void)
{
    recovery_draw(rec_reason, rec_auto && !rec_ok, rec_result);
    int cx = SW / 2, y = SH / 2 + 56;
    ui_button(cx - 270, y, 170, 40, "Restart", rec_ok ? 1 : 0, -1);
    if (!rec_ok) ui_button(cx - 85, y, 170, 40, "Startup Repair", 1, -1);
    ui_button(cx + 100, y, 170, 40, "Continue anyway", 0, -1);
    draw_text_c(&F_UIS, cx, y + 64, 0xA9C1DD, "Startup Repair restores missing system files from the built-in manifests. Your files in Users are not touched.");
}

static void recovery_event(const Event *e)
{
    if (e->type != EV_DOWN || e->c != 1) return;
    int cx = SW / 2, y = SH / 2 + 56;
    if (e->b < y || e->b >= y + 40) return;
    if (e->a >= cx - 270 && e->a < cx - 100) { afs_flush(); hal_reboot(); }
    else if (!rec_ok && e->a >= cx - 85 && e->a < cx + 85) {
        int n = fs_repair();
        CFG.badboots = 0;
        afs_flush();
        char why[120];
        rec_ok = fs_integrity(why, sizeof why);
        if (rec_ok) ksnprintf(rec_result, sizeof rec_result, "Repair completed: %d item(s) restored. Restart your PC.", n);
        else kscopy(rec_result, "Repair could not fix everything. Use the Auroura setup disc and choose Repair.", sizeof rec_result);
    } else if (e->a >= cx + 100 && e->a < cx + 270) mode = M_LOCK;
    request_redraw();
}


void request_redraw(void) { g_dirty = 1; }
int os_uptime_s(void) { return (int)((hal_ms() - boot_ms) / 1000); }

/* ----------------------------------------------------------------- time */
static int dim_of(int y, int m)
{
    static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return d[(m - 1) % 12];
}

static int weekday(int y, int m, int d)
{
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

void os_local_time(DateTime *dt)
{
    hal_time(dt);
    int mins = dt->hour * 60 + dt->min + CFG.tz;
    while (mins < 0) {
        mins += 1440;
        if (--dt->day < 1) { if (--dt->month < 1) { dt->month = 12; dt->year--; } dt->day = dim_of(dt->year, dt->month); }
    }
    while (mins >= 1440) {
        mins -= 1440;
        if (++dt->day > dim_of(dt->year, dt->month)) { dt->day = 1; if (++dt->month > 12) { dt->month = 1; dt->year++; } }
    }
    dt->hour = mins / 60;
    dt->min = mins % 60;
    dt->wday = weekday(dt->year, dt->month, dt->day);
}

void os_fmt_time(char *out, int cap, const DateTime *dt, int secs)
{
    if (CFG.h24) {
        if (secs) ksnprintf(out, cap, "%02d:%02d:%02d", dt->hour, dt->min, dt->sec);
        else ksnprintf(out, cap, "%02d:%02d", dt->hour, dt->min);
    } else {
        int h = dt->hour % 12;
        if (!h) h = 12;
        if (secs) ksnprintf(out, cap, "%d:%02d:%02d %s", h, dt->min, dt->sec, dt->hour >= 12 ? "PM" : "AM");
        else ksnprintf(out, cap, "%d:%02d %s", h, dt->min, dt->hour >= 12 ? "PM" : "AM");
    }
}

static const char *MONTHS[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
static const char *DAYS[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };

/* ------------------------------------------------------------- app glue */
int os_app_installed(int app)
{
    if (app <= APP_STORE) return 1;                       /* core apps ship with the system */
    int wa = fs_resolve(0, "/WindowsApps");
    int d = wa < 0 ? -1 : fs_find(wa, APPS[app]->name);
    return d > 0 && fs_find(d, "manifest.txt") > 0;
}

void os_open_app(int app)
{
    if (!os_app_installed(app)) app = APP_STORE;          /* not installed: take the user to the Store */
    int single = app == APP_FILES || app == APP_SETTINGS || app == APP_LUMI || app == APP_STORE || app == APP_MONITOR;
    Window *w = wm_find_app(app);
    if (w && single) wm_focus(w);
    else wm_open(app);
    request_redraw();
}

/* ------------------------------------------------------------- start menu */
static int start_open, start_sel, start_closing;
static u32 start_t0, desk_t0;
static TI start_ti;
typedef struct { int kind, id; char label[40], sub[48]; } SRes;
static SRes sres[10];
static int nres;

static int start_dy(int *alpha)
{
    if (start_open) { int e = ease_out(start_t0, 170); *alpha = e * 255 / 256; return (256 - e) * 22 / 256; }
    int e = ease_out(start_t0, 130);
    *alpha = 255 - e * 255 / 256;
    return e * 22 / 256;
}

static void start_rect(int *x, int *y, int *w, int *h)
{
    int dummy;
    *w = 560;
    *h = SH - TASK_H - 24 < 620 ? SH - TASK_H - 24 : 620;
    *x = CFG.centered ? (SW - *w) / 2 : 8;
    *y = SH - TASK_H - 12 - *h + start_dy(&dummy);
}

static void start_close(void)
{
    if (start_open && CFG.anim) { start_closing = 1; start_t0 = NOW; }
    start_open = 0;
    ti_set(&start_ti, "");
    request_redraw();
}

void os_start_toggle(void)
{
    if (start_open) { start_close(); return; }
    menu_close();
    start_open = 1;
    start_closing = 0;
    start_t0 = NOW;
    start_sel = 0;
    ti_set(&start_ti, "");
    request_redraw();
}

static void build_results(void)
{
    nres = 0;
    const char *q = start_ti.b;
    if (!q[0]) return;
    for (int i = 0; i < APP_COUNT && nres < 6; i++)
        if (os_app_installed(i) && kstrcasestr(APPS[i]->name, q)) {
            sres[nres].kind = 0; sres[nres].id = i;
            kscopy(sres[nres].label, APPS[i]->name, 40);
            kscopy(sres[nres].sub, "App", 48);
            nres++;
        }
    for (int i = 1; i < FS_MAX && nres < 8; i++)
        if (fs_nodes[i].used && kstrcasestr(fs_nodes[i].name, q)) {
            char p[48];
            fs_path(fs_nodes[i].parent, p, sizeof p);
            sres[nres].kind = 1; sres[nres].id = i;
            kscopy(sres[nres].label, fs_nodes[i].name, 40);
            ksnprintf(sres[nres].sub, 48, "%s in %s", fs_nodes[i].dir ? "Folder" : "File", p);
            nres++;
        }
    sres[nres].kind = 2; sres[nres].id = 0;
    ksnprintf(sres[nres].label, 40, "Ask Lumi");
    ksnprintf(sres[nres].sub, 48, "\"%s\"", q);
    nres++;
}

static int pins[APP_COUNT], npin;

static void refresh_pins(void)
{
    npin = 0;
    for (int i = 0; i < APP_COUNT; i++) if (os_app_installed(i) && npin < 15) pins[npin++] = i;
}

static void start_launch(int kind, int id, const char *path)
{
    char q[96];
    kscopy(q, start_ti.b, sizeof q);
    start_close();
    if (kind == 0) os_open_app(id);
    else if (kind == 1) { if (fs_nodes[id].dir) files_open_dir(id); else notes_open_node(id); }
    else if (kind == 2) lumi_ask(q);
    else if (kind == 3) { int d = path[0] == '~' ? fs_user_dir(path + 1) : fs_resolve(0, path); if (d >= 0) files_open_dir(d); }
}

static void power_cb(int id, void *c)
{
    (void)c;
    if (id == 1) os_lock();
    else os_power(id == 2);
}

static void power_menu(int x, int y)
{
    static const MenuItem it[] = {
        { "Lock", 1, 1, GL_LOCK }, { "Restart", 2, 1, GL_RESTART }, { "Shut down", 3, 1, GL_POWER }
    };
    menu_open(x, y - 3 * 32 - 12, it, 3, power_cb, 0);
}

static int cell_w(int sw) { return (sw - 48) / 5; }

static void draw_start(void)
{
    int x, y, w, h;
    start_rect(&x, &y, &w, &h);
    shadow(x, y, w, h, 24, 170, 8);
    acrylic(x, y, w, h, 12, TH.tint, TH.tint_a + 15);
    ti_draw(&start_ti, x + 24, y + 20, w - 48, 40, 1, "Search apps, files, or ask Lumi");
    int py = y + 80;
    if (!start_ti.len) {
        draw_text(&F_UIB, x + 28, py, TH.text, "Pinned");
        int cw = cell_w(w);
        refresh_pins();
        for (int i = 0; i < npin; i++) {
            int cx = x + 24 + (i % 5) * cw, cy = py + 26 + (i / 5) * 84;
            if (ui_hot(cx, cy, cw, 78)) fill_rrect(cx + 2, cy, cw - 4, 78, 8, TH.hover, 200);
            draw_icon(&ICONS32[APPS[pins[i]]->icon], cx + (cw - 32) / 2, cy + 10);
            draw_text_c(&F_UIS, cx + cw / 2, cy + 52, TH.text, APPS[pins[i]]->name);
        }
        int ry = py + 26 + ((npin + 4) / 5 < 2 ? 2 : (npin + 4) / 5) * 84 + 8;
        draw_text(&F_UIB, x + 28, ry, TH.text, "Recommended");
        int docs = fs_user_dir("Documents"), n = 0;
        int ch[FS_MAX], c = fs_children(docs, ch, FS_MAX);
        for (int i = 0; i < c && n < 4; i++) {
            if (fs_nodes[ch[i]].dir) continue;
            int rx = x + 24 + (n % 2) * ((w - 48) / 2), rrow = n / 2;
            int rw = (w - 48) / 2, rYY = ry + 26 + rrow * 52;
            if (ui_hot(rx, rYY, rw, 48)) fill_rrect(rx + 2, rYY, rw - 4, 48, 8, TH.hover, 200);
            draw_icon(&ICONS32[fs_icon_kind(ch[i])], rx + 10, rYY + 8);
            draw_text_fit(&F_UI, rx + 52, rYY + 6, rw - 64, TH.text, fs_nodes[ch[i]].name);
            draw_text(&F_UIS, rx + 52, rYY + 26, TH.dim, "Documents");
            n++;
        }
    } else {
        build_results();
        if (start_sel >= nres) start_sel = nres - 1;
        draw_text(&F_UIB, x + 28, py, TH.text, "Best match");
        for (int i = 0; i < nres; i++) {
            int ry = py + 28 + i * 50;
            int hot = ui_hot(x + 20, ry, w - 40, 46);
            if (i == start_sel) fill_rrect(x + 20, ry, w - 40, 46, 8, mix(TH.tint, TH.accent, 70), 255);
            else if (hot) fill_rrect(x + 20, ry, w - 40, 46, 8, TH.hover, 200);
            const Icon *ic = sres[i].kind == 0 ? &ICONS32[APPS[sres[i].id]->icon]
                           : sres[i].kind == 2 ? &ICONS32[IC_LUMI]
                           : &ICONS32[fs_icon_kind(sres[i].id)];
            draw_icon(ic, x + 32, ry + 7);
            draw_text(&F_UI, x + 78, ry + 6, TH.text, sres[i].label);
            draw_text_fit(&F_UIS, x + 78, ry + 25, w - 120, TH.dim, sres[i].sub);
        }
    }
    /* bottom bar */
    clip_push(x, y + h - 60, w, 60);
    fill_rrect(x, y, w, h, 12, 0x000000, 38);
    clip_pop();
    hline(x, y + h - 60, w, TH.border, 120);
    fill_circle(x + 44, y + h - 30, 16, TH.accent, 255);
    char ini[2] = { CFG.user[0] >= 'a' && CFG.user[0] <= 'z' ? (char)(CFG.user[0] - 32) : CFG.user[0], 0 };
    draw_text_c(&F_UIB, x + 44, y + h - 30 - F_UIB.line_h / 2, TH.on_accent, ini);
    draw_text(&F_UI, x + 68, y + h - 30 - F_UI.line_h + 2, TH.text, CFG.user);
    draw_text(&F_UIS, x + 68, y + h - 30 + 4, TH.dim, acct_is_admin() ? "Administrator" : "Standard user");
    ui_icon_button(x + w - 64, y + h - 46, 40, 32, GL_POWER, 1);
}

static void start_click(int mx, int my, int btn)
{
    int x, y, w, h;
    start_rect(&x, &y, &w, &h);
    if (btn != 1) return;
    if (mx >= x + w - 64 && mx < x + w - 24 && my >= y + h - 46 && my < y + h - 14) {
        power_menu(x + w - 64, y + h - 46);
        return;
    }
    int py = y + 80;
    if (!start_ti.len) {
        int cw = cell_w(w);
        refresh_pins();
        for (int i = 0; i < npin; i++) {
            int cx = x + 24 + (i % 5) * cw, cy = py + 26 + (i / 5) * 84;
            if (mx >= cx && mx < cx + cw && my >= cy && my < cy + 78) { start_launch(0, pins[i], 0); return; }
        }
        int ry = py + 26 + ((npin + 4) / 5 < 2 ? 2 : (npin + 4) / 5) * 84 + 8;
        int docs = fs_user_dir("Documents"), n = 0;
        int ch[FS_MAX], c = fs_children(docs, ch, FS_MAX);
        for (int i = 0; i < c && n < 4; i++) {
            if (fs_nodes[ch[i]].dir) continue;
            int rx = x + 24 + (n % 2) * ((w - 48) / 2), rw = (w - 48) / 2, rYY = ry + 26 + (n / 2) * 52;
            if (mx >= rx && mx < rx + rw && my >= rYY && my < rYY + 48) { start_launch(1, ch[i], 0); return; }
            n++;
        }
    } else {
        for (int i = 0; i < nres; i++) {
            int ry = py + 28 + i * 50;
            if (mx >= x + 20 && mx < x + w - 20 && my >= ry && my < ry + 46) { start_launch(sres[i].kind, sres[i].id, 0); return; }
        }
    }
}

static void start_key(const Event *e)
{
    int k = e->a;
    if (k == K_ESC) { start_close(); return; }
    if (k == K_DOWN && start_ti.len) { if (start_sel + 1 < nres) start_sel++; request_redraw(); return; }
    if (k == K_UP && start_ti.len) { if (start_sel > 0) start_sel--; request_redraw(); return; }
    if (k == K_ENTER) {
        if (start_ti.len) { build_results(); if (nres) start_launch(sres[start_sel].kind, sres[start_sel].id, 0); }
        return;
    }
    if (ti_key(&start_ti, e)) { start_sel = 0; request_redraw(); }
}

/* --------------------------------------------------------------- taskbar */
static int TB_APPS[24], NTB;

/* pinned apps first, then any other app that currently has a window */
static void tb_refresh(void)
{
    static const int base[] = { -1, APP_LUMI, APP_FILES, APP_NOTES, APP_TERM, APP_SETTINGS, APP_STORE };
    NTB = 0;
    for (unsigned i = 0; i < sizeof base / sizeof base[0]; i++) TB_APPS[NTB++] = base[i];
    for (int k = 0; k < nz; k++) {
        int app = -2;
        for (int a = 0; a < APP_COUNT; a++) if (APPS[a] == zorder[k]->app) app = a;
        int have = 0;
        for (int i = 0; i < NTB; i++) if (TB_APPS[i] == app) have = 1;
        if (!have && app >= 0 && NTB < 24) TB_APPS[NTB++] = app;
    }
}

static int tb_x(int i)
{
    int total = NTB * 44 + (NTB - 1) * 4;
    return (CFG.centered ? (SW - total) / 2 : 8) + i * 48;
}

typedef struct { int sliver, clock_x, shield_x, meter_x; char meter[40], tm[24], dt[32]; } Tray;

static void tray_layout(Tray *t)
{
    DateTime d;
    os_local_time(&d);
    os_fmt_time(t->tm, sizeof t->tm, &d, CFG.clock_secs);
    ksnprintf(t->dt, sizeof t->dt, "%d %s %d", d.day, MONTHS[(d.month + 11) % 12], d.year);
    int cw = text_w(&F_UI, t->tm);
    int dw = text_w(&F_UIS, t->dt);
    int w = (cw > dw ? cw : dw) + 24;
    t->sliver = SW - 6;
    t->clock_x = t->sliver - w;
    t->shield_x = t->clock_x - 34;
    int mb = (int)((kheap_used() + 3u * SW * SH * 4) / (1024 * 1024));
    ksnprintf(t->meter, sizeof t->meter, "CPU %d%%   RAM %d MB", hal_cpu_pct(), mb);
    t->meter_x = CFG.meter ? t->shield_x - (text_w(&F_UIS, t->meter) + 24) : t->shield_x;
}

void tb_target(int app, int *x, int *y)
{
    tb_refresh();
    int idx = -1;
    for (int i = 0; i < NTB; i++) if (TB_APPS[i] == app) idx = i;
    *x = idx >= 0 ? tb_x(idx) + 22 : SW / 2;
    *y = SH - TASK_H / 2;
}

static void draw_taskbar(void)
{
    tb_refresh();
    int y = SH - TASK_H;
    acrylic(0, y, SW, TASK_H, 0, TH.tint, TH.tint_a + 25);
    hline(0, y, SW, TH.border, 150);
    Window *top = wm_top();
    for (int i = 0; i < NTB; i++) {
        int x = tb_x(i), by = y + 4;
        int app = TB_APPS[i];
        int active = i == 0 ? start_open : (top && top->app == APPS[app]);
        int hot = ui_hot(x, by, 44, 40);
        int lvh = hover_lv(x, by, 44, 40, 11, hot ? 255 : 0), lva = hover_lv(x, by, 44, 41, 12, active ? 255 : 0);
        int bga = lvh * 170 / 255 > lva ? lvh * 170 / 255 : lva;
        if (bga > 0) fill_rrect(x, by, 44, 40, 8, TH.hover, bga);
        if (hot && MB) fill_rrect(x, by, 44, 40, 8, TH.press, 120);
        const Icon *ic = i == 0 ? &ICONS32[IC_LOGO] : &ICONS32[APPS[app]->icon];
        draw_icon(ic, x + 6, by + 3 - lvh * 3 / 255 + (hot && MB ? 3 : 0));
        if (i > 0) {
            int cnt = 0;
            for (int k = 0; k < nz; k++) if (zorder[k]->app == APPS[app]) cnt++;
            if (cnt) {
                int pw = 6 + 10 * lva / 255;
                fill_rrect(x + 22 - pw / 2, y + TASK_H - 6, pw, 3, 2, mix(TH.faint, TH.accent, lva), 255);
            }
        }
    }
    Tray t;
    tray_layout(&t);
    if (CFG.meter) draw_text(&F_UIS, t.meter_x + 12, y + (TASK_H - F_UIS.line_h) / 2, TH.dim, t.meter);
    if (ui_hot(t.shield_x, y, 34, TASK_H)) fill_rrect(t.shield_x + 2, y + 6, 30, 36, 6, TH.hover, 200);
    draw_mask(GL_SHIELD, t.shield_x + 9, y + 16, TH.ok);
    if (ui_hot(t.clock_x, y, t.sliver - t.clock_x, TASK_H)) fill_rrect(t.clock_x + 2, y + 5, t.sliver - t.clock_x - 4, 38, 6, TH.hover, 200);
    draw_text_r(&F_UI, t.sliver - 12, y + 6, TH.text, t.tm);
    draw_text_r(&F_UIS, t.sliver - 12, y + 25, TH.dim, t.dt);
    if (ui_hot(t.sliver, y, 6, TASK_H)) fill_rect(t.sliver, y, 6, TASK_H, TH.hover);
    vline(t.sliver, y + 10, TASK_H - 20, TH.border, 160);
}

static void taskbar_click(int mx, int my, int btn)
{
    tb_refresh();
    (void)my;
    if (btn != 1) return;
    for (int i = 0; i < NTB; i++) {
        int x = tb_x(i);
        if (mx < x || mx >= x + 44) continue;
        if (i == 0) { os_start_toggle(); return; }
        if (start_open) start_close();
        Window *w = wm_find_app(TB_APPS[i]);
        if (w) wm_toggle_min(w); else wm_open(TB_APPS[i]);
        return;
    }
    Tray t;
    tray_layout(&t);
    if (start_open) start_close();
    if (mx >= t.sliver) wm_minimize_all();
    else if (mx >= t.shield_x && mx < t.clock_x) settings_open_page(SET_SEC);
    else if (CFG.meter && mx >= t.meter_x && mx < t.shield_x) settings_open_page(SET_SYS);
}

/* ---------------------------------------------------------- desktop icons */
static int dsel = -1, d_last_idx = -2;
static u32 d_last_t;
static const int DICON[5] = { APP_FILES, APP_NOTES, APP_TERM, APP_LUMI, APP_SETTINGS };

static int dicon_at(int x, int y)
{
    for (int i = 0; i < 5; i++)
        if (x >= 16 && x < 100 && y >= 16 + i * 96 && y < 16 + i * 96 + 88) return i;
    return -1;
}

static void draw_desk_icons(void)
{
    int light = wall_is_light(CFG.wall);
    for (int i = 0; i < 5; i++) {
        int x = 16, y = 16 + i * 96;
        int hot = ui_hot(x, y, 84, 88);
        if (i == dsel) fill_rrect(x, y, 84, 88, 8, TH.accent, 70);
        else if (hot) fill_rrect(x, y, 84, 88, 8, light ? 0x000000 : 0xFFFFFF, 28);
        draw_icon(&ICONS32[APPS[DICON[i]]->icon], x + 26, y + 10);
        const char *nm = APPS[DICON[i]]->name;
        if (!light) draw_text_c(&F_UIS, x + 43, y + 55, 0x000000, nm), draw_text_c(&F_UIS, x + 42, y + 54, 0xFFFFFF, nm);
        else draw_text_c(&F_UIS, x + 42, y + 54, 0x14161C, nm);
    }
}

static void desk_menu_cb(int id, void *c)
{
    (void)c;
    if (id == 1) settings_open_page(0);
    else if (id == 2) os_open_app(APP_TERM);
    else if (id == 3) wall_set(CFG.wall + 1);
    else if (id == 4) os_lock();
}

/* ----------------------------------------------------------- drag state */
enum { D_NONE, D_MOVE, D_RESIZE };
static struct { int kind, ox, oy, rz, sx, sy, sw, sh, mx0, my0, snap; Window *w; } drag;
static struct { Window *w; int part; } btn_press;
static Window *capture;
static Window *last_title_w;
static u32 last_title_t;

static void snap_area(int snap, int *x, int *y, int *w, int *h)
{
    *x = 0; *y = 0; *w = SW; *h = SH - TASK_H;
    if (snap == SNAP_LEFT) *w = SW / 2;
    else if (snap == SNAP_RIGHT) { *x = SW / 2; *w = SW - SW / 2; }
}

static void app_event(Window *w, const Event *e)
{
    if (!w->used || !w->app->event) return;
    int cx, cy, cw, ch;
    wm_content(w, &cx, &cy, &cw, &ch);
    w->app->event(w, e, cx, cy, cw, ch);
}

static int rz_cursor(int rz)
{
    if ((rz & (RZ_L | RZ_T)) == (RZ_L | RZ_T) || (rz & (RZ_R | RZ_B)) == (RZ_R | RZ_B)) return CUR_NWSE;
    if ((rz & (RZ_R | RZ_T)) == (RZ_R | RZ_T) || (rz & (RZ_L | RZ_B)) == (RZ_L | RZ_B)) return CUR_NESW;
    return (rz & (RZ_L | RZ_R)) ? CUR_EW : CUR_NS;
}

static void toggle_max(Window *w)
{
    if (w->maximized || w->snapped) wm_snap(w, SNAP_RESTORE); else wm_snap(w, SNAP_MAX);
}

/* ---------------------------------------------------------------- render */
/* ---- boot screen: black, logo, and a white ring whose arc grows, shrinks and rotates (like the Windows 11 progress ring) ---- */
static const s16 SINQ[91] = { 0,71,143,214,286,357,428,499,570,641,711,782,852,921,991,1060,1129,1198,1266,1334,1401,1468,1534,1600,1666,1731,1796,1860,1923,1986,2048,2110,2171,2231,2290,2349,2408,2465,2522,2578,2633,2687,2741,2793,2845,2896,2946,2996,3044,3091,3138,3183,3228,3271,3314,3355,3396,3435,3474,3511,3547,3582,3617,3650,3681,3712,3742,3770,3798,3824,3849,3873,3896,3917,3937,3956,3974,3991,4006,4021,4034,4046,4056,4065,4074,4080,4086,4090,4094,4095,4096 };      /* sin(0..90 degrees) x 4096 */
static int isin(int deg) { deg %= 360; if (deg < 0) deg += 360; int sg = 1; if (deg >= 180) { deg -= 180; sg = -1; } if (deg > 90) deg = 180 - deg; return sg * SINQ[deg]; }
static int icos(int deg) { return isin(deg + 90); }

static u32 splash_t0, splash_last;
void (*gfx_busy_cb)(void);                                 /* long loops in the renderer call this so the ring keeps moving */

void splash_draw_frame(u32 t)                              /* t = milliseconds since the boot screen appeared */
{
    clip_reset();
    int cx = SW / 2, cy = SH / 2, R = 20, ry = cy + 96;
    int rot = (int)((t * 360u / 1500u) % 360u);              /* one turn every 1.5 s */
    int ph = (int)((t * 360u / 2200u) % 360u);               /* the arc breathes every 2.2 s */
    int len = 30 + (240 * (4096 - icos(ph)) / 2) / 4096;      /* 30 .. 270 degrees, smooth at both ends */
    int tail = rot + (len > 150 ? (len - 150) / 2 : 0);       /* the tail runs ahead a little when the arc is long */
    fill_rect(cx - R - 8, ry - R - 8, 2 * R + 16, 2 * R + 16, 0x000000);
    for (int a = 0; a < 360; a += 12) fill_circle(cx + R * icos(a) / 4096, ry + R * isin(a) / 4096, 1, 0x1C1C1C, 255);   /* faint track */
    for (int a = 0; a <= len; a += 2) fill_circle(cx + R * icos(tail + a) / 4096, ry + R * isin(tail + a) / 4096, 2, 0xFFFFFF, 255);
    present_rect(cx - R - 8, ry - R - 8, 2 * R + 16, 2 * R + 16);
}

static void splash_pump(void)
{
    u32 now = hal_ms();
    if (!splash_t0) splash_t0 = now ? now : 1;
    if (now - splash_last < 16) return;                     /* ~60 frames a second at most */
    splash_last = now;
    splash_draw_frame(now - splash_t0);
}

static void splash(int pct, const char *msg)
{
    (void)pct; (void)msg;
    static int first = 1;
    if (first) {                                             /* first frame: pure black with the logo, centred */
        first = 0;
        clip_reset();
        fill_rect(0, 0, SW, SH, 0x000000);
        draw_icon(&IC_LOGO_BIG, SW / 2 - 48, SH / 2 - 100);
        present_full();
        splash_t0 = hal_ms() ? hal_ms() : 1;
    }
    splash_pump();
}

static void draw_wall_blurred(int darken)
{
    memcpy(BB, BLUR, (size_t)SW * SH * 4);
    blend_rect(0, 0, SW, SH, 0x000000, darken);
}

static void draw_lock(void)
{
    DateTime d;
    os_local_time(&d);
    draw_wall_blurred(CFG.dark ? 70 : 105);
    int h = d.hour;
    const char *suf = 0;
    if (!CFG.h24) { suf = h >= 12 ? "PM" : "AM"; h %= 12; if (!h) h = 12; }
    char t[16], dt[64];
    if (CFG.h24) ksnprintf(t, sizeof t, "%02d:%02d", h, d.min);
    else ksnprintf(t, sizeof t, "%d:%02d", h, d.min);
    int ty = SH / 7;
    draw_text_c(&F_HUGE, SW / 2, ty, 0xFFFFFF, t);
    if (suf) draw_text(&F_UIL, SW / 2 + text_w(&F_HUGE, t) / 2 + 8, ty + F_HUGE.line_h - 64, 0xFFFFFF, suf);
    ksnprintf(dt, sizeof dt, "%s, %d %s", DAYS[d.wday % 7], d.day, MONTHS[(d.month + 11) % 12]);
    draw_text_c(&F_UIL, SW / 2, ty + F_HUGE.line_h + 6, 0xE8EAF0, dt);
    draw_text_c(&F_UI, SW / 2, SH - 90, 0xE0E3EA, "Press any key or click to sign in");
    draw_icon(&ICONS32[IC_LOGO], SW - 52, SH - 52);
    draw_text_r(&F_UIB, SW - 62, SH - 44, 0xFFFFFF, OS_NAME " OS");
}

static TI login_ti;
static int login_sel;

static void pick_login(void)
{
    login_sel = cur_acct >= 0 ? cur_acct : 0;
    for (int i = 0; i < MAX_ACCT && !ACCT[login_sel].used; i++) login_sel = i;
}

static int chip_x(int k, int n) { return SW / 2 - n * 55 + k * 110 + 55; }
static char login_msg[48];
static u32 login_shake;

static int login_y(void) { return SH / 2 - 150; }

static void draw_login(void)
{
    draw_wall_blurred(CFG.dark ? 110 : 140);
    int cx = SW / 2, y = login_y();
    shadow(cx - 48, y, 96, 96, 18, 140, 6);
    draw_icon(&IC_LOGO_BIG, cx - 48, y);
    draw_text_c(&F_UIL, cx, y + 116, 0xFFFFFF, ACCT[login_sel].name);
    draw_text_c(&F_UIS, cx, y + 142, 0xC8CCD6, ACCT[login_sel].admin ? "Administrator" : "Standard user");
    int fy = y + 160;
    if (acct_count() > 1) {
        int n = acct_count(), k = 0;
        for (int i = 0; i < MAX_ACCT; i++) {
            if (!ACCT[i].used) continue;
            int px = chip_x(k++, n), py = SH - 120;
            if (i == login_sel) fill_circle(px, py, 27, 0xFFFFFF, 230);
            fill_circle(px, py, 23, i == login_sel ? TH.accent : 0x3A3F4B, 255);
            char ini[2] = { ACCT[i].name[0] >= 'a' && ACCT[i].name[0] <= 'z' ? (char)(ACCT[i].name[0] - 32) : ACCT[i].name[0], 0 };
            draw_text_c(&F_UIB, px, py - F_UIB.line_h / 2, TH.on_accent, ini);
            draw_text_c(&F_UIS, px, py + 34, 0xFFFFFF, ACCT[i].name);
        }
    }
    int off = 0;
    if (login_shake && NOW - login_shake < 300) off = ((NOW - login_shake) / 40 % 2) ? 8 : -8;
    if (CFG.passhash) {
        ti_draw(&login_ti, cx - 150 + off, fy, 260, 40, 1, "Password");
        fill_rrect(cx + 120 + off, fy, 40, 40, 8, ui_hot(cx + 120, fy, 40, 40) ? TH.accent_hi : TH.accent, 255);
        draw_mask(GL_ARROW, cx + 132 + off, fy + 12, TH.on_accent);
    } else {
        ui_button(cx - 80, fy, 160, 40, "Sign in", 1, -1);
    }
    if (login_msg[0]) draw_text_c(&F_UI, cx, fy + 54, 0xFF8A8F, login_msg);
    ui_icon_button(SW - 104, SH - 60, 40, 40, GL_RESTART, 1);
    ui_icon_button(SW - 56, SH - 60, 40, 40, GL_POWER, 1);
    if (ui_hot(SW - 104, SH - 60, 40, 40) || ui_hot(SW - 56, SH - 60, 40, 40)) {
        /* white glyph on photo background */
    }
}

static int welcomed;

static void try_login(void)
{
    if (NOW < lock_until) {
        ksnprintf(login_msg, sizeof login_msg, "Too many attempts. Try again in %d s.", (int)((lock_until - NOW) / 1000) + 1);
        request_redraw();
        return;
    }
    if (ACCT[login_sel].passhash && khash(login_ti.b) != ACCT[login_sel].passhash) {
        kscopy(login_msg, "Incorrect password. Try again.", sizeof login_msg);
        if (++login_fails >= 5) { lock_until = NOW + 30000; login_fails = 0; klog("sign-in locked for 30 s after repeated failures"); kscopy(login_msg, "Too many attempts. Locked for 30 seconds.", sizeof login_msg); }
        login_shake = NOW;
        ti_set(&login_ti, "");
        request_redraw();
        return;
    }
    login_msg[0] = 0;
    login_fails = 0;
    ti_set(&login_ti, "");
    if (cur_acct != login_sel) { wm_close_all(); welcomed = 0; }      /* switching user: fresh session */
    acct_sign_in(login_sel);
    mode = M_DESK;
    desk_t0 = NOW;
    if (curse_armed) { curse_t0 = NOW + 10000 + krand() % 5001; klog("reserved files present: stop screen in %d s", (int)((curse_t0 - NOW) / 1000)); }
    if (!welcomed) {
        welcomed = 1;
        int n = fs_find(fs_user_dir("Documents"), "Welcome.txt");
        if (n > 0) notes_open_node(n);
    }
    request_redraw();
}

void os_lock(void)
{
    afs_flush();
    mode = M_LOCK;
    start_close();
    menu_close();
    drag.kind = 0; capture = 0;
    request_redraw();
}

static int off_restart, off_done;
static u32 off_t;

void os_power(int restart)
{
    afs_flush();
    mode = M_OFF;
    off_restart = restart;
    off_t = NOW + 1000;
    off_done = 0;
    menu_close();
    request_redraw();
}

static void draw_off(void)
{
    fill_rect(0, 0, SW, SH, 0x05060A);
    int cx = SW / 2, cy = SH / 2;
    if (off_done) {
        draw_text_c(&F_UIL, cx, cy - 20, 0xF2F3F5, "Auroura has shut down");
        draw_text_c(&F_UI, cx, cy + 14, 0x8A8F9B, "It is now safe to turn off this computer or close the VM window.");
        return;
    }
    draw_icon(&IC_LOGO_BIG, cx - 48, cy - 90);
    draw_text_c(&F_UIL, cx, cy + 24, 0xF2F3F5, off_restart ? "Restarting" : "Shutting down");
    int ph = (int)((NOW / 150) % 4);
    for (int i = 0; i < 4; i++) fill_circle(cx - 27 + i * 18, cy + 74, 4, i == ph ? 0xF2F3F5 : 0x3A3D47, 255);
}

static void draw_desktop(void)
{
    memcpy(BB, WALL, (size_t)SW * SH * 4);
    draw_desk_icons();
    wm_draw_all();
    if (drag.kind == D_MOVE && drag.snap) {
        int x, y, w, h;
        snap_area(drag.snap, &x, &y, &w, &h);
        fill_rrect(x + 6, y + 6, w - 12, h - 12, 12, TH.accent, 60);
        fill_rrect(x + 6, y + 6, w - 12, 3, 2, TH.accent, 200);
    }
    draw_taskbar();
    if (start_open || (start_closing && NOW - start_t0 < 130)) {
        int a, x, y, w, h;
        start_dy(&a);
        start_rect(&x, &y, &w, &h);
        if (a < 255) fade_begin(x - 40, y - 40, w + 80, h + 90);
        draw_start();
        fade_end(a);
    } else start_closing = 0;
    if (CFG.anim) { int e = ease_out(desk_t0, 380); if (e < 256) blend_rect(0, 0, SW, SH, 0x000000, 255 - e); }
}

static int pick_cursor(void)
{
    if (drag.kind == D_RESIZE) return rz_cursor(drag.rz);
    if (mode == M_DESK && !menu_is_open() && !start_open && !drag.kind) {
        Hit h = wm_hit(MX, MY);
        if (h.part == H_RESIZE) return rz_cursor(h.rz);
    }
    if (start_open || menu_is_open()) return 0;
    if (wm_hit(MX, MY).part != H_CLIENT) return 0;
    return CURSOR_HINT;
}

static u32 last_frame;

static void render(void)
{
    ANIM_DT = NOW - last_frame > 64 ? 16 : NOW - last_frame + 1;
    last_frame = NOW;
    clip_reset();
    CURSOR_HINT = 0;
    switch (mode) {
    case M_LOCK:  draw_lock(); break;
    case M_LOGIN: draw_login(); break;
    case M_OFF:   draw_off(); break;
    case M_SETUP: setup_draw(); break;
    case M_BSOD: { int p = (int)((NOW - bs_t0) / 60); bsod_draw(bs_code, bs_hex, bs_detail, p > 100 ? 100 : p, p >= 100 ? "Press any key to restart." : 0); break; }
    case M_RECOVERY: draw_recovery(); break;
    default:      draw_desktop(); break;
    }
    if (mode == M_DESK || mode == M_LOGIN) menu_draw();
    if (mode == M_DESK) { toast_draw(); uac_draw(); msgbox_draw(); }
    present_full();
    cursor_kind_set(mode == M_DESK ? pick_cursor() : (mode == M_SETUP) ? (CURSOR_HINT) : (mode == M_LOGIN && ACCT[login_sel].passhash && MY > login_y() + 160 && MY < login_y() + 200 && MX > SW / 2 - 150 && MX < SW / 2 + 110 ? CUR_IBEAM : 0));
    cursor_draw_after_present(MX, MY);
}

/* ---------------------------------------------------------------- events */
static void key_desktop(const Event *e)
{
    int k = e->a, m = e->b;
    if (k == K_WIN && !(m & ~MOD_WIN)) { os_start_toggle(); return; }
    if ((m & MOD_CTRL) && k == K_ESC) { os_start_toggle(); return; }
    if (m & MOD_WIN) {
        if (k == 'l') { os_lock(); return; }
        if (k == 'd') { wm_minimize_all(); return; }
        if (k == 'e') { os_open_app(APP_FILES); return; }
        if (k == K_LEFT) { Window *w = wm_top(); if (w) wm_snap(w, SNAP_LEFT); return; }
        if (k == K_RIGHT) { Window *w = wm_top(); if (w) wm_snap(w, SNAP_RIGHT); return; }
        if (k == K_UP) { Window *w = wm_top(); if (w) wm_snap(w, SNAP_MAX); return; }
    }
    if (m & MOD_ALT) {
        Window *w = wm_top();
        if (k == K_TAB) { wm_cycle(); return; }
        if (k == K_F4) { if (w) wm_close(w); return; }
        if (w && k == K_LEFT) { wm_snap(w, SNAP_LEFT); return; }
        if (w && k == K_RIGHT) { wm_snap(w, SNAP_RIGHT); return; }
        if (w && k == K_UP) { wm_snap(w, SNAP_MAX); return; }
        if (w && k == K_DOWN) { if (w->maximized || w->snapped) wm_snap(w, SNAP_RESTORE); else wm_toggle_min(w); return; }
    }
    if (start_open) { start_key(e); return; }
    Window *w = wm_top();
    if (w) app_event(w, e);
}

static void begin_move(Window *w, int mx, int my)
{
    if (w->maximized || w->snapped) {
        int rel = (mx - w->x) * 1000 / (w->w ? w->w : 1);
        wm_snap(w, SNAP_RESTORE);
        w->akind = 0;                                   /* dragging: no transition */
        w->x = mx - w->w * rel / 1000;
        w->y = my - TITLE_H / 2;
    }
    drag.kind = D_MOVE; drag.w = w; drag.ox = mx - w->x; drag.oy = my - w->y; drag.snap = 0;
}

static void desk_down(const Event *e)
{
    int x = e->a, y = e->b, btn = e->c;
    if (start_open) {
        int sx, sy, sw, sh;
        start_rect(&sx, &sy, &sw, &sh);
        if (x >= sx && x < sx + sw && y >= sy && y < sy + sh) { start_click(x, y, btn); return; }
        if (y < SH - TASK_H) { start_close(); return; }
    }
    if (y >= SH - TASK_H) { taskbar_click(x, y, btn); return; }
    Hit h = wm_hit(x, y);
    if (h.w) {
        Window *w = h.w;
        wm_focus(w);
        switch (h.part) {
        case H_CLIENT: capture = w; app_event(w, e); break;
        case H_TITLE:
            if (btn != 1) break;
            if (last_title_w == w && NOW - last_title_t < 400) { toggle_max(w); last_title_w = 0; }
            else { last_title_w = w; last_title_t = NOW; begin_move(w, x, y); }
            break;
        case H_RESIZE:
            if (btn != 1) break;
            w->snapped = 0; w->has_restore = 0;
            drag.kind = D_RESIZE; drag.w = w; drag.rz = h.rz;
            drag.sx = w->x; drag.sy = w->y; drag.sw = w->w; drag.sh = w->h; drag.mx0 = x; drag.my0 = y;
            break;
        default:
            if (btn == 1) { btn_press.w = w; btn_press.part = h.part; }
        }
        request_redraw();
        return;
    }
    /* bare desktop */
    int i = dicon_at(x, y);
    dsel = i;
    if (btn == 1 && i >= 0) {
        if (d_last_idx == i && NOW - d_last_t < 450) { os_open_app(DICON[i]); d_last_idx = -2; }
        else { d_last_idx = i; d_last_t = NOW; }
    } else if (btn == 2) {
        static const MenuItem it[] = {
            { "Personalize", 1, 1, GL_BRUSH }, { "Open Terminal", 2, 1, GL_CHEV },
            { "Next wallpaper", 3, 1, GL_RESTART }, { "Lock", 4, 1, GL_LOCK }
        };
        menu_open(x, y, it, 4, desk_menu_cb, 0);
    }
    request_redraw();
}

static void desk_move(const Event *e)
{
    int mx = e->a, my = e->b;
    if (drag.kind == D_MOVE && drag.w->used) {
        Window *w = drag.w;
        w->x = mx - drag.ox;
        w->y = my - drag.oy;
        if (w->y < 0) w->y = 0;
        if (w->y > SH - TASK_H - TITLE_H) w->y = SH - TASK_H - TITLE_H;
        if (w->x < 90 - w->w) w->x = 90 - w->w;
        if (w->x > SW - 90) w->x = SW - 90;
        drag.snap = my <= 2 ? SNAP_MAX : mx <= 2 ? SNAP_LEFT : mx >= SW - 3 ? SNAP_RIGHT : 0;
        request_redraw();
    } else if (drag.kind == D_RESIZE && drag.w->used) {
        Window *w = drag.w;
        int dx = mx - drag.mx0, dy = my - drag.my0;
        int nx = drag.sx, ny = drag.sy, nw = drag.sw, nh = drag.sh;
        int mnw = w->app->minw, mnh = w->app->minh;
        if (drag.rz & RZ_R) nw = drag.sw + dx;
        if (drag.rz & RZ_B) nh = drag.sh + dy;
        if (drag.rz & RZ_L) { nw = drag.sw - dx; if (nw < mnw) nw = mnw; nx = drag.sx + drag.sw - nw; }
        if (drag.rz & RZ_T) { nh = drag.sh - dy; if (nh < mnh) nh = mnh; ny = drag.sy + drag.sh - nh; }
        wm_set_rect(w, nx, ny, nw, nh);
        request_redraw();
    } else if (capture && capture->used) {
        app_event(capture, e);
    }
}

static void desk_up(const Event *e)
{
    if (drag.kind == D_MOVE && drag.w->used && drag.snap) wm_snap(drag.w, drag.snap);
    drag.kind = D_NONE; drag.snap = 0;
    if (capture) { Window *c = capture; capture = 0; app_event(c, e); }
    if (btn_press.w && btn_press.w->used) {
        Hit h = wm_hit(e->a, e->b);
        if (h.w == btn_press.w && h.part == btn_press.part) {
            if (h.part == H_CLOSE) wm_close(h.w);
            else if (h.part == H_MIN) wm_minimize(h.w);
            else if (h.part == H_MAX) toggle_max(h.w);
        }
    }
    btn_press.w = 0;
    request_redraw();
}

static void handle_event(const Event *e)
{
    last_input = NOW;
    if (e->type == EV_MOVE || e->type == EV_DOWN || e->type == EV_UP || e->type == EV_WHEEL) {
        MX = e->a; MY = e->b;
        if (e->type == EV_DOWN) MB |= e->c;
        if (e->type == EV_UP) MB &= ~e->c;
        cur_dirty = 1;
    }
    if (msgbox_active() && mode == M_DESK) { msgbox_event(e); return; }
    if (uac_active() && mode == M_DESK) { uac_event(e); return; }
    switch (mode) {
    case M_OFF: return;
    case M_SETUP: setup_event(e); return;
    case M_RECOVERY: recovery_event(e); return;
    case M_BSOD:
        if (e->type == EV_KEY && NOW - bs_t0 >= 6000) { afs_flush(); hal_reboot(); }
        return;
    case M_LOCK:
        if (e->type == EV_DOWN || (e->type == EV_KEY && e->a != K_WIN)) { mode = M_LOGIN; pick_login(); ti_set(&login_ti, ""); login_msg[0] = 0; }
        request_redraw();
        return;
    case M_LOGIN:
        if (menu_is_open() && menu_event(e)) return;
        if (e->type == EV_KEY) {
            if (e->a == K_ESC) { mode = M_LOCK; }
            else if (ACCT[login_sel].passhash) { int r = ti_key(&login_ti, e); if (r == 2) try_login(); }
            else if (e->a == K_ENTER) try_login();
        } else if (e->type == EV_DOWN && e->c == 1) {
            if (acct_count() > 1) {
                int n = acct_count(), k = 0;
                for (int i = 0; i < MAX_ACCT; i++) {
                    if (!ACCT[i].used) continue;
                    int px = chip_x(k++, n);
                    if (e->a >= px - 30 && e->a < px + 30 && e->b >= SH - 150 && e->b < SH - 70) { login_sel = i; ti_set(&login_ti, ""); login_msg[0] = 0; }
                }
            }
            int cx = SW / 2, fy = login_y() + 160;
            if (ACCT[login_sel].passhash) {
                if (e->a >= cx + 120 && e->a < cx + 160 && e->b >= fy && e->b < fy + 40) try_login();
                else if (e->a >= cx - 150 && e->a < cx + 110 && e->b >= fy && e->b < fy + 40) ti_click(&login_ti, cx - 150, 260, e->a);
            } else if (e->a >= cx - 80 && e->a < cx + 80 && e->b >= fy && e->b < fy + 40) try_login();
            if (e->a >= SW - 104 && e->a < SW - 64 && e->b >= SH - 60 && e->b < SH - 20) os_power(1);
            if (e->a >= SW - 56 && e->a < SW - 16 && e->b >= SH - 60 && e->b < SH - 20) os_power(0);
        }
        request_redraw();
        return;
    default: break;
    }

    /* desktop */
    if (menu_is_open() && menu_event(e)) { request_redraw(); return; }
    switch (e->type) {
    case EV_KEY: key_desktop(e); break;
    case EV_MOVE: desk_move(e); request_redraw(); break;
    case EV_DOWN: desk_down(e); break;
    case EV_UP: desk_up(e); break;
    case EV_WHEEL: {
        Hit h = wm_hit(e->a, e->b);
        if (h.w && h.part == H_CLIENT && !start_open) app_event(h.w, e);
        break;
    }
    }
}

/* ------------------------------------------------------------------ main */
void os_boot_desktop(void)
{
    mode = M_DESK;
    desk_t0 = NOW;
    if (!welcomed) {
        welcomed = 1;
        int n = fs_find(fs_user_dir("Documents"), "Welcome.txt");
        if (n > 0) notes_open_node(n);
    }
    request_redraw();
}

void os_resume_desktop(void) { mode = M_DESK; request_redraw(); }

int os_mode_id(void) { return mode; }

void os_clear_lockout(void) { lock_until = 0; login_fails = 0; login_msg[0] = 0; }

void os_start_installed(void) { mode = M_LOCK; request_redraw(); }

static void setup_uac_cb(int ok, void *c) { if (ok) { start_close(); menu_close(); setup_start(0); mode = M_SETUP; request_redraw(); } }

void os_enter_setup(int media)
{
    if (!media) { uac_ask("Run Auroura Setup (reinstall)", setup_uac_cb, 0); return; }
    start_close();
    menu_close();
    setup_start(media);
    mode = M_SETUP;
    request_redraw();
}

void os_init(void)
{
    FbInfo fb;
    hal_fbinfo(&fb);
    size_t px = (size_t)fb.w * fb.h * 4;
    u32 *bb = kalloc(px), *wall = kalloc(px), *blur = kalloc(px);
    gfx_init(&fb, bb, wall, blur);
    assets_init();                                   /* unpack the compressed fonts and icons into the heap */
    boot_ms = hal_ms();
    splash(2, "Starting kernel");
    ti_init(&start_ti, 60);
    ti_init(&login_ti, 20);
    login_ti.pw = 1;
    int from_media = (hal_bootinfo()->flags & BI_CD) != 0;
    net_init();
    splash(15, "Detecting storage");
    int installed = 0;
    installed = afs_mount();                       /* also on install media: Setup runs only once */
    if (!installed) { fs_init("User"); acct_reset(); acct_sign_in(acct_add("User", 0, 1)); }
    klog("boot: cd=%d installed=%d disks=%d", from_media, installed, hal_disk_count());
    theme_apply();
    splash(30, installed ? "Mounting Auroura volume" : "Preparing live session");
    gfx_busy_cb = splash_pump;                       /* the wallpaper render and blur are the slow part: keep the ring turning */
    wall_build(CFG.wall);
    gfx_busy_cb = 0;
    splash(85, "Preparing desktop");
    while (hal_ms() - splash_t0 < 3000) { splash_pump(); hal_sleep_ms(4); }       /* the boot screen stays for at least 3 seconds */
    splash(100, "Welcome");
    MX = fb.w / 2; MY = fb.h / 2;
    g_dirty = 1;
    char why[120];
    if (installed && !from_media) {                  /* reserved ("cursed") files left behind by DEV/CREATEFILE */
        if (fs_cursed_count()) {
            CFG.badboots++;
            afs_flush();
            klog("reserved files found, boot %d of %d before Startup Repair", CFG.badboots, CURSE_BOOTS + 1);
            if (CFG.badboots > CURSE_BOOTS) { rec_auto = 1; rec_t0 = NOW; kscopy(rec_reason, "Startup Repair detected reserved system files and is removing them.", sizeof rec_reason); }
            else curse_armed = 1;
        } else if (CFG.badboots) CFG.badboots = 0;
    }
    if (rec_auto) mode = M_RECOVERY;
    else if (installed && !from_media && !fs_integrity(why, sizeof why)) { kscopy(rec_reason, why, sizeof rec_reason); mode = M_RECOVERY; klog("integrity check failed: %s", why); }
    else if (from_media) { setup_start(1); mode = M_SETUP; }
    else mode = M_LOCK;
    last_input = NOW;
}

void os_step(void)
{
    NOW = hal_ms();
    Event e;
    while (hal_poll(&e)) handle_event(&e);

    if (NOW - last_sec >= 1000) {
        DateTime d;
        last_sec = NOW;
        if (afs_installed && NOW - last_flush >= 3000) { afs_flush(); last_flush = NOW; }
        hal_time(&d);
        if (mode == M_LOCK || (mode == M_DESK && CFG.meter) || d.min != last_min) g_dirty = 1;
        last_min = d.min;
    }
    net_poll();
    upd_tick();
    hid_tick();
    if (fs_adm_event) {                                                  /* a .adm file was created */
        fs_adm_event = 0;
        if (mode == M_DESK && !msgbox_active()) {
            if (!CFG.dm_enrolled) msgbox_show("Device Management", "Created file. Your device is not enrolled for a Device Management Program. Please go to SYSTEM Terminal and type 'sudo set device managment' and you are done.", 0, 0);
            else notify("Device Management", "Policy file created");
        }
    }
    if (curse_t0 && mode == M_DESK && NOW >= curse_t0) { curse_t0 = 0; bugcheck("KERNEL_SECURITY_CHECK_FAILURE", 0x00000139, "A reserved system file name was found"); }
    if (mode == M_RECOVERY && rec_auto && !rec_ok && NOW - rec_t0 > 2500) {
        char w2[120];
        int n = fs_repair();
        CFG.badboots = 0;
        afs_flush();
        rec_ok = fs_integrity(w2, sizeof w2);
        ksnprintf(rec_result, sizeof rec_result, "Startup Repair removed %d problem item(s). Restart your PC.", n);
        rec_auto = 0;
        g_dirty = 1;
    }
    lumi_global_tick();
    if (fs_doom && mode == M_DESK && !doom_t0) doom_t0 = NOW;
    if (doom_t0 && NOW - doom_t0 > 2500) { doom_t0 = 0; fs_doom = 0; bugcheck("CRITICAL_PROCESS_DIED", 0x000000EF, "A critical system file was deleted"); }
    if (mode == M_DESK && CFG.autolock && !uac_active() && NOW - last_input > (u32)CFG.autolock * 60000u) os_lock();
    if (mode == M_BSOD || mode == M_RECOVERY) { static u32 bp; if (NOW / 100 != bp) { bp = NOW / 100; g_dirty = 1; } if (mode == M_BSOD && NOW - bs_t0 > 14000) hal_reboot(); }
    if (toast_tick()) g_dirty = 1;
    if (mode == M_DESK) {
        if ((start_open && NOW - start_t0 < 220) || (start_closing && NOW - start_t0 < 170) || NOW - desk_t0 < 420) g_dirty = 1;
        if (uac_active()) { static u32 up; if (NOW / 500 != up) { up = NOW / 500; g_dirty = 1; } }
        if (wm_tick()) g_dirty = 1;
        if (start_open) { static u32 ph; if (NOW / 500 != ph) { ph = NOW / 500; g_dirty = 1; } }
    } else if (mode == M_SETUP) {
        if (setup_tick()) g_dirty = 1;
    } else if (mode == M_LOGIN || mode == M_OFF) {
        static u32 ph2; if (NOW / 150 != ph2) { ph2 = NOW / 150; g_dirty = 1; }
    }
    if (mode == M_OFF && NOW >= off_t && !off_done) {
        if (off_restart) hal_reboot(); else hal_shutdown();
        off_done = 1;
        g_dirty = 1;
    }
    if (g_dirty && NOW - last_draw >= 12) {
        render();
        last_draw = NOW;
        g_dirty = 0;
        cur_dirty = 0;
    } else if (cur_dirty) {
        cursor_move(MX, MY);
        cur_dirty = 0;
    }
}
