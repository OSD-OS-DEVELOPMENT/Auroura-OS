/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Settings */
#include "aurora.h"

enum { PG_PERS, PG_SYS, PG_NET, PG_SEC, PG_PRIV, PG_ACC, PG_UPD, PG_AI, PG_DEV, PG_COUNT };

typedef struct {
    int page, scroll, content_h, focus;
    TI name, pass, nname, npass, relay, airelay, repo;
    char msg[72];
    int msg_ok, nrole, pop, pidx, padmin;
    char pname[24];
    u32 phash;
} SetSt;

typedef struct { int draw; const Event *ev; int x, w; } Ctx;

#define SIDEW 196
#define PAD   28

static u32 *thumbs[WALL_COUNT];
static const char *PAGE_NAME[PG_COUNT] = { "Personalization", "System", "Network", "Security", "Privacy", "Accounts", "Updates", "Lumi AI", "Devices" };
static const int PAGE_GLYPH[PG_COUNT] = { GL_BRUSH, GL_MONITOR, GL_INFO, GL_SHIELD, GL_LOCK, GL_USER, GL_RESTART, GL_INFO, GL_MONITOR };

static int hit(const Ctx *c, int x, int y, int w, int h)
{
    const Event *e = c->ev;
    return e && e->type == EV_DOWN && e->c == 1 && e->a >= x && e->a < x + w && e->b >= y && e->b < y + h;
}

static void s_init(Window *w)
{
    SetSt *s = w->st;
    ti_init(&s->name, 22);
    ti_init(&s->pass, 20);
    s->pass.pw = 1;
    ti_init(&s->relay, 38);
    ti_set(&s->relay, CFG.upd_host);
    ti_init(&s->airelay, 38);
    ti_set(&s->airelay, CFG.ai_host);
    ti_init(&s->repo, 60);
    ti_set(&s->repo, CFG.upd_repo);
    ti_init(&s->nname, 20);
    ti_init(&s->npass, 20);
    s->npass.pw = 1;
    ti_set(&s->name, CFG.user);
    s->focus = 0;
}

void settings_open_page(int page)
{
    Window *w = wm_find_app(APP_SETTINGS);
    if (w) wm_focus(w); else w = wm_open(APP_SETTINGS);
    if (w) { ((SetSt *)w->st)->page = page; ((SetSt *)w->st)->scroll = 0; }
}

/* ------------------------------------------------------------- helpers */
static int heading(Ctx *c, int y, const char *t)
{
    if (c->draw) draw_text(&F_UIL, c->x, y, TH.text, t);
    return y + F_UIL.line_h + 16;
}

static int label(Ctx *c, int y, const char *t)
{
    if (c->draw) draw_text(&F_UIB, c->x, y, TH.text, t);
    return y + F_UIB.line_h + 10;
}

static int row_switch(Ctx *c, int y, const char *title, const char *desc, int *val)
{
    if (c->draw) {
        fill_rrect(c->x, y, c->w, 54, 8, TH.card, 255);
        draw_text(&F_UI, c->x + 16, y + 9, TH.text, title);
        draw_text(&F_UIS, c->x + 16, y + 29, TH.dim, desc);
        ui_switch(c->x + c->w - 56, y + 17, *val);
    }
    if (hit(c, c->x, y, c->w, 54)) { *val = !*val; request_redraw(); }
    return y + 62;
}

static int row_info(Ctx *c, int y, const char *title, const char *val, u32 col)
{
    if (c->draw) {
        fill_rrect(c->x, y, c->w, 42, 8, TH.card, 255);
        draw_text(&F_UI, c->x + 16, y + 11, TH.text, title);
        draw_text_r(&F_UI, c->x + c->w - 16, y + 11, col, val);
    }
    return y + 48;
}

static int meter(Ctx *c, int y, const char *name, const char *val, int pct)
{
    if (c->draw) {
        fill_rrect(c->x, y, c->w, 56, 8, TH.card, 255);
        draw_text(&F_UI, c->x + 16, y + 8, TH.text, name);
        draw_text_r(&F_UI, c->x + c->w - 16, y + 8, TH.dim, val);
        fill_rrect(c->x + 16, y + 34, c->w - 32, 8, 4, TH.border, 255);
        if (pct > 0) fill_rrect(c->x + 16, y + 34, (c->w - 32) * (pct > 100 ? 100 : pct) / 100 + 4, 8, 4, TH.accent, 255);
    }
    return y + 64;
}

/* ---------------------------------------------------------------- pages */
static void theme_tile(int x, int y, int dark, int sel)
{
    u32 bg = dark ? 0x14161C : 0xE6E8EF, win = dark ? 0x26282F : 0xFFFFFF, bar = dark ? 0x32343D : 0xDDE0E8;
    u32 line = dark ? 0x4B4F5B : 0xB9BECA;
    rrect_bordered(x, y, 150, 92, 10, bg, sel ? TH.accent : TH.border);
    if (sel) rrect_bordered(x + 1, y + 1, 148, 90, 9, bg, TH.accent);
    fill_rrect(x + 18, y + 16, 100, 58, 6, win, 255);
    fill_rect(x + 18, y + 22, 100, 8, bar);
    fill_rrect(x + 18, y + 16, 100, 14, 6, bar, 255);
    fill_rect(x + 18, y + 24, 100, 6, bar);
    fill_rrect(x + 26, y + 40, 56, 4, 2, line, 255);
    fill_rrect(x + 26, y + 50, 38, 4, 2, line, 255);
    fill_rrect(x + 86, y + 56, 24, 12, 4, TH.accent, 255);
    fill_rrect(x + 30, y + 80, 90, 8, 4, dark ? 0x20222A : 0xF4F5F9, 255);
}

