/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - theme, settings and reusable widgets */
#include "aurora.h"

Config CFG = {
    .dark = 1, .accent = 0, .wall = 0, .transp = 1, .centered = 1, .rounded = 1,
    .h24 = 1, .meter = 1, .tz = 0, .user = "Auroura User", .passhash = 0,
    .computer = "AUROURA-PC", .profile = "User", .uac = 1, .anim = 1, .devmode = 0, .autolock = 10, .firewall = 1,
    .upd_repo = "OSD-OS-DEVELOPMENT/Auroura-Updates", .mouse_speed = 2
};
Theme TH;
int MX, MY, MB;
u32 NOW;
int CURSOR_HINT;

const char *const ACCENT_NAMES[ACCENT_COUNT] = { "Blue", "Violet", "Teal", "Green", "Amber", "Rose" };
const u32 ACCENT_COLORS[ACCENT_COUNT] = {
    0x3B82F6, 0x8B5CF6, 0x14B8A6, 0x22C55E, 0xF59E0B, 0xF43F5E
};

void theme_apply(void)
{
    u32 ac = ACCENT_COLORS[CFG.accent % ACCENT_COUNT];
    TH.accent = ac;
    TH.accent_hi = mix(ac, 0xFFFFFF, 40);
    TH.on_accent = (CFG.accent == 3 || CFG.accent == 4) ? 0x10141A : 0xFFFFFF;
    TH.danger = 0xE5484D;
    if (CFG.dark) {
        TH.window = 0x1E1F24; TH.side = 0x17181C; TH.title = 0x26272D; TH.title_off = 0x1B1C20;
        TH.text = 0xF2F3F5; TH.dim = 0xA7ABB5; TH.faint = 0x6B707B; TH.border = 0x34363E;
        TH.field = 0x2B2D34; TH.hover = 0x32343D; TH.press = 0x3D404B; TH.card = 0x26282F;
        TH.tint = 0x14161C; TH.tint_a = 205; TH.ok = 0x4ADE80;
    } else {
        TH.window = 0xFAFAFB; TH.side = 0xEFF0F4; TH.title = 0xECEDF1; TH.title_off = 0xF5F6F8;
        TH.text = 0x1B1D22; TH.dim = 0x5A5F6B; TH.faint = 0x8A8F9B; TH.border = 0xD3D6DD;
        TH.field = 0xFFFFFF; TH.hover = 0xE4E6EC; TH.press = 0xD8DBE3; TH.card = 0xFFFFFF;
        TH.tint = 0xF4F5F9; TH.tint_a = 195; TH.ok = 0x16A34A;
    }
}

void wall_set(int style)
{
    CFG.wall = style % WALL_COUNT;
    wall_build(CFG.wall);
    request_redraw();
}

/* ------------------------------------------------------------- widgets */
int ui_hot(int x, int y, int w, int h) { return MX >= x && MX < x + w && MY >= y && MY < y + h; }
int ui_blink(void) { return ((NOW / 500) & 1) == 0; }

u32 ANIM_DT = 16;
static struct { u32 key; int lv; } HV[128];
static int hv_next;

int hover_lv(int x, int y, int w, int h, int salt, int target)
{
    u32 key = ((u32)x * 73856093u ^ (u32)y * 19349663u ^ (u32)w * 83492791u ^ (u32)h * 2654435u ^ (u32)salt * 40503u) | 1u;
    int i;
    for (i = 0; i < 128; i++) if (HV[i].key == key) break;
    if (i == 128) { i = hv_next; hv_next = (hv_next + 1) & 127; HV[i].key = key; HV[i].lv = target; }
    int st = (int)(ANIM_DT * 255 / 110) + 1;
    int lv = HV[i].lv;
    if (!CFG.anim) lv = target;
    else if (lv < target) { lv += st; if (lv > target) lv = target; }
    else if (lv > target) { lv -= st; if (lv < target) lv = target; }
    if (lv != HV[i].lv) request_redraw();
    HV[i].lv = lv;
    return lv;
}

