/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - User Account Control + notifications.
 *
 * Anything that changes the system (Store installs, accounts, protected folders, Setup)
 * goes through uac_ask(). Administrators get a consent prompt; standard users must type
 * an administrator's password. A successful prompt grants a short elevation window that the
 * filesystem permission checks honour (elev_until). */
#include "aurora.h"

u32 elev_until;
static int active, sel, creds;
static char what[96], msg[64];
static UacCb cb;
static void *cb_ctx;
static TI pw;
static u32 uac_t0;

int uac_active(void) { return active; }
int uac_elevated(void) { return NOW < elev_until; }

static void grant(void)
{
    elev_until = NOW + 20000;
    klog("uac: elevation granted for '%s'", what);
}

void uac_ask(const char *w, UacCb f, void *ctx)
{
    kscopy(what, w, sizeof what);
    cb = f; cb_ctx = ctx; msg[0] = 0; sel = -1;
    if (uac_elevated() || (acct_is_admin() && !CFG.uac)) {       /* already elevated, or admin with UAC off */
        grant();
        f(1, ctx);
        return;
    }
    creds = !acct_is_admin();
    for (int i = 0; i < MAX_ACCT; i++) if (ACCT[i].used && ACCT[i].admin) { sel = i; break; }
    if (creds && sel < 0) { f(0, ctx); return; }
    ti_init(&pw, 20);
    pw.pw = 1;
    active = 1;
    uac_t0 = NOW;
    klog("uac: prompt for '%s' (%s)", what, creds ? "credentials" : "consent");
    request_redraw();
}

static void finish(int ok)
{
    active = 0;
    UacCb f = cb;
    cb = 0;
    if (ok) grant(); else klog("uac: denied");
    request_redraw();
    if (f) f(ok, cb_ctx);
}

static int admin_rows(int *idx)
{
    int n = 0;
    for (int i = 0; i < MAX_ACCT && n < 4; i++) if (ACCT[i].used && ACCT[i].admin) idx[n++] = i;
    return n;
}

static void geom(int *x, int *y, int *w, int *h)
{
    *w = 500;
    *h = creds ? 400 : 300;
    *x = (SW - *w) / 2;
    *y = (SH - *h) / 2;
}

void uac_draw(void)
{
    if (!active) return;
    int x, y, w, h;
    geom(&x, &y, &w, &h);
    int e = ease_out(uac_t0, 220);
    blend_rect(0, 0, SW, SH, 0x000000, 150 * e / 256);   /* the "secure desktop" fades in */
    y += (256 - e) * 18 / 256;
    if (e < 256) { fade_begin(x - 40, y - 30, w + 80, h + 100); request_redraw(); }
    shadow(x, y, w, h, 30, 220, 8);
    fill_rrect(x, y, w, h, 10, TH.window, 255);
    clip_push(x, y, w, 64);
    fill_rrect(x, y, w, h, 10, 0x1B4FA8, 255);
    clip_pop();
    draw_mask(GL_SHIELD, x + 22, y + 24, 0xFFFFFF);
    draw_text(&F_UIB, x + 52, y + 24, 0xFFFFFF, "User Account Control");
    draw_text(&F_UIB, x + 24, y + 86, TH.text, creds ? "An administrator's permission is needed" : "Do you want to allow this action to make changes to your device?");
    fill_rrect(x + 24, y + 124, w - 48, 62, 8, TH.card, 255);
    draw_icon(&ICONS32[IC_SETTINGS], x + 38, y + 138);
    draw_text_fit(&F_UIB, x + 84, y + 134, w - 130, TH.text, what);
    draw_text(&F_UIS, x + 84, y + 156, TH.ok, "Verified publisher: Auroura");
    int by = y + h - 60;
    if (creds) {
        draw_text(&F_UIS, x + 24, y + 200, TH.dim, "To continue, enter an administrator password.");
        int rows[4], n = admin_rows(rows);
        for (int i = 0; i < n; i++) {
            int ry = y + 222 + i * 30;
            fill_circle(x + 36, ry + 12, 9, rows[i] == sel ? TH.accent : TH.field, 255);
            if (rows[i] != sel) fill_circle(x + 36, ry + 12, 7, TH.window, 255);
            else fill_circle(x + 36, ry + 12, 4, TH.on_accent, 255);
            draw_text(&F_UI, x + 56, ry + 4, TH.text, ACCT[rows[i]].name);
            draw_text_r(&F_UIS, x + w - 28, ry + 6, TH.faint, ACCT[rows[i]].passhash ? "" : "no password");
        }
        ti_draw(&pw, x + 24, by - 52, w - 48, 36, 1, "Password");
        if (msg[0]) draw_text(&F_UIS, x + 24, by - 12, TH.danger, msg);
    } else {
        draw_text(&F_UIS, x + 24, y + 200, TH.dim, "You are signed in as an administrator. Only continue if you started this action.");
    }
    ui_button(x + w - 250, by, 110, 38, "Yes", 1, -1);
    ui_button(x + w - 130, by, 106, 38, "No", 0, -1);
    fade_end(e * 255 / 256);
}