static int page_pers(Ctx *c, int y)
{
    y = heading(c, y, "Personalization");
    y = label(c, y, "Theme");
    for (int i = 0; i < 2; i++) {
        int tx = c->x + i * 166, dark = i == 0;
        if (c->draw) {
            theme_tile(tx, y, dark, CFG.dark == dark);
            draw_text(&F_UI, tx + 4, y + 98, TH.dim, dark ? "Dark" : "Light");
        }
        if (hit(c, tx, y, 150, 92)) { CFG.dark = dark; theme_apply(); request_redraw(); }
    }
    y += 130;
    y = label(c, y, "Accent colour");
    for (int i = 0; i < ACCENT_COUNT; i++) {
        int cx = c->x + 16 + i * 44;
        if (c->draw) {
            if (CFG.accent == i) fill_circle(cx, y + 16, 18, TH.text, 255);
            if (CFG.accent == i) fill_circle(cx, y + 16, 16, TH.window, 255);
            fill_circle(cx, y + 16, 13, ACCENT_COLORS[i], 255);
            if (CFG.accent == i) draw_mask(GL_CHECK, cx - 8, y + 8, i == 3 || i == 4 ? 0x10141A : 0xFFFFFF);
        }
        if (hit(c, cx - 18, y - 2, 36, 36)) { CFG.accent = i; theme_apply(); request_redraw(); }
    }
    y += 52;
    y = label(c, y, "Wallpaper");
    for (int i = 0; i < WALL_COUNT; i++) {
        int tx = c->x + (i % 3) * 144, ty = y + (i / 3) * 96;
        if (c->draw) {
            if (!thumbs[i]) {
                thumbs[i] = kalloc(120 * 68 * 4);
                if (thumbs[i]) wall_render(i, thumbs[i], 120, 68, 120);
            }
            if (CFG.wall == i) fill_rrect(tx - 3, ty - 3, 126, 74, 9, TH.accent, 255);
            if (thumbs[i]) blit(tx, ty, 120, 68, thumbs[i], 120);
            draw_text(&F_UIS, tx + 2, ty + 72, TH.dim, wall_name(i));
        }
        if (hit(c, tx, ty, 120, 68)) wall_set(i);
    }
    y += 2 * 96 + 8;
    y = row_switch(c, y, "Transparency effects", "Mica-style blur on the taskbar, menus and Start", &CFG.transp);
    y = row_switch(c, y, "Center taskbar icons", "Off aligns them to the left like classic Windows", &CFG.centered);
    y = row_switch(c, y, "Animations", "Window, menu and notification transitions", &CFG.anim);
    y = row_switch(c, y, "Rounded corners", "Soft window corners; off is a little faster", &CFG.rounded);
    return y;
}

static void fmt_tz(char *out, int cap, int tz)
{
    int a = tz < 0 ? -tz : tz;
    ksnprintf(out, cap, "UTC%c%02d:%02d", tz < 0 ? '-' : '+', a / 60, a % 60);
}

static void dev_cb(int ok, void *ctx);
static int guarded_switch(Ctx *c, int y, const char *title, const char *desc, int on, const char *uac_text, UacCb cb, int which);

