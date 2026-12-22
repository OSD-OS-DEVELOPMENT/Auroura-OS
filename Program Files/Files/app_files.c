/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Files: explorer over the RAM filesystem */
#include "aurora.h"

typedef struct {
    int cwd, sel, scroll;
    int hist[8], nh;
    int ren;
    TI ti;
    u32 last_click;
    int last_idx;
    int confirm;
    int pend, pnode, pdir;
    char pname[28];
    char err[80];
} FilesSt;

enum { PD_NONE, PD_NEW_DIR, PD_NEW_FILE, PD_RENAME, PD_DELETE, PD_PASTE };
static struct { int node, cut; } clip = { -1, 0 };
static void paste(Window *w);
static int bad_node = -1;

static void bad_ok(void *ctx)
{
    (void)ctx;
    if (bad_node > 0) { int was = fs_trusted; fs_trusted = 1; fs_remove(bad_node); fs_trusted = was; }   /* the file you tried to rename is destroyed */
    bad_node = -1;
    request_redraw();
}
static void new_item(Window *w, int dir);

static void files_uac_cb(int ok, void *ctx)
{
    Window *w = ctx;
    FilesSt *s = w->st;
    int p = s->pend;
    s->pend = 0;
    if (!ok) return;
    fs_last_err = 0;
    if (p == PD_NEW_DIR) new_item(w, 1);
    else if (p == PD_NEW_FILE) new_item(w, 0);
    else if (p == PD_RENAME) fs_rename(s->pnode, s->pname);
    else if (p == PD_DELETE) { fs_remove(s->pnode); s->sel = -1; }
    else if (p == PD_PASTE) paste(w);
    request_redraw();
}

static void need_uac(Window *w, int pend, int node, const char *name);

static void paste(Window *w)
{
    FilesSt *s = w->st;
    if (clip.node <= 0 || !fs_nodes[clip.node].used) return;
    int r = clip.cut ? fs_move(clip.node, s->cwd) : fs_copy(clip.node, s->cwd);
    if (r < 0) {
        if (fs_last_err == FSE_ACCESS) { need_uac(w, PD_PASTE, 0, 0); return; }
        if (fs_last_err == FSE_CRITICAL) kscopy(s->err, "Protected by the operating system: only the SYSTEM account can add items here.", sizeof s->err);
        else if (fs_last_err == FSE_CURSED) kscopy(s->err, "This file is locked. Only Startup Repair can delete, move or rename it.", sizeof s->err);
        else kscopy(s->err, "Could not paste here (name already used, or into itself).", sizeof s->err);
        fs_last_err = 0;
        return;
    }
    if (clip.cut) clip.node = -1;
}

static void need_uac(Window *w, int pend, int node, const char *name)
{
    FilesSt *s = w->st;
    s->pend = pend; s->pnode = node;
    if (name) kscopy(s->pname, name, sizeof s->pname);
    fs_last_err = 0;
    uac_ask(pend == PD_DELETE ? "Delete protected files" : pend == PD_RENAME ? "Rename protected files" : "Create items in a protected folder", files_uac_cb, w);
}

static void do_delete(Window *w)
{
    FilesSt *s = w->st;
    int n = s->sel;
    if (fs_remove(n) < 0 && fs_last_err == FSE_ACCESS) { need_uac(w, PD_DELETE, n, 0); return; }
    if (fs_last_err == FSE_CRITICAL) { fs_last_err = 0; kscopy(s->err, "Protected by the operating system. Only the SYSTEM account can delete this.", sizeof s->err); return; }
    if (fs_last_err == FSE_CURSED) { fs_last_err = 0; kscopy(s->err, "This file is locked. Only Startup Repair can delete, move or rename it.", sizeof s->err); return; }
    s->sel = -1;
}

#define TBH   44
#define SIDEW 170
#define HDR   28
#define ROW   32
#define STAT  32

static const struct { const char *name; const char *path; } SIDE[] = {
    { "Home", "~" }, { "Documents", "~Documents" }, { "Downloads", "~Downloads" }, { "Pictures", "~Pictures" },
    { "Program Files", "/Program Files" }, { "System", "/System" }, { "This PC", "/" }
};
#define NSIDE 7

static int side_target(int i)
{
    const char *p = SIDE[i].path;
    if (p[0] == '~') return fs_user_dir(p + 1);
    return fs_resolve(0, p);
}