int uac_event(const Event *e)
{
    if (!active) return 0;
    int x, y, w, h;
    geom(&x, &y, &w, &h);
    int by = y + h - 60;
    int yes = 0, no = 0;
    if (e->type == EV_KEY) {
        if (e->a == K_ESC) no = 1;
        else if (e->a == K_ENTER) yes = 1;
        else if (creds) { ti_key(&pw, e); request_redraw(); return 1; }
    } else if (e->type == EV_DOWN && e->c == 1) {
        if (e->b >= by && e->b < by + 38) {
            if (e->a >= x + w - 250 && e->a < x + w - 140) yes = 1;
            else if (e->a >= x + w - 130 && e->a < x + w - 24) no = 1;
        }
        if (creds) {
            int rows[4], n = admin_rows(rows);
            for (int i = 0; i < n; i++)
                if (e->a >= x + 24 && e->a < x + w - 24 && e->b >= y + 222 + i * 30 && e->b < y + 250 + i * 30) sel = rows[i];
            if (e->b >= by - 52 && e->b < by - 16) ti_click(&pw, x + 24, w - 48, e->a);
        }
    } else if (e->type == EV_MOVE) request_redraw();
    if (no) { finish(0); return 1; }
    if (yes) {
        if (creds) {
            int ok = sel >= 0 && ((ACCT[sel].passhash == 0 && pw.len == 0) || (ACCT[sel].passhash && khash(pw.b) == ACCT[sel].passhash));
            if (!ok) { kscopy(msg, "Incorrect password. Try again.", sizeof msg); ti_set(&pw, ""); request_redraw(); return 1; }
        }
        finish(1);
        return 1;
    }
    request_redraw();
    return 1;
}

/* ---------------------------------------------------------- notifications */
#define NT 3
static struct { char title[40], text[96]; u32 until; } toast[NT];

void notify(const char *title, const char *text)
{
    for (int i = NT - 1; i > 0; i--) toast[i] = toast[i - 1];
    kscopy(toast[0].title, title, sizeof toast[0].title);
    kscopy(toast[0].text, text, sizeof toast[0].text);
    toast[0].until = NOW + 5000;
    klog("notify: %s - %s", title, text);
    request_redraw();
}

int toast_tick(void)
{
    static int shown;
    int n = 0;
    for (int i = 0; i < NT; i++) if (NOW < toast[i].until) n++;
    int changed = n != shown;
    shown = n;
    return changed || n;
}

void toast_draw(void)
{
    int n = 0;
    for (int i = 0; i < NT; i++) {
        if (NOW >= toast[i].until) continue;
        int w = 340, h = 70, x = SW - w - 16, y = SH - TASK_H - 16 - (n + 1) * (h + 10) + 10;
        int age = ease_out(toast[i].until - 5000, 260), left = (int)(toast[i].until - NOW);
        x += (256 - age) * 70 / 256 + (left < 300 ? (300 - left) * 90 / 300 : 0);
        shadow(x, y, w, h, 14, 140, 4);
        acrylic(x, y, w, h, 10, TH.tint, TH.tint_a + 30);
        draw_icon(&ICONS32[IC_LOGO], x + 14, y + 19);
        draw_text_fit(&F_UIB, x + 58, y + 12, w - 72, TH.text, toast[i].title);
        draw_text_fit(&F_UI, x + 58, y + 36, w - 72, TH.dim, toast[i].text);
        n++;
    }
}