void ui_button(int x, int y, int w, int h, const char *label, int kind, int glyph)
{
    int hot = ui_hot(x, y, w, h), down = hot && (MB & 1);
    int lv = hover_lv(x, y, w, h, kind, hot ? 255 : 0);
    u32 fg = TH.text;
    switch (kind) {
    case 1:  fill_rrect(x, y, w, h, 6, down ? mix(TH.accent, 0, 40) : mix(TH.accent, TH.accent_hi, lv), 255); fg = TH.on_accent; break;
    case 2:  if (lv > 0) fill_rrect(x, y, w, h, 6, down ? TH.press : TH.hover, lv); break;
    case 3:  fill_rrect(x, y, w, h, 6, down ? mix(TH.danger, 0, 40) : mix(TH.danger, 0xFFFFFF, lv * 25 / 255), 255); fg = 0xFFFFFF; break;
    default: rrect_bordered(x, y, w, h, 6, down ? TH.press : mix(TH.field, TH.hover, lv), TH.border); break;
    }
    int tw = label ? text_w(&F_UI, label) : 0;
    int gw = glyph >= 0 ? 16 + (label ? 6 : 0) : 0;
    int sx = x + (w - tw - gw) / 2, dy = down ? 1 : 0;
    if (glyph >= 0) { draw_mask(glyph, sx, y + (h - 16) / 2 + dy, fg); sx += gw; }
    if (label) draw_text(&F_UI, sx, y + (h - F_UI.line_h) / 2 + dy, fg, label);
}

void ui_icon_button(int x, int y, int w, int h, int glyph, int enabled)
{
    int hot = enabled && ui_hot(x, y, w, h), down = hot && (MB & 1);
    if (hot) fill_rrect(x, y, w, h, 6, down ? TH.press : TH.hover, 255);
    draw_mask(glyph, x + (w - 16) / 2, y + (h - 16) / 2, enabled ? TH.text : TH.faint);
}

void ui_switch(int x, int y, int on)
{
    int hot = ui_hot(x, y, 40, 20);
    int lv = hover_lv(x, y, 40, 21, 7, on ? 255 : 0);
    u32 bg = mix(TH.field, hot ? TH.accent_hi : TH.accent, lv);
    rrect_bordered(x, y, 40, 20, 10, bg, mix(hot ? TH.dim : TH.faint, TH.accent, lv));
    fill_circle(x + 10 + 20 * lv / 255, y + 10, 5 + lv / 128, mix(TH.dim, TH.on_accent, lv), 255);
}

void ui_scrollbar(int x, int y, int h, int total, int visible, int pos)
{
    if (total <= visible || h < 20) return;
    int th = h * visible / total;
    if (th < 24) th = 24;
    int ty = y + (h - th) * pos / (total - visible);
    fill_rrect(x, ty, 6, th, 3, TH.faint, 150);
}

/* ---------------------------------------------------------- text input */
void ti_init(TI *t, int max)
{
    memset(t, 0, sizeof *t);
    t->max = max > 95 ? 95 : max;
}

void ti_set(TI *t, const char *s)
{
    kscopy(t->b, s, t->max + 1);
    t->len = klen(t->b);
    t->cur = t->len;
    t->fresh = 0;
}

static void ti_del(TI *t, int a, int b)                 /* delete [a,b) */
{
    memmove(t->b + a, t->b + b, (size_t)(t->len - b + 1));
    t->len -= b - a; t->cur = a; t->sel_on = 0;
}

static void ti_sel(const TI *t, int *a, int *b)
{
    *a = t->sel_on ? (t->sel_a < t->cur ? t->sel_a : t->cur) : 0;
    *b = t->sel_on ? (t->sel_a < t->cur ? t->cur : t->sel_a) : t->len;
}

