/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - window manager */
#include "aurora.h"

Window wins[MAXWIN];
Window *zorder[MAXWIN];
int nz;
static int next_id = 1;
static int casc;
static void *st_cache[MAXWIN];
static const App *st_app[MAXWIN];

#define BTN_W 46

static void anim_set(Window *w, int kind)
{
    if (!CFG.anim) { w->akind = 0; return; }
    w->akind = kind; w->at0 = NOW;
    w->fx = w->x; w->fy = w->y; w->fw = w->w; w->fh = w->h;
    request_redraw();
}

static int anim_dur(int k) { return k == ANIM_CLOSE ? 150 : k == ANIM_RECT ? 200 : k == ANIM_OPEN ? 190 : 210; }
#define LERP(a, b, t) ((a) + ((b) - (a)) * (t) / 256)

void wm_minimize(Window *w)
{
    if (w->minimized || w->closing) return;
    w->minimized = 1;
    anim_set(w, ANIM_MIN);
    request_redraw();
}

static int wrad(const Window *w) { return (w->maximized || !CFG.rounded) ? 0 : 8; }

void wm_content(Window *w, int *x, int *y, int *cw, int *ch)
{
    *x = w->x + 1;
    *y = w->y + TITLE_H;
    *cw = w->w - 2;
    *ch = w->h - TITLE_H - 1;
}

void wm_set_title(Window *w, const char *s) { kscopy(w->title, s, sizeof w->title); }

void wm_set_rect(Window *w, int x, int y, int ww, int hh)
{
    int mw = w->app->minw, mh = w->app->minh;
    if (ww < mw) ww = mw;
    if (hh < mh) hh = mh;
    w->x = x; w->y = y; w->w = ww; w->h = hh;
}

Window *wm_open(int app)
{
    const App *a = APPS[app];
    int slot = -1;
    for (int i = 0; i < MAXWIN; i++) if (!wins[i].used) { slot = i; break; }
    if (slot < 0) return 0;
    Window *w = &wins[slot];
    memset(w, 0, sizeof *w);
    w->used = 1;
    w->id = next_id++;
    w->app = a;
    int aw = SW, ah = SH - TASK_H;
    int ww = a->dw > aw - 40 ? aw - 40 : a->dw;
    int hh = a->dh > ah - 40 ? ah - 40 : a->dh;
    int x = 70 + casc * 32, y = 36 + casc * 32;
    casc = (casc + 1) % 8;
    if (x + ww > aw - 8) x = aw - 8 - ww;
    if (y + hh > ah - 8) y = ah - 8 - hh;
    if (x < 4) x = 4;
    if (y < 4) y = 4;
    w->x = x; w->y = y; w->w = ww; w->h = hh;
    w->opened = NOW;
    wm_set_title(w, a->name);
    if (a->ssize) {
        if (st_cache[slot] && st_app[slot] == a) { w->st = st_cache[slot]; memset(w->st, 0, (size_t)a->ssize); }
        else { w->st = kalloc((size_t)a->ssize); st_cache[slot] = w->st; st_app[slot] = a; }
    }
    if (a->init) a->init(w);
    zorder[nz++] = w;
    anim_set(w, ANIM_OPEN);
    request_redraw();
    return w;
}

void wm_close(Window *w)
{
    if (w->closing) return;
    if (CFG.anim) { w->closing = 1; anim_set(w, ANIM_CLOSE); return; }
    int j = 0;
    for (int i = 0; i < nz; i++) if (zorder[i] != w) zorder[j++] = zorder[i];
    nz = j;
    w->used = 0;
    request_redraw();
}

void wm_close_all(void)
{
    for (int i = 0; i < nz; i++) zorder[i]->used = 0;
    nz = 0;
    request_redraw();
}

void wm_focus(Window *w)
{
    int j = 0;
    for (int i = 0; i < nz; i++) if (zorder[i] != w) zorder[j++] = zorder[i];
    zorder[j++] = w;
    nz = j;
    if (w->minimized) { w->minimized = 0; anim_set(w, ANIM_RESTORE); }
    request_redraw();
}

Window *wm_top(void)
{
    for (int i = nz - 1; i >= 0; i--) if (!zorder[i]->minimized && !zorder[i]->closing) return zorder[i];
    return 0;
}

Window *wm_find_app(int app)
{
    for (int i = nz - 1; i >= 0; i--) if (zorder[i]->app == APPS[app] && !zorder[i]->closing) return zorder[i];
    return 0;
}

