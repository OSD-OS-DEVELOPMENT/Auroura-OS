/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Notes: a small monospace text editor */
#include "aurora.h"

typedef struct {
    int node, len, cur, top, left, modified, sel_on, sel_a, drag;
    char name[28];
    char buf[FS_CAP];
} NotesSt;

#define TBH 40
#define SBH 26
#define LH  (F_MONO.line_h + 3)
#define CW  8

static int line_start(const char *b, int p) { while (p > 0 && b[p - 1] != '\n') p--; return p; }
static int line_end(const char *b, int len, int p) { while (p < len && b[p] != '\n') p++; return p; }

static void retitle(Window *w)
{
    NotesSt *s = w->st;
    char t[72];
    ksnprintf(t, sizeof t, "Notes - %s%s", s->name, s->modified ? "*" : "");
    wm_set_title(w, t);
}

static void n_init(Window *w)
{
    NotesSt *s = w->st;
    s->node = -1;
    kscopy(s->name, "Untitled.txt", 28);
    retitle(w);
}

static void load_node(Window *w, int node)
{
    NotesSt *s = w->st;
    s->node = node;
    s->len = fs_nodes[node].size;
    memcpy(s->buf, fs_nodes[node].data, (size_t)s->len);
    s->buf[s->len] = 0;
    s->cur = s->top = s->left = s->modified = 0;
    kscopy(s->name, fs_nodes[node].name, 28);
    retitle(w);
}

void notes_open_node(int node)
{
    if (fs_nodes[node].flags & FSF_NODATA) return;                 /* binary: kernel image, update ISO */
    for (int i = 0; i < nz; i++) {
        Window *w = zorder[i];
        if (w->app == APPS[APP_NOTES] && ((NotesSt *)w->st)->node == node) { wm_focus(w); return; }
    }
    Window *w = wm_open(APP_NOTES);
    if (w) load_node(w, node);
}

void notes_open_text(const char *title, const char *text)
{
    Window *w = wm_open(APP_NOTES);
    if (!w) return;
    NotesSt *s = w->st;
    kscopy(s->name, title, 28);
    s->len = klen(text) < FS_CAP - 1 ? klen(text) : FS_CAP - 1;
    memcpy(s->buf, text, (size_t)s->len);
    s->buf[s->len] = 0;
    retitle(w);
}

static void save(Window *w);
static void notes_uac_cb(int ok, void *ctx) { if (ok) { save(ctx); request_redraw(); } }

static void save(Window *w)
{
    NotesSt *s = w->st;
    if (s->node < 0 || !fs_nodes[s->node].used) {
        int docs = fs_user_dir("Documents");
        char nm[28];
        fs_unique(docs, "Untitled", ".txt", nm, sizeof nm);
        s->node = fs_create(docs, nm);
        if (s->node < 0) return;
        kscopy(s->name, nm, 28);
    }
    if (fs_write(s->node, s->buf, s->len) < 0 && fs_last_err == FSE_ACCESS) { fs_last_err = 0; uac_ask("Save to a protected location", notes_uac_cb, w); return; }
    s->modified = 0;
    retitle(w);
}

static void cur_linecol(const NotesSt *s, int *ln, int *col)
{
    int l = 0;
    for (int i = 0; i < s->cur; i++) if (s->buf[i] == '\n') l++;
    *ln = l;
    *col = s->cur - line_start(s->buf, s->cur);
}

static void geometry(int w, int h, int *rows, int *cols)
{
    *rows = (h - TBH - SBH - 16) / LH;
    *cols = (w - 28) / CW;
    if (*rows < 1) *rows = 1;
    if (*cols < 1) *cols = 1;
}

static void ensure_visible(NotesSt *s, int w, int h)
{
    int rows, cols, ln, col;
    geometry(w, h, &rows, &cols);
    cur_linecol(s, &ln, &col);
    if (ln < s->top) s->top = ln;
    if (ln >= s->top + rows) s->top = ln - rows + 1;
    if (col < s->left) s->left = col;
    if (col >= s->left + cols) s->left = col - cols + 1;
}