static int page_sys(Ctx *c, int y)
{
    char a[64], b[64];
    y = heading(c, y, "System");
    int cpu = hal_cpu_pct();
    ksnprintf(a, sizeof a, "%d%%", cpu);
    y = meter(c, y, "CPU load (idle uses hlt)", a, cpu);
    int used = (int)(kheap_used() / 1024), total = (int)(kheap_size() / 1024);
    ksnprintf(a, sizeof a, "%d KB of %d KB", used, total);
    y = meter(c, y, "Memory in use (heap + framebuffers)", a, used * 100 / (total ? total : 1));
    FbInfo fb;
    hal_fbinfo(&fb);
    ksnprintf(a, sizeof a, "%d x %d, %d-bit colour", fb.w, fb.h, fb.bpp);
    y = row_info(c, y, "Display", a, TH.dim);
    int up = os_uptime_s();
    ksnprintf(a, sizeof a, "%d min %d s", up / 60, up % 60);
    y = row_info(c, y, "Uptime", a, TH.dim);
    y = row_info(c, y, "OS", "Auroura " OS_VERSION_LONG " (x86, 32-bit)", TH.dim);
    y = row_info(c, y, "Device management", CFG.dm_enrolled ? "Enrolled" : "Not enrolled", CFG.dm_enrolled ? TH.ok : TH.dim);
    ksnprintf(a, sizeof a, "%d MB", hal_ram_mb());
    y = row_info(c, y, "Installed memory", a, TH.dim);
    if (afs_installed) ksnprintf(a, sizeof a, "Installed on drive %d  (%s)", afs_disk, hal_disk(afs_disk)->model);
    else kscopy(a, "Live session: nothing is saved", sizeof a);
    y = row_info(c, y, "Storage", a, afs_installed ? TH.ok : TH.dim);
    if (!afs_installed) {
        if (c->draw) ui_button(c->x, y, 190, 34, "Install Auroura...", 1, GL_PLUS);
        if (hit(c, c->x, y, 190, 34)) os_enter_setup(0);
        y += 46;
    }
    y += 8;
    y = label(c, y, "Date and time");
    y = row_switch(c, y, "24-hour clock", "Shown in the taskbar and on the lock screen", &CFG.h24);
    y = row_switch(c, y, "Resource meter", "Live CPU and memory readout in the taskbar", &CFG.meter);
    y = guarded_switch(c, y, "Developer mode", "Unlocks advanced tools. Required for SYSTEM access", CFG.devmode, "Change developer mode", dev_cb, 0);
    if (c->draw) {
        fill_rrect(c->x, y, c->w, 54, 8, TH.card, 255);
        draw_text(&F_UI, c->x + 16, y + 9, TH.text, "Time zone");
        DateTime dt;
        os_local_time(&dt);
        os_fmt_time(b, sizeof b, &dt, 1);
        fmt_tz(a, sizeof a, CFG.tz);
        char d[96];
        ksnprintf(d, sizeof d, "%s  -  local time %s", a, b);
        draw_text(&F_UIS, c->x + 16, y + 29, TH.dim, d);
        ui_button(c->x + c->w - 92, y + 13, 34, 28, "-", 0, -1);
        ui_button(c->x + c->w - 52, y + 13, 34, 28, "+", 0, -1);
    }
    if (hit(c, c->x + c->w - 92, y + 13, 34, 28) && CFG.tz > -720) { CFG.tz -= 30; request_redraw(); }
    if (hit(c, c->x + c->w - 52, y + 13, 34, 28) && CFG.tz < 840) { CFG.tz += 30; request_redraw(); }
    y += 70;
    y = label(c, y, "Power");
    if (c->draw) {
        ui_button(c->x, y, 100, 34, "Lock", 0, GL_LOCK);
        ui_button(c->x + 110, y, 110, 34, "Restart", 0, GL_RESTART);
        ui_button(c->x + 230, y, 120, 34, "Shut down", 3, GL_POWER);
    }
    if (hit(c, c->x, y, 100, 34)) os_lock();
    if (hit(c, c->x + 110, y, 110, 34)) os_power(1);
    if (hit(c, c->x + 230, y, 120, 34)) os_power(0);
    return y + 50;
}

static void dev_cb(int ok, void *ctx)
{
    (void)ctx;
    if (!ok) return;
    CFG.devmode = !CFG.devmode;
    notify("Developer mode", CFG.devmode ? "On. Advanced tools such as SYSTEM access are unlocked." : "Off.");
}

static void sec_cb(int ok, void *ctx)
{
    if (!ok) return;
    if ((int)(intptr_t)ctx == 1) CFG.uac = !CFG.uac;
    else CFG.firewall = !CFG.firewall;
}

static int guarded_switch(Ctx *c, int y, const char *title, const char *desc, int on, const char *uac_text, UacCb cb, int which)
{
    if (c->draw) {
        fill_rrect(c->x, y, c->w, 54, 8, TH.card, 255);
        draw_text(&F_UI, c->x + 16, y + 9, TH.text, title);
        draw_text(&F_UIS, c->x + 16, y + 29, TH.dim, desc);
        ui_switch(c->x + c->w - 56, y + 17, on);
        draw_mask_a(GL_SHIELD, c->x + c->w - 82, y + 19, TH.faint, 220);
    }
    if (hit(c, c->x, y, c->w, 54)) uac_ask(uac_text, cb, (void *)(intptr_t)which);
    return y + 62;
}

static int page_sec(Ctx *c, int y)
{
    y = heading(c, y, "Security");
    if (c->draw) {
        fill_rrect(c->x, y, c->w, 70, 10, mix(TH.card, TH.ok, 35), 255);
        draw_mask(GL_SHIELD, c->x + 20, y + 20, TH.ok);
        draw_text(&F_UIL, c->x + 52, y + 10, TH.text, "Your device is protected");
        draw_text(&F_UI, c->x + 52, y + 40, TH.dim, "Critical system files are locked. Changes need your consent.");
    }
    y += 84;
    y = guarded_switch(c, y, "User Account Control", "Ask before anything changes the system", CFG.uac, "Change User Account Control", sec_cb, 1);
    y = guarded_switch(c, y, "Firewall", "Block unsolicited network traffic (and ping replies)", CFG.firewall, "Change the firewall", sec_cb, 2);
    y = label(c, y, "Lock the screen after inactivity");
    static const int opts[4] = { 0, 1, 5, 15 };
    static const char *names[4] = { "Never", "1 min", "5 min", "15 min" };
    for (int i = 0; i < 4; i++) {
        if (c->draw) ui_button(c->x + i * 96, y, 88, 34, names[i], CFG.autolock == opts[i] ? 1 : 0, -1);
        if (hit(c, c->x + i * 96, y, 88, 34)) { CFG.autolock = opts[i]; request_redraw(); }
    }
    y += 50;
    y = row_info(c, y, "System file protection", "On: /System and /Boot are SYSTEM-only", TH.ok);
    y = row_info(c, y, "Startup integrity check", "Verified at every start", TH.ok);
    y = row_info(c, y, "Sign-in protection", "30 s lockout after 5 wrong passwords", TH.ok);
    y = row_info(c, y, "Developer mode", CFG.devmode ? "ON: SYSTEM access can be unlocked" : "Off", CFG.devmode ? TH.danger : TH.ok);
    return y;
}