/* responsive columns: returns x offsets (relative to list left) or -1 when hidden */
static void columns(int mw, int *typex, int *sizex, int *modx, int *namew)
{
    *typex = mw >= 640 ? mw - 300 : -1;
    *modx = mw >= 470 ? mw - 96 : -1;
    *sizex = mw >= 330 ? (mw >= 470 ? mw - 190 : mw - 100) : -1;
    int first = *typex >= 0 ? *typex : (*sizex >= 0 ? *sizex : mw);
    *namew = first - 36 - 12;
}

static void retitle(Window *w)
{
    FilesSt *s = w->st;
    char p[64], t[72];
    fs_path(s->cwd, p, sizeof p);
    ksnprintf(t, sizeof t, "Files - %s", p);
    wm_set_title(w, t);
}

static void goto_dir(Window *w, int dir, int push)
{
    FilesSt *s = w->st;
    if (dir == s->cwd) return;
    if (push) {
        if (s->nh == 8) { memmove(s->hist, s->hist + 1, 7 * sizeof(int)); s->nh--; }
        s->hist[s->nh++] = s->cwd;
    }
    s->cwd = dir;
    s->sel = -1; s->scroll = 0; s->ren = 0; s->confirm = 0;
    retitle(w);
    request_redraw();
}

static void f_init(Window *w)
{
    FilesSt *s = w->st;
    s->cwd = fs_user_dir("Documents");
    if (s->cwd < 0) s->cwd = 0;
    s->sel = -1; s->last_idx = -2;
    ti_init(&s->ti, 27);
    retitle(w);
}

void files_open_dir(int dir)
{
    Window *w = wm_find_app(APP_FILES);
    if (w) wm_focus(w); else w = wm_open(APP_FILES);
    if (w) goto_dir(w, dir, 1);
}

static int rows_visible(int ch) { int r = (ch - TBH - HDR - STAT) / ROW; return r < 1 ? 1 : r; }

static void open_node(Window *w, int n)
{
    FilesSt *fs_ = w->st;
    if (!fs_can_read(n)) { kscopy(fs_->err, "Access denied: only an administrator can open another user's folder", sizeof fs_->err); request_redraw(); return; }
    fs_->err[0] = 0;
    if (fs_nodes[n].dir) goto_dir(w, n, 1);
    else notes_open_node(n);
}

static void start_rename(FilesSt *s)
{
    if (s->sel <= 0) return;
    s->ren = 1;
    ti_set(&s->ti, fs_nodes[s->sel].name);
    s->ti.fresh = 1;
    s->confirm = 0;
}

static void new_item(Window *w, int dir)
{
    FilesSt *s = w->st;
    char nm[28];
    if (dir) fs_unique(s->cwd, "New folder", "", nm, sizeof nm);
    else fs_unique(s->cwd, "New file", ".txt", nm, sizeof nm);
    int n = dir ? fs_mkdir(s->cwd, nm) : fs_create(s->cwd, nm);
    if (n < 0) { if (fs_last_err == FSE_ACCESS) need_uac(w, dir ? PD_NEW_DIR : PD_NEW_FILE, 0, 0); else if (fs_last_err == FSE_CRITICAL) { fs_last_err = 0; kscopy(s->err, "Protected by the operating system: only the SYSTEM account can add items here.", sizeof s->err); } return; }
    s->sel = n;
    int ch[FS_MAX], c = fs_children(s->cwd, ch, FS_MAX);
    for (int i = 0; i < c; i++) if (ch[i] == n) s->scroll = i > 6 ? i - 6 : 0;
    start_rename(s);
    request_redraw();
}

static void menu_cb(int id, void *ctx)
{
    Window *w = ctx;
    FilesSt *s = w->st;
    if (id == 1 && s->sel > 0) open_node(w, s->sel);
    else if (id == 2) start_rename(s);
    else if (id == 3 && s->sel > 0) s->confirm = 1;
    else if (id == 4) new_item(w, 1);
    else if (id == 5) new_item(w, 0);
    else if (id == 6 && s->sel > 0) { clip.node = s->sel; clip.cut = 1; }
    else if (id == 7 && s->sel > 0) { clip.node = s->sel; clip.cut = 0; }
    else if (id == 8) paste(w);
    request_redraw();
}