static int total_lines(const NotesSt *s)
{
    int n = 1;
    for (int i = 0; i < s->len; i++) if (s->buf[i] == '\n') n++;
    return n;
}

static void sel_range(const NotesSt *s, int *a, int *b)
{
    *a = s->sel_a < s->cur ? s->sel_a : s->cur;
    *b = s->sel_a < s->cur ? s->cur : s->sel_a;
}

static int del_sel(NotesSt *s)                           /* removes the selection; 1 if something was removed */
{
    if (!s->sel_on) return 0;
    int a, b;
    sel_range(s, &a, &b);
    s->sel_on = 0;
    if (b <= a) return 0;
    memmove(s->buf + a, s->buf + b, (size_t)(s->len - b + 1));
    s->len -= b - a; s->cur = a; s->modified = 1;
    return 1;
}

static void move_begin(NotesSt *s, int shift)             /* call before moving the caret */
{
    if (shift) { if (!s->sel_on) { s->sel_on = 1; s->sel_a = s->cur; } }
    else s->sel_on = 0;
}

static void insert(NotesSt *s, const char *t, int n)
{
    if (s->len + n >= FS_CAP - 1) return;
    memmove(s->buf + s->cur + n, s->buf + s->cur, (size_t)(s->len - s->cur + 1));
    memcpy(s->buf + s->cur, t, (size_t)n);
    s->cur += n;
    s->len += n;
    s->modified = 1;
}

static void n_draw(Window *w, int x, int y, int cw, int ch)
{
    NotesSt *s = w->st;
    int rows, cols;
    geometry(cw, ch, &rows, &cols);

    /* toolbar */
    fill_rect(x, y, cw, TBH, TH.window);
    hline(x, y + TBH - 1, cw, TH.border, 255);
    ui_button(x + 10, y + 6, 70, 28, "New", 0, GL_FILEPLUS);
    ui_button(x + 88, y + 6, 76, 28, "Save", 1, GL_CHECK);
    draw_text_r(&F_UIS, x + cw - 14, y + (TBH - F_UIS.line_h) / 2, TH.dim, "Ctrl+S saves");

    /* editor */
    int ex = x, ey = y + TBH, tx = x + 14, ty = ey + 8;
    fill_rect(ex, ey, cw, ch - TBH - SBH, TH.window);
    int ln, col;
    cur_linecol(s, &ln, &col);
    int focused = wm_top() == w;
    if (ln >= s->top && ln < s->top + rows)
        fill_rect(ex, ty + (ln - s->top) * LH - 1, cw, LH, mix(TH.window, TH.accent, 22));
    clip_push(ex, ey, cw, ch - TBH - SBH);
    int pos = 0, l = 0;
    while (l < s->top && pos < s->len) { pos = line_end(s->buf, s->len, pos); if (pos < s->len) pos++; l++; }
    for (int r = 0; r < rows + 1 && pos <= s->len; r++) {
        int e = line_end(s->buf, s->len, pos);
        int from = pos + s->left;
        if (s->sel_on) {
            int a, b;
            sel_range(s, &a, &b);
            if (b > pos && a <= e && b > a) {                      /* this line overlaps the selection */
                int c0 = (a > pos ? a : pos) - pos, c1 = (b < e ? b : e) - pos + (b > e ? 1 : 0);
                int px0 = (c0 - s->left) * CW, px1 = (c1 - s->left) * CW;
                if (px1 > px0) fill_rect(tx + (px0 < 0 ? 0 : px0), ty + r * LH - 1, px1 - (px0 < 0 ? 0 : px0), LH, mix(TH.window, TH.accent, 90));
            }
        }
        if (from < e) draw_text_n(&F_MONO, tx, ty + r * LH + 1, TH.text, s->buf + from, e - from < cols + 1 ? e - from : cols + 1);
        if (e >= s->len) break;
        pos = e + 1;
    }
    if (focused && ui_blink() && ln >= s->top && ln < s->top + rows && col >= s->left)
        fill_rect(tx + (col - s->left) * CW - 1, ty + (ln - s->top) * LH, 2, LH - 2, TH.accent);
    clip_pop();
    ui_scrollbar(x + cw - 10, ey + 4, ch - TBH - SBH - 8, total_lines(s), rows, s->top);
    CURSOR_HINT = (MX >= ex && MY >= ey && MY < ey + ch - TBH - SBH && wm_top() == w) ? CUR_IBEAM : 0;
    if (!ui_hot(ex, ey, cw, ch - TBH - SBH)) CURSOR_HINT = 0;

    /* status bar */
    int sy = y + ch - SBH;
    fill_rect(x, sy, cw, SBH, TH.side);
    hline(x, sy, cw, TH.border, 255);
    char t[64];
    ksnprintf(t, sizeof t, "Ln %d, Col %d     %d chars", ln + 1, col + 1, s->len);
    draw_text(&F_UIS, x + 14, sy + (SBH - F_UIS.line_h) / 2, TH.dim, t);
    draw_text_r(&F_UIS, x + cw - 14, sy + (SBH - F_UIS.line_h) / 2, s->modified ? TH.accent : TH.ok,
                s->modified ? "Unsaved changes" : "Saved");
}