static int page_net(Ctx *c, int y)
{
    const NetInfo *n = net_info();
    char a[64], b[24];
    y = heading(c, y, "Network");
    if (c->draw) {
        u32 col = n->present ? (n->up ? TH.ok : TH.dim) : TH.danger;
        fill_rrect(c->x, y, c->w, 70, 10, TH.card, 255);
        fill_circle(c->x + 34, y + 35, 16, col, 255);
        draw_mask(GL_INFO, c->x + 26, y + 27, 0x10141A);
        draw_text(&F_UIL, c->x + 64, y + 10, TH.text, n->present ? (n->up ? "Connected" : "Connecting...") : "No network adapter");
        draw_text(&F_UI, c->x + 64, y + 40, TH.dim, n->present ? n->name : "Add an Intel PRO/1000 (e1000) adapter to the VM");
    }
    y += 84;
    if (n->present) {
        ksnprintf(a, sizeof a, "%02x:%02x:%02x:%02x:%02x:%02x", n->mac[0], n->mac[1], n->mac[2], n->mac[3], n->mac[4], n->mac[5]);
        y = row_info(c, y, "MAC address", a, TH.dim);
        y = row_info(c, y, "IP address", n->ip ? ip_str(n->ip, b) : "waiting for DHCP", TH.dim);
        y = row_info(c, y, "Gateway", n->gw ? ip_str(n->gw, b) : "-", TH.dim);
        y = row_info(c, y, "DNS server", n->dns ? ip_str(n->dns, b) : "-", TH.dim);
        ksnprintf(a, sizeof a, "%d received, %d sent", (int)n->rx, (int)n->tx);
        y = row_info(c, y, "Packets", a, TH.dim);
        y = row_info(c, y, "Firewall", CFG.firewall ? "On" : "Off", CFG.firewall ? TH.ok : TH.danger);
        if (c->draw) ui_button(c->x, y, 150, 34, "Renew (DHCP)", 0, GL_RESTART);
        if (hit(c, c->x, y, 150, 34)) net_dhcp_renew();
        y += 46;
        if (c->draw) draw_text(&F_UIS, c->x, y, TH.faint, "Plain HTTP only for now (no HTTPS/TLS). Try the terminal: ping, nslookup, curl.");
        y += 24;
    }
    return y;
}

static int page_priv(Ctx *c, int y)
{
    y = heading(c, y, "Privacy");
    if (c->draw) {
        fill_rrect(c->x, y, c->w, 92, 10, mix(TH.card, TH.accent, 40), 255);
        draw_mask(GL_SHIELD, c->x + 20, y + 20, TH.accent);
        draw_icon(&ICONS32[IC_LOGO], c->x + c->w - 56, y + 16);
        draw_text(&F_UIL, c->x + 52, y + 14, TH.text, "Nothing leaves unless you ask it to");
        draw_text(&F_UI, c->x + 52, y + 46, TH.dim, "Auroura has no telemetry and no ads. The network is used only for");
        draw_text(&F_UI, c->x + 52, y + 64, TH.dim, "features you switch on: updates and Lumi AI, each through a relay you choose.");
    }
    y += 108;
    y = row_info(c, y, "Diagnostic data", "None collected", TH.ok);
    y = row_info(c, y, "Advertising ID", "Does not exist", TH.ok);
    y = row_info(c, y, "Location history", "Not available", TH.ok);
    y = row_info(c, y, "Screen snapshots", "Never taken", TH.ok);
    y = row_info(c, y, "Network access", "Only updates and Lumi AI (opt-in)", TH.ok);
    y = row_info(c, y, "Lumi assistant", CFG.ai_on ? "On-device + your AI relay" : "On-device, forgets at shutdown", TH.ok);
    return y;
}

static void acct_cb(int ok, void *ctx)
{
    SetSt *s = ctx;
    s->msg_ok = 1;
    if (!ok) { kscopy(s->msg, "Cancelled: no changes were made", sizeof s->msg); s->msg_ok = 0; return; }
    if (s->pop == 1) {
        if (acct_add(s->pname, s->phash, s->padmin) >= 0) {
            ksnprintf(s->msg, sizeof s->msg, "Account \"%s\" created", s->pname);
            notify("Account created", s->pname);
            ti_set(&s->nname, ""); ti_set(&s->npass, "");
        } else { kscopy(s->msg, "Could not create it: name already used or account limit reached", sizeof s->msg); s->msg_ok = 0; }
    } else if (s->pop == 2) {
        if (acct_remove(s->pidx) == 0) kscopy(s->msg, "Account removed (its folder in Users is kept)", sizeof s->msg);
        else { kscopy(s->msg, "Cannot remove: that is you, or the last administrator", sizeof s->msg); s->msg_ok = 0; }
    } else if (s->pop == 3) {
        int i = s->pidx;
        if (ACCT[i].admin && acct_admins() <= 1) { kscopy(s->msg, "There must be at least one administrator", sizeof s->msg); s->msg_ok = 0; }
        else { ACCT[i].admin = (u8)!ACCT[i].admin; ksnprintf(s->msg, sizeof s->msg, "%s is now %s", ACCT[i].name, ACCT[i].admin ? "an administrator" : "a standard user"); }
    }
}

static void ask(SetSt *s, int op, int idx, const char *what)
{
    s->pop = op; s->pidx = idx;
    uac_ask(what, acct_cb, s);
}