int ti_key(TI *t, const Event *e)
{
    int k = e->a, shift = e->b & MOD_SHIFT;
    if (e->b & (MOD_CTRL | MOD_ALT)) {
        if (!(e->b & MOD_CTRL)) return 0;
        int c = klower((u8)k), a, b;
        if (c == 'a') { t->sel_on = t->len > 0; t->sel_a = 0; t->cur = t->len; t->fresh = 0; return 1; }
        if ((c == 'c' || c == 'x') && !t->pw) {                    /* nothing is selected: copy the whole field */
            ti_sel(t, &a, &b);
            if (t->fresh) { a = 0; b = t->len; }
            clip_set(t->b + a, b - a);
            if (c == 'x' && b > a) { ti_del(t, a, b); t->fresh = 0; }
            return 1;
        }
        if (c == 'v') {
            int n, w = 0;
            const char *src = clip_text(&n);
            if (t->fresh) { t->len = t->cur = 0; t->b[0] = 0; t->fresh = 0; }
            if (t->sel_on) { ti_sel(t, &a, &b); if (b > a) ti_del(t, a, b); t->sel_on = 0; }
            for (int i = 0; i < n && t->len < t->max; i++) {
                char ch = src[i];
                if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
                if (ch < 32 || ch > 126) continue;
                memmove(t->b + t->cur + 1, t->b + t->cur, (size_t)(t->len - t->cur + 1));
                t->b[t->cur++] = ch; t->len++; w++;
            }
            return 1;
        }
        return 0;
    }
    if (k == K_ENTER) return 2;
    if (k == K_ESC) return 3;
    if (t->fresh) {
        t->fresh = 0;
        if ((k >= 32 && k < 127) || k == K_BACKSPACE || k == K_DELETE) {
            t->len = t->cur = 0; t->b[0] = 0; t->sel_on = 0;
            if (k == K_BACKSPACE || k == K_DELETE) return 1;
        }
    }
    int move = k == K_LEFT || k == K_RIGHT || k == K_HOME || k == K_END;
    if (move) {
        if (shift) { if (!t->sel_on) { t->sel_on = 1; t->sel_a = t->cur; } }
        else if (t->sel_on) {                                       /* arrows collapse a selection to its edge */
            int a, b;
            ti_sel(t, &a, &b);
            t->sel_on = 0;
            if (k == K_LEFT) { t->cur = a; return 1; }
            if (k == K_RIGHT) { t->cur = b; return 1; }
        }
        if (k == K_LEFT) { if (t->cur > 0) t->cur--; }
        else if (k == K_RIGHT) { if (t->cur < t->len) t->cur++; }
        else if (k == K_HOME) t->cur = 0;
        else t->cur = t->len;
        if (t->sel_on && t->sel_a == t->cur) t->sel_on = 0;
        return 1;
    }
    if (t->sel_on && ((k >= 32 && k < 127) || k == K_BACKSPACE || k == K_DELETE)) {   /* typing replaces the selection */
        int a, b;
        ti_sel(t, &a, &b);
        if (b > a) ti_del(t, a, b);
        t->sel_on = 0;
        if (k == K_BACKSPACE || k == K_DELETE) return 1;
    }
    if (k >= 32 && k < 127) {
        if (t->len >= t->max) return 1;
        memmove(t->b + t->cur + 1, t->b + t->cur, (size_t)(t->len - t->cur + 1));
        t->b[t->cur++] = (char)k;
        t->len++;
        return 1;
    }
    if (k == K_BACKSPACE && t->cur > 0) {
        memmove(t->b + t->cur - 1, t->b + t->cur, (size_t)(t->len - t->cur + 1));
        t->cur--; t->len--;
        return 1;
    }
    if (k == K_DELETE && t->cur < t->len) {
        memmove(t->b + t->cur, t->b + t->cur + 1, (size_t)(t->len - t->cur));
        t->len--;
        return 1;
    }
    return 0;
}

static int ti_caret_x(const TI *t) { return t->pw ? t->cur * 12 : text_wn(&F_UI, t->b, t->cur); }
static int ti_scroll(const TI *t, int w)
{
    int cx = ti_caret_x(t);
    return cx > w - 20 ? cx - (w - 20) : 0;
}

void ti_draw(TI *t, int x, int y, int w, int h, int focus, const char *placeholder)
{
    rrect_bordered(x, y, w, h, 6, TH.field, TH.border);
    if (focus) {
        clip_push(x, y + h - 3, w, 3);
        fill_rrect(x, y, w, h, 6, TH.accent, 255);
        clip_pop();
        fill_rrect(x + 1, y + 1, w - 2, h - 3, 5, TH.field, 255);
    }
    clip_push(x + 8, y, w - 16, h);
    int sx = ti_scroll(t, w);
    int ty = y + (h - F_UI.line_h) / 2;
    if (!t->len && placeholder) draw_text(&F_UI, x + 8, ty, TH.faint, placeholder);
    if (t->fresh && t->len) fill_rrect(x + 6, y + 5, text_w(&F_UI, t->b) + 4, h - 10, 3, TH.accent, 90);
    if (t->sel_on && t->sel_a != t->cur) {
        int a = t->sel_a < t->cur ? t->sel_a : t->cur, b = t->sel_a < t->cur ? t->cur : t->sel_a;
        int xa = t->pw ? a * 12 : text_wn(&F_UI, t->b, a), xb = t->pw ? b * 12 : text_wn(&F_UI, t->b, b);
        fill_rrect(x + 7 + xa - sx, y + 5, xb - xa + 2, h - 10, 3, TH.accent, 100);
    }
    if (t->pw) {
        for (int i = 0; i < t->len; i++) fill_circle(x + 8 + i * 12 + 4 - sx, y + h / 2, 3, TH.text, 255);
    } else {
        draw_text(&F_UI, x + 8 - sx, ty, TH.text, t->b);
    }
    if (focus && ui_blink()) vline(x + 8 + ti_caret_x(t) - sx, y + 7, h - 14, TH.text, 255);
    clip_pop();
}