void wm_toggle_min(Window *w)
{
    if (!w->minimized && wm_top() == w) wm_minimize(w);
    else wm_focus(w);
    request_redraw();
}

void wm_minimize_all(void)
{
    int any = 0;
    for (int i = 0; i < nz; i++) if (!zorder[i]->minimized && !zorder[i]->closing) any = 1;
    for (int i = 0; i < nz; i++) {
        Window *z = zorder[i];
        if (any) wm_minimize(z);
        else if (z->minimized) { z->minimized = 0; anim_set(z, ANIM_RESTORE); }
    }
    request_redraw();
}

void wm_cycle(void)
{
    Window *top = wm_top();
    for (int i = 0; i < nz; i++) {
        Window *w = zorder[i];
        if (!w->minimized && !w->closing && w != top) { wm_focus(w); return; }
    }
    for (int i = 0; i < nz; i++)           /* nothing visible but top: wake a minimized one */
        if (zorder[i]->minimized) { wm_focus(zorder[i]); return; }
}

void wm_snap(Window *w, int mode)
{
    int ax = 0, ay = 0, aw = SW, ah = SH - TASK_H;
    anim_set(w, ANIM_RECT);
    if (mode == SNAP_RESTORE) {
        if (w->has_restore) wm_set_rect(w, w->rx, w->ry, w->rw, w->rh);
        w->has_restore = w->maximized = w->snapped = 0;
        request_redraw();
        return;
    }
    if (!w->has_restore) { w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h; w->has_restore = 1; }
    w->maximized = w->snapped = 0;
    switch (mode) {
    case SNAP_LEFT:  wm_set_rect(w, ax, ay, aw / 2, ah); w->snapped = 1; break;
    case SNAP_RIGHT: wm_set_rect(w, ax + aw / 2, ay, aw - aw / 2, ah); w->snapped = 2; break;
    default:         wm_set_rect(w, ax, ay, aw, ah); w->maximized = 1; break;
    }
    request_redraw();
}

int wm_tick(void)
{
    int dirty = 0;
    for (int i = 0; i < nz; i++) {                       /* finish closing windows, end finished animations */
        Window *w = zorder[i];
        if (w->akind && NOW - w->at0 >= (u32)anim_dur(w->akind)) {
            if (w->closing) {
                for (int j = i; j < nz - 1; j++) zorder[j] = zorder[j + 1];
                nz--; i--; w->used = 0; w->closing = 0; w->akind = 0; dirty = 1;
                continue;
            }
            w->akind = 0; dirty = 1;
        }
        if (w->akind) dirty = 1;
    }
    Window *top = wm_top();
    for (int i = 0; i < nz; i++) {
        Window *w = zorder[i];
        if (w->app->tick && w->app->tick(w)) dirty = 1;
        if (w == top && w->app->blink) {
            static u32 last;
            u32 ph = NOW / 500;
            if (ph != last) { last = ph; dirty = 1; }
        }
    }
    return dirty;
}

/* ------------------------------------------------------------ hit test */
Hit wm_hit(int x, int y)
{
    Hit h = { 0, H_NONE, 0 };
    for (int i = nz - 1; i >= 0; i--) {
        Window *w = zorder[i];
        if (w->minimized || w->closing) continue;
        if (x < w->x || x >= w->x + w->w || y < w->y || y >= w->y + w->h) continue;
        h.w = w;
        int fixed = w->maximized;
        int rz = 0;
        if (!fixed) {
            if (x < w->x + 5) rz |= RZ_L;
            if (x >= w->x + w->w - 5) rz |= RZ_R;
            if (y >= w->y + w->h - 5) rz |= RZ_B;
            if (y < w->y + 3 && x < w->x + w->w - 3 * BTN_W) rz |= RZ_T;
        }
        if (rz) { h.part = H_RESIZE; h.rz = rz; return h; }
        if (y < w->y + TITLE_H) {
            int rx = w->x + w->w - x;
            if (rx <= BTN_W) h.part = H_CLOSE;
            else if (rx <= 2 * BTN_W) h.part = H_MAX;
            else if (rx <= 3 * BTN_W) h.part = H_MIN;
            else h.part = H_TITLE;
        } else h.part = H_CLIENT;
        return h;
    }
    return h;
}