static int field(Ctx *c, SetSt *s, TI *t, int id, int x, int y, int w, const char *ph)
{
    if (c->draw) ti_draw(t, x, y, w, 34, s->focus == id, ph);
    if (c->ev && hit(c, x, y, w, 34)) { s->focus = id; ti_click(t, x, w, c->ev->a); return 1; }
    return 0;
}

static int page_acc(Ctx *c, SetSt *s, int y)
{
    int admin = acct_is_admin();
    y = heading(c, y, "Accounts");
    if (c->draw) {
        fill_rrect(c->x, y, c->w, 78, 10, TH.card, 255);
        fill_circle(c->x + 42, y + 39, 26, TH.accent, 255);
        char ini[2] = { CFG.user[0] >= 'a' && CFG.user[0] <= 'z' ? (char)(CFG.user[0] - 32) : CFG.user[0], 0 };
        draw_text_c(&F_UIL, c->x + 42, y + 39 - F_UIL.line_h / 2, TH.on_accent, ini);
        draw_text(&F_UIL, c->x + 86, y + 12, TH.text, CFG.user);
        draw_text(&F_UI, c->x + 86, y + 44, TH.dim, admin ? "Administrator  -  can change the system (asks first)" : "Standard user  -  system changes need an administrator");
    }
    y += 94;
    y = label(c, y, "Your account");
    field(c, s, &s->name, 1, c->x, y, c->w - 100, "Display name");
    if (c->draw) ui_button(c->x + c->w - 88, y, 88, 34, "Save", 1, -1);
    if (hit(c, c->x + c->w - 88, y, 88, 34) && s->name.len && cur_acct >= 0) {
        kscopy(ACCT[cur_acct].name, s->name.b, sizeof ACCT[cur_acct].name);
        kscopy(CFG.user, s->name.b, sizeof CFG.user);
        kscopy(s->msg, "Name updated", sizeof s->msg); s->msg_ok = 1; request_redraw();
    }
    y += 44;
    field(c, s, &s->pass, 2, c->x, y, c->w - 210, "New password");
    if (c->draw) { ui_button(c->x + c->w - 200, y, 96, 34, "Set", 1, -1); ui_button(c->x + c->w - 98, y, 98, 34, "Remove", 0, -1); }
    if (hit(c, c->x + c->w - 200, y, 96, 34) && cur_acct >= 0) {
        if (s->pass.len) { ACCT[cur_acct].passhash = khash(s->pass.b); CFG.passhash = ACCT[cur_acct].passhash; ti_set(&s->pass, ""); kscopy(s->msg, "Password set", sizeof s->msg); s->msg_ok = 1; }
        else { kscopy(s->msg, "Type a password first", sizeof s->msg); s->msg_ok = 0; }
        request_redraw();
    }
    if (hit(c, c->x + c->w - 98, y, 98, 34) && cur_acct >= 0) { ACCT[cur_acct].passhash = 0; CFG.passhash = 0; kscopy(s->msg, "Password removed", sizeof s->msg); s->msg_ok = 1; request_redraw(); }
    y += 52;

    y = label(c, y, "All accounts");
    for (int i = 0; i < MAX_ACCT; i++) {
        if (!ACCT[i].used) continue;
        if (c->draw) {
            fill_rrect(c->x, y, c->w, 48, 8, TH.card, 255);
            fill_circle(c->x + 28, y + 24, 16, i == cur_acct ? TH.accent : TH.border, 255);
            char ini[2] = { ACCT[i].name[0] >= 'a' && ACCT[i].name[0] <= 'z' ? (char)(ACCT[i].name[0] - 32) : ACCT[i].name[0], 0 };
            draw_text_c(&F_UIB, c->x + 28, y + 24 - F_UIB.line_h / 2, i == cur_acct ? TH.on_accent : TH.text, ini);
            draw_text(&F_UI, c->x + 56, y + 6, TH.text, ACCT[i].name);
            draw_text(&F_UIS, c->x + 56, y + 26, ACCT[i].admin ? TH.accent_hi : TH.dim, ACCT[i].admin ? (i == cur_acct ? "Administrator  (you)" : "Administrator") : (i == cur_acct ? "Standard user  (you)" : "Standard user"));
            ui_button(c->x + c->w - 262, y + 8, 150, 32, ACCT[i].admin ? "Make standard" : "Make admin", 0, GL_SHIELD);
            if (i != cur_acct) ui_button(c->x + c->w - 104, y + 8, 92, 32, "Remove", 3, GL_SHIELD);
        }
        if (hit(c, c->x + c->w - 262, y + 8, 150, 32)) ask(s, 3, i, "Change an account type");
        if (i != cur_acct && hit(c, c->x + c->w - 104, y + 8, 92, 32)) ask(s, 2, i, "Remove a user account");
        y += 54;
    }
    y += 6;
    y = label(c, y, "Add an account");
    field(c, s, &s->nname, 3, c->x, y, (c->w - 12) / 2, "Name");
    field(c, s, &s->npass, 4, c->x + (c->w + 12) / 2, y, (c->w - 12) / 2, "Password (optional)");
    y += 44;
    if (c->draw) {
        ui_button(c->x, y, 120, 34, "Standard", s->nrole == 0 ? 1 : 0, -1);
        ui_button(c->x + 128, y, 140, 34, "Administrator", s->nrole == 1 ? 1 : 0, -1);
        ui_button(c->x + c->w - 190, y, 190, 34, "Create account", 1, GL_SHIELD);
    }
    if (hit(c, c->x, y, 120, 34)) s->nrole = 0;
    if (hit(c, c->x + 128, y, 140, 34)) s->nrole = 1;
    if (hit(c, c->x + c->w - 190, y, 190, 34)) {
        if (!s->nname.len) { kscopy(s->msg, "Enter a name for the new account", sizeof s->msg); s->msg_ok = 0; }
        else {
            kscopy(s->pname, s->nname.b, sizeof s->pname);
            s->phash = s->npass.len ? khash(s->npass.b) : 0;
            s->padmin = s->nrole;
            ask(s, 1, -1, "Create a user account");
        }
    }
    y += 46;
    if (c->draw && s->msg[0]) draw_text(&F_UI, c->x, y, s->msg_ok ? TH.ok : TH.danger, s->msg);
    y += 28;
    if (c->draw) draw_text(&F_UIS, c->x, y, TH.faint, "Passwords are stored as a one-way hash on the Auroura volume (preview-grade hash).");
    return y + 30;
}