static void f_draw(Window *w, int x, int y, int cw, int ch)
{
    FilesSt *s = w->st;
    int mw = cw - SIDEW;
    int items[FS_MAX], n = fs_children(s->cwd, items, FS_MAX);
    int vis = rows_visible(ch);
    if (s->scroll > n - vis) s->scroll = n - vis;
    if (s->scroll < 0) s->scroll = 0;

    /* toolbar */
    fill_rect(x, y, cw, TBH, TH.window);
    hline(x, y + TBH - 1, cw, TH.border, 255);
    ui_icon_button(x + 8, y + 6, 32, 32, GL_LEFT, s->nh > 0);
    ui_icon_button(x + 44, y + 6, 32, 32, GL_UP, s->cwd != 0);
    int bx = x + cw - 8 - 108;
    ui_icon_button(bx, y + 6, 32, 32, GL_FOLDERPLUS, 1);
    ui_icon_button(bx + 36, y + 6, 32, 32, GL_FILEPLUS, 1);
    ui_icon_button(bx + 72, y + 6, 32, 32, GL_TRASH, s->sel > 0);
    char path[96];
    fs_path(s->cwd, path, sizeof path);
    int px = x + 84, pw = bx - 8 - px;
    rrect_bordered(px, y + 8, pw, 28, 6, TH.field, TH.border);
    draw_icon(&ICONS16[IC_FOLDER], px + 8, y + 14);
    draw_text_fit(&F_UI, px + 30, y + 8 + (28 - F_UI.line_h) / 2, pw - 40, TH.text, path);

    /* sidebar */
    int sy = y + TBH;
    fill_rect(x, sy, SIDEW, ch - TBH, TH.side);
    vline(x + SIDEW - 1, sy, ch - TBH, TH.border, 255);
    for (int i = 0; i < NSIDE; i++) {
        int ry = sy + 8 + i * 34;
        int target = side_target(i);
        int active = target == s->cwd;
        int hot = ui_hot(x + 8, ry, SIDEW - 16, 30);
        if (active) fill_rrect(x + 8, ry, SIDEW - 16, 30, 6, mix(TH.side, TH.accent, 55), 255);
        else if (hot) fill_rrect(x + 8, ry, SIDEW - 16, 30, 6, TH.hover, 255);
        if (active) fill_rrect(x + 8, ry + 8, 3, 16, 2, TH.accent, 255);
        draw_icon(&ICONS16[IC_FOLDER], x + 20, ry + 8);
        draw_text(&F_UI, x + 46, ry + (32 - F_UI.line_h) / 2, TH.text, SIDE[i].name);
    }

    /* list header */
    int mx = x + SIDEW, ly = sy + HDR;
    fill_rect(mx, sy, mw, HDR, TH.window);
    hline(mx, sy + HDR - 1, mw, TH.border, 255);
    int tx_, sx_, mx_, nw_;
    columns(mw, &tx_, &sx_, &mx_, &nw_);
    draw_text(&F_UIS, mx + 36, sy + (HDR - F_UIS.line_h) / 2, TH.faint, "Name");
    if (tx_ >= 0) draw_text(&F_UIS, mx + tx_, sy + (HDR - F_UIS.line_h) / 2, TH.faint, "Type");
    if (sx_ >= 0) draw_text(&F_UIS, mx + sx_, sy + (HDR - F_UIS.line_h) / 2, TH.faint, "Size");
    if (mx_ >= 0) draw_text(&F_UIS, mx + mx_, sy + (HDR - F_UIS.line_h) / 2, TH.faint, "Modified");

    /* rows */
    fill_rect(mx, ly, mw, ch - TBH - HDR - STAT, TH.window);
    clip_push(mx, ly, mw, ch - TBH - HDR - STAT);
    if (!n) draw_text_c(&F_UI, mx + mw / 2, ly + 60, TH.faint, "This folder is empty");
    for (int r = 0; r < vis + 1 && s->scroll + r < n; r++) {
        int idx = items[s->scroll + r], ry = ly + r * ROW;
        const FsNode *nd = &fs_nodes[idx];
        int hot = ui_hot(mx, ry, mw, ROW) && ui_hot(mx, ly, mw, ch - TBH - HDR - STAT);
        int sel = idx == s->sel;
        if (sel) fill_rrect(mx + 6, ry + 1, mw - 12, ROW - 2, 6, mix(TH.window, TH.accent, 50), 255);
        else if (hot) fill_rrect(mx + 6, ry + 1, mw - 12, ROW - 2, 6, TH.hover, 255);
        if (fs_cursed_name(nd->name)) { fill_rrect(mx + 15, ry + 7, 13, 17, 3, 0xC8CCD4, 255); draw_text_c(&F_UIB, mx + 21, ry + 8, 0x4A5060, "?"); }
        else draw_icon(&ICONS16[fs_icon_kind((int)(nd - fs_nodes))], mx + 14, ry + 8);
        int ty = ry + (ROW - F_UI.line_h) / 2;
        if (s->ren && sel) {
            ti_draw(&s->ti, mx + 34, ry + 3, 240, ROW - 6, 1, 0);
        } else {
            draw_text_fit(&F_UI, mx + 36, ty, nw_ - 22, TH.text, nd->name);
            if (fs_prot(idx)) draw_mask_a(GL_LOCK, mx + 36 + (text_w(&F_UI, nd->name) < nw_ - 22 ? text_w(&F_UI, nd->name) : nw_ - 22) + 6, ry + 8, fs_can_read(idx) ? TH.faint : TH.danger, 200);
        }
        char kind[24], sz[24], mt[12];
        fs_kind(idx, kind, sizeof kind);
        if (nd->dir) kscopy(sz, "", sizeof sz);
        else if (nd->size < 1024) ksnprintf(sz, sizeof sz, "%d B", nd->size);
        else ksnprintf(sz, sizeof sz, "%d.%d KB", nd->size / 1024, (nd->size % 1024) * 10 / 1024);
        ksnprintf(mt, sizeof mt, "%02d:%02d", nd->mtime / 60, nd->mtime % 60);
        if (tx_ >= 0) draw_text(&F_UI, mx + tx_, ty, TH.dim, kind);
        if (sx_ >= 0) draw_text(&F_UI, mx + sx_, ty, TH.dim, sz);
        if (mx_ >= 0) draw_text(&F_UI, mx + mx_, ty, TH.dim, mt);
    }
    clip_pop();
    ui_scrollbar(mx + mw - 10, ly + 4, ch - TBH - HDR - STAT - 8, n, vis, s->scroll);

    /* status bar */
    int by = y + ch - STAT;
    fill_rect(mx, by, mw, STAT, TH.side);
    hline(mx, by, mw, TH.border, 255);
    char t[96];
    if (s->confirm && s->sel > 0) {
        ksnprintf(t, sizeof t, "Delete \"%s\" permanently?", fs_nodes[s->sel].name);
        draw_text(&F_UI, mx + 14, by + (STAT - F_UI.line_h) / 2, TH.text, t);
        ui_button(mx + mw - 170, by + 4, 76, 24, "Delete", 3, -1);
        ui_button(mx + mw - 86, by + 4, 76, 24, "Cancel", 0, -1);
    } else {
        if (s->sel > 0) {
            ksnprintf(t, sizeof t, "%s selected", fs_nodes[s->sel].name);
        } else ksnprintf(t, sizeof t, "%d item%s", n, n == 1 ? "" : "s");
        if (s->err[0]) draw_text(&F_UIS, mx + 14, by + (STAT - F_UIS.line_h) / 2, TH.danger, s->err);
        else draw_text(&F_UIS, mx + 14, by + (STAT - F_UIS.line_h) / 2, fs_prot(s->cwd) ? TH.accent_hi : TH.dim, fs_prot(s->cwd) == 1 ? "Protected system folder: changes need an administrator (UAC)" : t);
        if (mw > 520) draw_text_r(&F_UIS, mx + mw - 14, by + (STAT - F_UIS.line_h) / 2, TH.faint, "F2 rename   Del delete   Enter open");
    }
}