void ti_click(TI *t, int x, int w, int mx)
{
    int rel = mx - (x + 8) + ti_scroll(t, w);
    int best = 0, bd = 1 << 30;
    for (int i = 0; i <= t->len; i++) {
        int cx = t->pw ? i * 12 : text_wn(&F_UI, t->b, i);
        int d = cx > rel ? cx - rel : rel - cx;
        if (d < bd) { bd = d; best = i; }
    }
    t->cur = best;
    t->sel_on = 0; t->fresh = 0;
}

/* ---------------------------------------------------------- popup menu */
#define MENU_W 224
#define MENU_IH 32
static struct {
    int open, x, y, n, hover;
    MenuItem it[8];
    void (*cb)(int, void *);
    void *ctx;
} M;

void menu_open(int x, int y, const MenuItem *items, int n, void (*cb)(int, void *), void *ctx)
{
    if (n > 8) n = 8;
    for (int i = 0; i < n; i++) M.it[i] = items[i];
    M.n = n; M.cb = cb; M.ctx = ctx; M.hover = -1; M.open = 1;
    int h = n * MENU_IH + 12;
    M.x = x + MENU_W > SW - 4 ? SW - MENU_W - 4 : x;
    M.y = y + h > SH - 4 ? SH - h - 4 : y;
    request_redraw();
}
void menu_close(void) { if (M.open) { M.open = 0; request_redraw(); } }
int menu_is_open(void) { return M.open; }

void menu_draw(void)
{
    if (!M.open) return;
    int h = M.n * MENU_IH + 12;
    shadow(M.x, M.y, MENU_W, h, 14, 120, 4);
    acrylic(M.x, M.y, MENU_W, h, 8, TH.tint, TH.tint_a);
    for (int i = 0; i < M.n; i++) {
        int iy = M.y + 6 + i * MENU_IH;
        u32 fg = M.it[i].enabled ? TH.text : TH.faint;
        if (i == M.hover && M.it[i].enabled) fill_rrect(M.x + 6, iy, MENU_W - 12, MENU_IH - 2, 6, TH.hover, 255);
        int tx = M.x + 16;
        if (M.it[i].glyph >= 0) { draw_mask(M.it[i].glyph, tx, iy + 8, fg); tx += 26; }
        draw_text(&F_UI, tx, iy + (MENU_IH - 2 - F_UI.line_h) / 2, fg, M.it[i].label);
    }
}

int menu_event(const Event *e)
{
    if (!M.open) return 0;
    int h = M.n * MENU_IH + 12;
    if (e->type == EV_KEY) {
        if (e->a == K_ESC) { menu_close(); return 1; }
        if (e->a == K_DOWN) { M.hover = (M.hover + 1) % M.n; request_redraw(); return 1; }
        if (e->a == K_UP) { M.hover = (M.hover + M.n - 1) % M.n; request_redraw(); return 1; }
        if (e->a == K_ENTER && M.hover >= 0 && M.it[M.hover].enabled) {
            int id = M.it[M.hover].id; void (*cb)(int, void *) = M.cb; void *c = M.ctx;
            menu_close(); if (cb) cb(id, c);
            return 1;
        }
        return 1;
    }
    int inside = e->a >= M.x && e->a < M.x + MENU_W && e->b >= M.y && e->b < M.y + h;
    int idx = inside ? (e->b - M.y - 6) / MENU_IH : -1;
    if (idx >= M.n) idx = -1;
    if (e->type == EV_MOVE) { if (idx != M.hover) { M.hover = idx; request_redraw(); } return 1; }
    if (e->type == EV_DOWN) {
        if (idx >= 0 && M.it[idx].enabled) {
            int id = M.it[idx].id; void (*cb)(int, void *) = M.cb; void *c = M.ctx;
            menu_close(); if (cb) cb(id, c);
        } else if (!inside) menu_close();
        return 1;
    }
    return 1;
}