static void upd_dl_cb(int ok, void *ctx) { (void)ctx; if (ok) upd_download(); }
static void upd_del_cb(int ok, void *ctx) { (void)ctx; if (ok) upd_delete(); }

static int page_upd(Ctx *c, SetSt *s, int y)
{
    const UpdState *u = upd_state();
    char b[96];
    y = heading(c, y, "Updates");
    if (c->draw) {
        u32 col = u->state == U_ERROR ? TH.danger : (u->state == U_READY || u->state == U_UPTODATE) ? TH.ok : u->state == U_AVAILABLE ? TH.accent : TH.dim;
        fill_rrect(c->x, y, c->w, 96, 10, TH.card, 255);
        fill_circle(c->x + 34, y + 36, 16, col, 255);
        draw_mask(u->state == U_ERROR ? GL_CLOSE : u->state == U_READY || u->state == U_UPTODATE ? GL_CHECK : GL_RESTART, c->x + 26, y + 28, 0x10141A);
        ksnprintf(b, sizeof b, "Auroura %s", OS_VERSION_LONG);
        draw_text(&F_UIL, c->x + 64, y + 8, TH.text, b);
        draw_text_fit(&F_UI, c->x + 64, y + 40, c->w - 80, u->state == U_ERROR ? TH.danger : TH.dim, u->msg[0] ? u->msg : "Press Check for updates to look for a newer release.");
        if (u->state == U_DOWNLOADING || u->state == U_VERIFYING) {
            fill_rrect(c->x + 64, y + 68, c->w - 90, 8, 4, TH.border, 255);
            fill_rrect(c->x + 64, y + 68, (c->w - 90) * u->pct / 100 + 4, 8, 4, TH.accent, 255);
        }
    }
    y += 110;
    y = label(c, y, "Update server (relay)");
    field(c, s, &s->relay, 5, c->x, y, c->w - 100, "host[:port]  e.g. 10.0.2.2:8080");
    if (c->draw) ui_button(c->x + c->w - 88, y, 88, 34, "Save", 0, -1);
    if (hit(c, c->x + c->w - 88, y, 88, 34)) { kscopy(CFG.upd_host, s->relay.b, sizeof CFG.upd_host); notify("Updates", "Update server saved"); }
    y += 46;
    y = label(c, y, "Update source (GitHub owner/repo)");
    field(c, s, &s->repo, 7, c->x, y, c->w - 100, "OSD-OS-DEVELOPMENT/Auroura-Updates");
    if (c->draw) ui_button(c->x + c->w - 88, y, 88, 34, "Save", 0, -1);
    if (hit(c, c->x + c->w - 88, y, 88, 34)) { kscopy(CFG.upd_repo, s->repo.b, sizeof CFG.upd_repo); notify("Updates", "Update source saved"); }
    y += 46;
    int busy = u->state == U_CHECKING || u->state == U_DOWNLOADING || u->state == U_VERIFYING;
    if (c->draw) {
        if (!busy) ui_button(c->x, y, 190, 36, "Check for updates", 1, GL_RESTART);
        if (u->state == U_AVAILABLE) ui_button(c->x + 200, y, 230, 36, "Download and verify", 1, GL_SHIELD);
        if (u->state == U_READY) ui_button(c->x + 200, y, 190, 36, "Delete update", 3, GL_TRASH);
    }
    if (!busy && hit(c, c->x, y, 190, 36)) upd_check();
    if (u->state == U_AVAILABLE && hit(c, c->x + 200, y, 230, 36)) uac_ask("Download an update into System/Updates", upd_dl_cb, 0);
    if (u->state == U_READY && hit(c, c->x + 200, y, 190, 36)) uac_ask("Delete the downloaded update", upd_del_cb, 0);
    y += 52;
    if (u->nchecks) {
        y = label(c, y, "AROUCODE security check");
        for (int i = 0; i < u->nchecks; i++) {
            if (c->draw) {
                fill_rrect(c->x, y, c->w, 34, 8, TH.card, 255);
                draw_mask(u->ok[i] ? GL_CHECK : GL_CLOSE, c->x + 12, y + 9, u->ok[i] ? TH.ok : TH.danger);
                draw_text_fit(&F_UI, c->x + 40, y + 8, c->w - 56, TH.text, u->check[i]);
            }
            y += 40;
        }
    }
    if (c->draw) {
        draw_text(&F_UIS, c->x, y + 4, TH.faint, "Updates come from the GitHub release OSD-OS-DEVELOPMENT/Auroura-Updates.");
        draw_text(&F_UIS, c->x, y + 22, TH.faint, "GitHub needs HTTPS, which Auroura cannot do yet, so run System/Tools/update-relay.py somewhere reachable.");
    }
    return y + 44;
}