static void set_pos_from_mouse(NotesSt *s, int mx, int my, int x, int y, int cw, int ch)
{
    (void)cw; (void)ch;
    int row = (my - (y + TBH + 8)) / LH + s->top;
    int col = (mx - (x + 14) + CW / 2) / CW + s->left;
    if (row < 0) row = 0;
    if (col < 0) col = 0;
    int pos = 0, l = 0;
    while (l < row && pos < s->len) {
        int e = line_end(s->buf, s->len, pos);
        if (e >= s->len) break;
        pos = e + 1; l++;
    }
    int e = line_end(s->buf, s->len, pos);
    s->cur = pos + col < e ? pos + col : e;
}

static void n_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    NotesSt *s = w->st;
    int rows, cols;
    geometry(cw, ch, &rows, &cols);
    if (e->type == EV_DOWN && e->c == 1) {
        if (e->b < y + TBH) {
            if (e->a >= x + 10 && e->a < x + 80 && e->b >= y + 6 && e->b < y + 34) {
                s->len = s->cur = s->top = s->left = s->modified = 0;
                s->buf[0] = 0; s->node = -1;
                kscopy(s->name, "Untitled.txt", 28);
                retitle(w);
            } else if (e->a >= x + 88 && e->a < x + 164 && e->b >= y + 6 && e->b < y + 34) save(w);
        } else if (e->b < y + ch - SBH) { set_pos_from_mouse(s, e->a, e->b, x, y, cw, ch); s->sel_on = 0; s->sel_a = s->cur; s->drag = 1; }
        request_redraw();
    } else if (e->type == EV_MOVE && s->drag) {                    /* drag to select */
        set_pos_from_mouse(s, e->a, e->b, x, y, cw, ch);
        s->sel_on = s->cur != s->sel_a;
        ensure_visible(s, cw, ch);
        request_redraw();
    } else if (e->type == EV_UP) {
        s->drag = 0;
    } else if (e->type == EV_WHEEL) {
        s->top += e->c * 3;
        int mx = total_lines(s) - 1;
        if (s->top > mx) s->top = mx;
        if (s->top < 0) s->top = 0;
        request_redraw();
    } else if (e->type == EV_KEY) {
        int k = e->a;
        if (e->b & MOD_CTRL) {
            int c = klower((u8)k);
            if (c == 's') save(w);
            else if (c == 'a') { s->sel_on = s->len > 0; s->sel_a = 0; s->cur = s->len; }
            else if ((c == 'c' || c == 'x') && s->sel_on) {
                int a, b;
                sel_range(s, &a, &b);
                clip_set(s->buf + a, b - a);
                if (c == 'x') del_sel(s);
            } else if (c == 'v') {
                int cn, i;
                const char *cs = clip_text(&cn);
                del_sel(s);
                for (i = 0; i < cn; i++) {
                    char ch = cs[i];
                    if (ch == '\r') continue;
                    if (ch == '\t') ch = ' ';
                    if (ch != '\n' && (ch < 32 || ch > 126)) continue;
                    insert(s, &ch, 1);
                }
            }
            else if (c == 'n') n_event(w, &(Event){ EV_DOWN, x + 20, y + 10, 1 }, x, y, cw, ch);
            else if (k == K_HOME) { move_begin(s, e->b & MOD_SHIFT); s->cur = 0; }
            else if (k == K_END) { move_begin(s, e->b & MOD_SHIFT); s->cur = s->len; }
            ensure_visible(s, cw, ch);
            request_redraw();
            return;
        }
        int shift = e->b & MOD_SHIFT;
        if ((k >= 32 && k < 127) || k == K_ENTER || k == K_TAB) del_sel(s);          /* typing replaces the selection */
        if (k >= 32 && k < 127) { char c = (char)k; insert(s, &c, 1); }
        else if (k == K_ENTER) insert(s, "\n", 1);
        else if (k == K_TAB) insert(s, "    ", 4);
        else if ((k == K_BACKSPACE || k == K_DELETE) && del_sel(s)) { }
        else if (k == K_BACKSPACE && s->cur > 0) {
            memmove(s->buf + s->cur - 1, s->buf + s->cur, (size_t)(s->len - s->cur + 1));
            s->cur--; s->len--; s->modified = 1;
        } else if (k == K_DELETE && s->cur < s->len) {
            memmove(s->buf + s->cur, s->buf + s->cur + 1, (size_t)(s->len - s->cur));
            s->len--; s->modified = 1;
        } else if (k == K_LEFT || k == K_RIGHT || k == K_HOME || k == K_END) {
            if (!shift && s->sel_on && (k == K_LEFT || k == K_RIGHT)) {            /* collapse to the selection edge */
                int a, b;
                sel_range(s, &a, &b);
                s->cur = k == K_LEFT ? a : b; s->sel_on = 0;
            } else {
                move_begin(s, shift);
                if (k == K_LEFT && s->cur > 0) s->cur--;
                else if (k == K_RIGHT && s->cur < s->len) s->cur++;
                else if (k == K_HOME) s->cur = line_start(s->buf, s->cur);
                else if (k == K_END) s->cur = line_end(s->buf, s->len, s->cur);
                if (s->sel_on && s->sel_a == s->cur) s->sel_on = 0;
            }
        } else if (k == K_UP || k == K_DOWN) {
            move_begin(s, shift);
            int ls = line_start(s->buf, s->cur), col = s->cur - ls;
            if (k == K_UP && ls > 0) {
                int ps = line_start(s->buf, ls - 1), pl = ls - 1 - ps;
                s->cur = ps + (col < pl ? col : pl);
            } else if (k == K_DOWN) {
                int le = line_end(s->buf, s->len, s->cur);
                if (le < s->len) {
                    int ne = line_end(s->buf, s->len, le + 1), nl = ne - (le + 1);
                    s->cur = le + 1 + (col < nl ? col : nl);
                }
            }
        } else if (k == K_PGUP || k == K_PGDN) {
            for (int i = 0; i < rows - 1; i++) {
                Event ev = { EV_KEY, k == K_PGUP ? K_UP : K_DOWN, e->b & MOD_SHIFT, 0 };
                n_event(w, &ev, x, y, cw, ch);
            }
            return;
        } else return;
        ensure_visible(s, cw, ch);
        retitle(w);
        request_redraw();
    }
}

const App app_notes = {
    "Notes", IC_NOTES, 640, 460, 360, 240, (int)sizeof(NotesSt),
    n_init, n_draw, n_event, 0, 1
};