/* ---------------------------------------------------------------- draw */
static void draw_window(Window *w, int focused)
{
    int x = w->x, y = w->y, ww = w->w, hh = w->h, r = wrad(w);
    if (!w->maximized) shadow(x, y, ww, hh, focused ? 18 : 10, focused ? 150 : 90, focused ? 6 : 3);
    fill_rrect(x, y, ww, hh, r, TH.border, 255);
    clip_push(x, y, ww, TITLE_H);
    fill_rrect(x + 1, y + 1, ww - 2, hh - 2, r > 0 ? r - 1 : 0, focused ? TH.title : TH.title_off, 255);
    clip_pop();
    clip_push(x, y + TITLE_H, ww, hh - TITLE_H);
    fill_rrect(x + 1, y + 1, ww - 2, hh - 2, r > 0 ? r - 1 : 0, TH.window, 255);
    clip_pop();

    /* title */
    clip_push(x, y, ww - 3 * BTN_W, TITLE_H);
    draw_icon(&ICONS16[w->app->icon], x + 12, y + (TITLE_H - 16) / 2);
    draw_text(&F_UIB, x + 36, y + (TITLE_H - F_UIB.line_h) / 2, focused ? TH.text : TH.dim, w->title);
    clip_pop();

    /* caption buttons */
    static const int gl[3] = { GL_MIN, GL_MAX, GL_CLOSE };
    for (int i = 0; i < 3; i++) {
        int bx = x + ww - (3 - i) * BTN_W;
        int hot = ui_hot(bx, y, BTN_W, TITLE_H);
        if (hot) {
            clip_push(bx, y + 1, BTN_W, TITLE_H - 1);
            fill_rrect(x + 1, y + 1, ww - 2, hh - 2, r > 0 ? r - 1 : 0, i == 2 ? TH.danger : TH.hover, 255);
            clip_pop();
        }
        int g = gl[i];
        if (i == 1 && (w->maximized)) g = GL_RESTORE;
        draw_mask(g, bx + (BTN_W - 16) / 2, y + (TITLE_H - 16) / 2, (i == 2 && hot) ? 0xFFFFFF : (focused ? TH.text : TH.dim));
    }

    /* content */
    int cx, cy, cw, ch;
    wm_content(w, &cx, &cy, &cw, &ch);
    clip_push(cx, cy, cw, ch);
    if (w->app->draw) w->app->draw(w, cx, cy, cw, ch);
    clip_pop();
}

void wm_draw_all(void)
{
    Window *top = wm_top();
    for (int i = 0; i < nz; i++) {
        Window *w = zorder[i];
        if (w->minimized && w->akind != ANIM_MIN) continue;
        int ox = w->x, oy = w->y, ow = w->w, oh = w->h, alpha = 255;
        if (w->akind) {
            int e = ease_out(w->at0, (u32)anim_dur(w->akind));
            int cx = ox + ow / 2, cy = oy + oh / 2;
            switch (w->akind) {
            case ANIM_OPEN: case ANIM_CLOSE: {
                int sc = w->akind == ANIM_OPEN ? 238 + (18 * e >> 8) : 256 - (18 * e >> 8);
                w->w = ow * sc / 256; w->h = oh * sc / 256; w->x = cx - w->w / 2; w->y = cy - w->h / 2;
                alpha = w->akind == ANIM_OPEN ? e * 255 / 256 : 255 - e * 255 / 256;
                break;
            }
            case ANIM_MIN: case ANIM_RESTORE: {
                int t = w->akind == ANIM_MIN ? e : 256 - e, tx = SW / 2, ty = SH - TASK_H / 2;
                for (int a = 0; a < APP_COUNT; a++) if (APPS[a] == w->app) tb_target(a, &tx, &ty);
                int sw_ = ow / 8, sh_ = oh / 8;
                w->w = LERP(ow, sw_, t); w->h = LERP(oh, sh_, t);
                w->x = LERP(ox, tx - sw_ / 2, t); w->y = LERP(oy, ty - sh_ / 2, t);
                alpha = 255 - (t * 215 >> 8);
                break;
            }
            default:
                w->x = LERP(w->fx, ox, e); w->y = LERP(w->fy, oy, e); w->w = LERP(w->fw, ow, e); w->h = LERP(w->fh, oh, e);
            }
            if (w->w < 40) w->w = 40;
            if (w->h < 40) w->h = 40;
        }
        if (alpha < 255) fade_begin(w->x - 48, w->y - 36, w->w + 96, w->h + 96);
        draw_window(w, w == top && !w->closing);
        if (alpha < 255) fade_end(alpha);
        w->x = ox; w->y = oy; w->w = ow; w->h = oh;
    }
}