static int ai_test, ai_ok;
static char ai_msg[200];

static int page_ai(Ctx *c, SetSt *s, int y)
{
    y = heading(c, y, "Lumi AI");
    if (c->draw) {
        fill_rrect(c->x, y, c->w, 84, 10, mix(TH.card, TH.accent, 40), 255);
        draw_icon(&ICONS32[IC_LUMI], c->x + 18, y + 16);
        draw_text(&F_UIB, c->x + 62, y + 12, TH.text, "Ask an AI when Lumi does not know");
        draw_text(&F_UIS, c->x + 62, y + 36, TH.dim, "Gemini, OpenAI-style or Anthropic, through a relay you run");
        draw_text(&F_UIS, c->x + 62, y + 54, TH.dim, "(System/Tools/ai-relay.py). The API key stays on the relay.");
    }
    y += 98;
    y = row_switch(c, y, "Use AI when online", "Questions Lumi cannot answer herself go to the relay. Say \"ask ...\" to force it.", &CFG.ai_on);
    y = label(c, y, "AI relay address");
    field(c, s, &s->airelay, 6, c->x, y, c->w - 100, "host[:port]  e.g. 10.0.2.2:8090");
    if (c->draw) ui_button(c->x + c->w - 88, y, 88, 34, "Save", 0, -1);
    if (hit(c, c->x + c->w - 88, y, 88, 34)) { kscopy(CFG.ai_host, s->airelay.b, sizeof CFG.ai_host); notify("Lumi AI", "AI relay saved"); }
    y += 46;
    if (ai_test) {                                            /* a connection test is running */
        char o[200];
        int r = ai_poll(o, sizeof o);
        if (r != 0) { ai_test = 0; ai_ok = r == 1; ksnprintf(ai_msg, sizeof ai_msg, r == 1 ? "Connected. The AI said: %s" : "Could not connect: %s", o); }
        else request_redraw();
    }
    if (c->draw) ui_button(c->x, y, 170, 36, ai_test ? "Testing..." : "Test connection", 1, -1);
    if (!ai_test && hit(c, c->x, y, 170, 36)) {
        kscopy(CFG.ai_host, s->airelay.b, sizeof CFG.ai_host);
        if (!CFG.ai_host[0]) { kscopy(ai_msg, "Enter the relay address first.", sizeof ai_msg); ai_ok = 0; }
        else if (!net_info()->up) { kscopy(ai_msg, "You are offline. Connect to a network first (Settings > Network).", sizeof ai_msg); ai_ok = 0; }
        else if (ai_start("Say hello in five words.", "") == 0) { ai_test = 1; kscopy(ai_msg, "", sizeof ai_msg); }
        else { kscopy(ai_msg, "Could not start the request.", sizeof ai_msg); ai_ok = 0; }
    }
    y += 48;
    if (c->draw && ai_msg[0]) draw_text_fit(&F_UI, c->x, y, c->w, ai_ok ? TH.ok : TH.danger, ai_msg);
    y += 34;
    if (c->draw) {
        draw_text(&F_UIS, c->x, y, TH.faint, "What leaves this computer: your question (up to 200 characters) and the start of Lumi's");
        draw_text(&F_UIS, c->x, y + 18, TH.faint, "previous answer. Nothing else: no files, no account details. Off by default.");
    }
    return y + 50;
}

static int page_dev(Ctx *c, int y)
{
    y = heading(c, y, "Devices");
    y = label(c, y, "Pointer speed");
    if (c->draw) for (int i = 0; i < 5; i++) { char n[2] = { (char)('1' + i), 0 }; ui_button(c->x + i * 68, y, 60, 34, n, CFG.mouse_speed == i ? 1 : 0, -1); }
    for (int i = 0; i < 5; i++) if (hit(c, c->x + i * 68, y, 60, 34)) CFG.mouse_speed = i;
    y += 46;
    y = row_switch(c, y, "Natural scrolling", "Reverses the mouse wheel and touchpad scrolling", &CFG.nat_scroll);
    y = row_switch(c, y, "Seconds on the clock", "Show seconds in the taskbar clock", &CFG.clock_secs);
    y = label(c, y + 6, "Hardware found");
    if (!pci_count()) pci_scan();
    char v[96], wifi[96] = "No Wi-Fi adapter found", bt[96] = "No Bluetooth adapter found on the PCI bus", usb[96] = "No USB host controller found";
    int nusb = 0, usbtype = -1;
    for (int i = 0; i < pci_count(); i++) {
        const PciDev *p = pci_get(i);
        if (p->cls == 2 && p->sub == 0x80) ksnprintf(wifi, sizeof wifi, "%s %04x:%04x found, no driver for it yet", pci_vendor(p->vendor), p->vendor, p->device);
        if (p->cls == 0x0D && p->sub == 0x11) ksnprintf(bt, sizeof bt, "Adapter %04x:%04x found, no driver yet", p->vendor, p->device);
        if (p->cls == 0x0C && p->sub == 0x03) { nusb++; usbtype = p->pif; }
    }
    if (nusb) ksnprintf(usb, sizeof usb, "%d %s found, no USB driver yet", nusb, usbtype == 0x30 ? "xHCI" : usbtype == 0x20 ? "EHCI" : usbtype == 0x10 ? "OHCI" : "UHCI");
    ksnprintf(v, sizeof v, "%s", net_info()->present ? net_info()->name : "None");
    y = row_info(c, y, "Ethernet", v, net_info()->present ? TH.ok : TH.dim);
    y = row_info(c, y, "Wi-Fi", wifi, TH.dim);
    y = row_info(c, y, "Bluetooth", bt, TH.dim);
    y = row_info(c, y, "USB", usb, TH.dim);
    ksnprintf(v, sizeof v, "%d through the HID layer (PS/2 and BIOS-emulated USB use the i8042)", hid_count());
    y = row_info(c, y, "HID devices", v, TH.dim);
    y = row_info(c, y, "Battery", "Not detected (ACPI battery reading is not supported yet)", TH.dim);
    return y;
}