/* ---------------------------------------------------------------- message box */
static int mb_on;
static char mb_title[48], mb_text[300];
static void (*mb_cb)(void *);
static void *mb_ctx;
static u32 mb_t0;

void msgbox_show(const char *title, const char *text, void (*cb)(void *), void *ctx)
{
    kscopy(mb_title, title, sizeof mb_title);
    kscopy(mb_text, text, sizeof mb_text);
    mb_cb = cb; mb_ctx = ctx; mb_on = 1; mb_t0 = NOW;
    request_redraw();
}

int msgbox_active(void) { return mb_on; }

/* greedy word wrap: number of characters of s that fit on one line of the given pixel width */
static int mb_fit(const char *s, int maxw)
{
    int n = klen(s), best = 0;
    if (text_wn(&F_UI, s, n) <= maxw) return n;
    for (int i = 1; i < n; i++) if (s[i] == ' ' && text_wn(&F_UI, s, i) <= maxw) best = i;
    return best ? best : n < 40 ? n : 40;
}

static int mb_nlines(void)
{
    int n = 0;
    for (const char *p = mb_text; *p && n < 8;) { p += mb_fit(p, 412); while (*p == ' ') p++; n++; }
    return n ? n : 1;
}

static void mb_geom(int *x, int *y, int *w, int *h) { *w = 460; *h = 150 + mb_nlines() * 22; *x = (SW - *w) / 2; *y = (SH - *h) / 2; }

const char *msgbox_text(void) { return mb_on ? mb_text : ""; }

void msgbox_draw(void)
{
    if (!mb_on) return;
    int x, y, w, h;
    mb_geom(&x, &y, &w, &h);
    int e = ease_out(mb_t0, 180);
    blend_rect(0, 0, SW, SH, 0x000000, 120 * e / 256);
    y += (256 - e) * 14 / 256;
    if (e < 256) { fade_begin(x - 40, y - 30, w + 80, h + 90); request_redraw(); }
    shadow(x, y, w, h, 28, 210, 8);
    fill_rrect(x, y, w, h, 10, TH.window, 255);
    clip_push(x, y, w, 50);
    int err = kstreq(mb_title, "Aurora") || kstreq(mb_title, "Auroura");     /* errors are red, notices use the accent colour */
    fill_rrect(x, y, w, h, 10, err ? 0xB3261E : TH.accent, 255);
    clip_pop();
    draw_mask(err ? GL_CLOSE : GL_INFO, x + 20, y + 17, 0xFFFFFF);
    draw_text(&F_UIB, x + 48, y + 16, 0xFFFFFF, mb_title);
    int ly = y + 74;
    for (const char *p = mb_text; *p && ly < y + h - 60;) {
        int n = mb_fit(p, w - 48);
        char line[120];
        if (n > 118) n = 118;
        memcpy(line, p, (size_t)n); line[n] = 0;
        draw_text(&F_UI, x + 24, ly, TH.text, line);
        p += n; while (*p == ' ') p++;
        ly += 22;
    }
    ui_button(x + w - 110, y + h - 58, 86, 38, "OK", 1, -1);
    fade_end(e * 255 / 256);
}

int msgbox_event(const Event *e)
{
    if (!mb_on) return 0;
    int x, y, w, h;
    mb_geom(&x, &y, &w, &h);
    int ok = 0;
    if (e->type == EV_KEY && (e->a == K_ENTER || e->a == K_ESC || e->a == ' ')) ok = 1;
    else if (e->type == EV_DOWN && e->c == 1 && e->a >= x + w - 110 && e->a < x + w - 24 && e->b >= y + h - 58 && e->b < y + h - 20) ok = 1;
    if (ok) {
        mb_on = 0;
        void (*f)(void *) = mb_cb;
        mb_cb = 0;
        request_redraw();
        if (f) f(mb_ctx);
    } else if (e->type == EV_MOVE) request_redraw();
    return 1;
}