static void commit_rename(Window *w)
{
    FilesSt *s = w->st;
    if (s->ren && s->ti.len && fs_rename(s->sel, s->ti.b) < 0) {
        if (fs_last_err == FSE_ACCESS) need_uac(w, PD_RENAME, s->sel, s->ti.b);
        else if (fs_last_err == FSE_BADNAME) {
            fs_last_err = 0;
            bad_node = s->sel; s->sel = -1;
            msgbox_show("Auroura", "This file cannot be created on your system.", bad_ok, w);
        } else if (fs_last_err == FSE_CURSED) { fs_last_err = 0; kscopy(s->err, "This file is locked. Only Startup Repair can delete, move or rename it.", sizeof s->err); }
    }
    s->ren = 0;
    request_redraw();
}

static void f_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    FilesSt *s = w->st;
    int mw = cw - SIDEW, mx = x + SIDEW, ly = y + TBH + HDR;
    int items[FS_MAX], n = fs_children(s->cwd, items, FS_MAX);
    int vis = rows_visible(ch);

    if (e->type == EV_WHEEL) {
        s->scroll += e->c * 2;
        if (s->scroll > n - vis) s->scroll = n - vis;
        if (s->scroll < 0) s->scroll = 0;
        request_redraw();
        return;
    }
    if (e->type == EV_KEY) {
        int k = e->a;
        if (s->ren) {
            int r = ti_key(&s->ti, e);
            if (r == 2) commit_rename(w);
            else if (r == 3) { s->ren = 0; }
            request_redraw();
            return;
        }
        if (e->b & MOD_CTRL) {
            if ((k == 'x' || k == 'c') && s->sel > 0) { clip.node = s->sel; clip.cut = k == 'x'; }
            else if (k == 'v') paste(w);
            request_redraw();
            return;
        }
        int pos = -1;
        for (int i = 0; i < n; i++) if (items[i] == s->sel) pos = i;
        if (k == K_DOWN && n) { pos = pos < 0 ? 0 : (pos + 1 < n ? pos + 1 : pos); s->sel = items[pos]; }
        else if (k == K_UP && n) { pos = pos <= 0 ? 0 : pos - 1; s->sel = items[pos]; }
        else if (k == K_ENTER && s->sel > 0) open_node(w, s->sel);
        else if (k == K_BACKSPACE && s->cwd) goto_dir(w, fs_nodes[s->cwd].parent, 1);
        else if (k == K_F2) start_rename(s);
        else if (k == K_DELETE && s->sel > 0) { if (s->confirm) { do_delete(w); s->confirm = 0; } else s->confirm = 1; }
        else if (k == K_ESC) s->confirm = 0;
        else return;
        if (pos >= 0) {
            if (pos < s->scroll) s->scroll = pos;
            if (pos >= s->scroll + vis) s->scroll = pos - vis + 1;
        }
        request_redraw();
        return;
    }
    if (e->type != EV_DOWN) return;

    int left = e->c == 1, right = e->c == 2;
    if (s->ren) commit_rename(w);

    /* status-bar confirm buttons */
    int by = y + ch - STAT;
    if (s->confirm && left && e->b >= by) {
        if (e->a >= mx + mw - 170 && e->a < mx + mw - 94) { do_delete(w); }
        s->confirm = 0;
        request_redraw();
        return;
    }
    if (e->b < y + TBH && left) {
        int bx = x + cw - 8 - 108;
        if (e->b >= y + 6 && e->b < y + 38) {
            if (e->a >= x + 8 && e->a < x + 40 && s->nh > 0) { int d = s->hist[--s->nh]; goto_dir(w, d, 0); }
            else if (e->a >= x + 44 && e->a < x + 76 && s->cwd) goto_dir(w, fs_nodes[s->cwd].parent, 1);
            else if (e->a >= bx && e->a < bx + 32) new_item(w, 1);
            else if (e->a >= bx + 36 && e->a < bx + 68) new_item(w, 0);
            else if (e->a >= bx + 72 && e->a < bx + 104 && s->sel > 0) s->confirm = 1;
        }
        request_redraw();
        return;
    }
    if (e->a < x + SIDEW) {
        if (left) {
            int i = (e->b - (y + TBH + 10)) / 36;
            if (e->b >= y + TBH + 10 && i >= 0 && i < NSIDE) {
                int t = side_target(i);
                if (t >= 0) goto_dir(w, t, 1);
            }
        }
        return;
    }
    if (e->b >= ly && e->b < by) {
        int r = (e->b - ly) / ROW + s->scroll;
        if (r < n) {
            int idx = items[r];
            s->sel = idx;
            s->confirm = 0;
            if (left) {
                if (s->last_idx == idx && NOW - s->last_click < 450) { open_node(w, idx); s->last_idx = -2; }
                else { s->last_idx = idx; s->last_click = NOW; }
            } else if (right) {
                static const MenuItem it[] = {
                    { "Open", 1, 1, GL_CHEV }, { "Cut", 6, 1, GL_MIN }, { "Copy", 7, 1, GL_MAX }, { "Rename", 2, 1, GL_BRUSH }, { "Delete", 3, 1, GL_TRASH }
                };
                menu_open(e->a, e->b, it, 5, menu_cb, w);
            }
        } else {
            s->sel = -1;
            if (right) {
                static const MenuItem it[] = {
                    { "New folder", 4, 1, GL_FOLDERPLUS }, { "New text file", 5, 1, GL_FILEPLUS }, { "Paste", 8, 1, GL_CHECK }
                };
                menu_open(e->a, e->b, it, 3, menu_cb, w);
            }
        }
    }
    request_redraw();
}

const App app_files = {
    "Files", IC_FILES, 800, 500, 520, 300, (int)sizeof(FilesSt),
    f_init, f_draw, f_event, 0, 1
};