/* -------------------------------------------------------------- window */
static int page_net(Ctx *c, int y);
static int page_upd(Ctx *c, SetSt *s, int y);
static int page_ai(Ctx *c, SetSt *s, int y);
static int page_dev(Ctx *c, int y);
static int page_sec(Ctx *c, int y);

static int run_page(Window *w, Ctx *c, int y0)
{
    SetSt *s = w->st;
    int y = y0;
    switch (s->page) {
    case PG_PERS: y = page_pers(c, y); break;
    case PG_SYS:  y = page_sys(c, y); break;
    case PG_NET:  y = page_net(c, y); break;
    case PG_UPD:  y = page_upd(c, s, y); break;
    case PG_AI:   y = page_ai(c, s, y); break;
    case PG_DEV:  y = page_dev(c, y); break;
    case PG_SEC:  y = page_sec(c, y); break;
    case PG_PRIV: y = page_priv(c, y); break;
    default:      y = page_acc(c, s, y); break;
    }
    return y;
}

static void s_draw(Window *w, int x, int y, int cw, int ch)
{
    SetSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.window);
    fill_rect(x, y, SIDEW, ch, TH.side);
    vline(x + SIDEW - 1, y, ch, TH.border, 255);
    draw_text(&F_UIB, x + 22, y + 18, TH.dim, "Settings");
    for (int i = 0; i < PG_COUNT; i++) {
        int ry = y + 52 + i * 40;
        int hot = ui_hot(x + 10, ry, SIDEW - 20, 36);
        if (s->page == i) {
            fill_rrect(x + 10, ry, SIDEW - 20, 36, 6, mix(TH.side, TH.accent, 55), 255);
            fill_rrect(x + 10, ry + 10, 3, 16, 2, TH.accent, 255);
        } else if (hot) fill_rrect(x + 10, ry, SIDEW - 20, 36, 6, TH.hover, 255);
        draw_mask(PAGE_GLYPH[i], x + 24, ry + 10, s->page == i ? TH.accent_hi : TH.text);
        draw_text(&F_UI, x + 52, ry + (36 - F_UI.line_h) / 2, TH.text, PAGE_NAME[i]);
    }
    draw_text(&F_UIS, x + 22, y + ch - 28, TH.faint, "Auroura OS " OS_VERSION_LONG);

    int vx = x + SIDEW, vw = cw - SIDEW;
    Ctx c = { 1, 0, vx + PAD, vw - 2 * PAD - 8 };
    clip_push(vx, y, vw, ch);
    int end = run_page(w, &c, y + 24 - s->scroll);
    clip_pop();
    s->content_h = end - (y + 24 - s->scroll) + 40;
    ui_scrollbar(x + cw - 10, y + 6, ch - 12, s->content_h, ch, s->scroll);
}

static void s_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    SetSt *s = w->st;
    int vx = x + SIDEW, vw = cw - SIDEW;
    if (e->type == EV_WHEEL) {
        s->scroll += e->c * 36;
        int mx = s->content_h - ch;
        if (s->scroll > mx) s->scroll = mx;
        if (s->scroll < 0) s->scroll = 0;
        request_redraw();
        return;
    }
    if (e->type == EV_KEY) {
        if ((s->page != PG_ACC && s->page != PG_UPD && s->page != PG_AI) || !s->focus) return;
        TI *t = s->focus == 1 ? &s->name : s->focus == 2 ? &s->pass : s->focus == 3 ? &s->nname : s->focus == 5 ? &s->relay : s->focus == 6 ? &s->airelay : s->focus == 7 ? &s->repo : &s->npass;
        if (e->a == K_TAB) { s->focus = s->focus % 4 + 1; request_redraw(); return; }
        ti_key(t, e);
        request_redraw();
        return;
    }
    if (e->type != EV_DOWN || e->c != 1) return;
    if (e->a < vx) {
        for (int i = 0; i < PG_COUNT; i++)
            if (e->b >= y + 52 + i * 40 && e->b < y + 88 + i * 40) { s->page = i; s->scroll = 0; s->focus = 0; s->msg[0] = 0; }
        request_redraw();
        return;
    }
    s->focus = 0;
    Ctx c = { 0, e, vx + PAD, vw - 2 * PAD - 8 };
    run_page(w, &c, y + 24 - s->scroll);
    request_redraw();
}

const App app_settings = {
    "Settings", IC_SETTINGS, 860, 540, 560, 360, (int)sizeof(SetSt),
    s_init, s_draw, s_event, 0, 1
};
