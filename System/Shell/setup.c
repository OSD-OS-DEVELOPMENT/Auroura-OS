/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Setup wizard (Windows-style): Welcome > License > Disk > Account > Install > Finish
 *
 * One immediate-mode function (run) both draws and handles clicks so the layout can
 * never disagree with the hit-testing. EV is NULL while drawing. */
#include "aurora.h"

enum { SP_WELCOME, SP_LICENSE, SP_DISK, SP_ACCOUNT, SP_INSTALL, SP_DONE };
static int already;
static int active, media, page, sel, accept, erase_ok, focus, lic_scroll, want_next;
static u32 last_step;
static TI tf[4];                       /* name, computer, password, confirm */
static char msg[80];
static InstallState ist;
static const Event *EV;
#define DRAW if (!EV)

static const char *STEPNAME[] = { "Welcome", "License", "Disk", "Account", "Install", "Finish" };
static const char *LIC[] = {
    "AURORA PREVIEW LICENSE", "",
    "Auroura is free, open-source software released under the MIT License.", "",
    "This is an early preview. It is provided as is, without warranty of any kind.", "",
    "Setup will ERASE the partition table and the first few megabytes of the drive you",
    "choose. Do not install on a disk that holds data you need. Use a virtual machine or a",
    "spare disk while Auroura is in preview.", "",
    "Privacy: Auroura contains no telemetry, no advertising ID and no network stack.",
    "Nothing is collected or sent anywhere, now or after installation.", "",
    "Your account password is stored as a one-way hash, not as plain text. The hash is a",
    "fast, non-cryptographic one in this preview; do not reuse a password from elsewhere.", "",
    "Third-party fonts (Instrument Sans, JetBrains Mono) are licensed under the SIL Open",
    "Font License 1.1. Their license texts are installed in ProgramData/Fonts.",
};
#define NLIC (int)(sizeof LIC / sizeof LIC[0])

static int hit(int x, int y, int w, int h)
{
    return EV && EV->type == EV_DOWN && EV->c == 1 && EV->a >= x && EV->a < x + w && EV->b >= y && EV->b < y + h;
}

static int button(int x, int y, int w, int h, const char *l, int kind, int en)
{
    DRAW {
        if (en) ui_button(x, y, w, h, l, kind, -1);
        else { rrect_bordered(x, y, w, h, 6, TH.side, TH.border); draw_text_c(&F_UI, x + w / 2, y + (h - F_UI.line_h) / 2, TH.faint, l); }
    }
    return en && (hit(x, y, w, h) || (kind == 1 && want_next));
}

static int checkbox(int x, int y, int w, const char *l, int *v)
{
    DRAW {
        rrect_bordered(x, y, 20, 20, 4, *v ? TH.accent : TH.field, *v ? TH.accent : TH.faint);
        if (*v) draw_mask(GL_CHECK, x + 2, y + 2, TH.on_accent);
        draw_text_fit(&F_UI, x + 30, y + (20 - F_UI.line_h) / 2, w - 30, TH.text, l);
    }
    if (hit(x, y - 4, w, 28)) { *v = !*v; return 1; }
    return 0;
}

static void size_text(char *out, int cap, u32 sectors)
{
    u32 mb = sectors / 2048;
    if (mb >= 1024) ksnprintf(out, cap, "%d.%d GB", (int)(mb / 1024), (int)((mb % 1024) * 10 / 1024));
    else ksnprintf(out, cap, "%d MB", (int)mb);
}

void setup_start(int from_media)
{
    active = 1; media = from_media; page = SP_WELCOME; already = afs_installed; sel = -1; accept = erase_ok = 0; focus = 0; lic_scroll = 0;
    msg[0] = 0;
    for (int i = 0; i < 4; i++) ti_init(&tf[i], i < 2 ? 22 : 20);
    tf[2].pw = tf[3].pw = 1;
    ti_set(&tf[1], "AUROURA-PC");
    memset(&ist, 0, sizeof ist);
    request_redraw();
}

static void leave(int welcome)
{
    active = 0;
    if (welcome) os_boot_desktop();
    else os_resume_desktop();
}

static void run(void)
{
    int cw = SW - 60 < 880 ? SW - 60 : 880, ch = SH - 60 < 560 ? SH - 60 : 560;
    int x0 = (SW - cw) / 2, y0 = (SH - ch) / 2;
    int cx = x0 + 250, w = cw - 250 - 36, by = y0 + ch - 62;
    DRAW {
        memcpy(BB, BLUR, (size_t)SW * SH * 4);
        blend_rect(0, 0, SW, SH, 0x000000, CFG.dark ? 90 : 120);
        shadow(x0, y0, cw, ch, 28, 190, 10);
        acrylic(x0, y0, cw, ch, 14, TH.tint, TH.tint_a + 35);
        clip_push(x0, y0, 220, ch);
        fill_rrect(x0, y0, cw, ch, 14, 0x000000, 40);
        clip_pop();
        draw_icon(&ICONS32[IC_LOGO], x0 + 24, y0 + 24);
        draw_text(&F_UIB, x0 + 66, y0 + 24, TH.text, "Auroura Setup");
        draw_text(&F_UIS, x0 + 66, y0 + 43, TH.dim, "Version " OS_VERSION_LONG);
        for (int i = 0; i < 6; i++) {
            int sy = y0 + 92 + i * 38;
            int cur = i == page || (page == SP_DONE && i == 5);
            if (cur) fill_rrect(x0 + 10, sy - 6, 200, 34, 8, mix(TH.tint, TH.accent, 70), 255);
            fill_circle(x0 + 34, sy + 11, 11, i < page ? TH.ok : cur ? TH.accent : TH.border, 255);
            if (i < page) draw_mask(GL_CHECK, x0 + 26, sy + 3, 0x10141A);
            else { char n[2] = { (char)('1' + i), 0 }; draw_text_c(&F_UIS, x0 + 34, sy + 11 - F_UIS.line_h / 2, cur ? TH.on_accent : TH.dim, n); }
            draw_text(&F_UI, x0 + 56, sy + (22 - F_UI.line_h) / 2, cur ? TH.text : TH.dim, STEPNAME[i]);
        }
        vline(x0 + 220, y0 + 10, ch - 20, TH.border, 160);
    }
    int y = y0 + 34;

    switch (page) {
    case SP_WELCOME: {
        if (already) {
            int yy = by - 16;
            char iv[16];
            upd_installed_version(iv, sizeof iv);
            int newer = media && iv[0] && upd_vercmp(OS_VERSION, iv) > 0, older = media && iv[0] && upd_vercmp(OS_VERSION, iv) < 0;
            if (newer) {
                DRAW {
                    draw_text(&F_UIL, cx, y, TH.text, "A newer Auroura is on this media");
                    char t2[96];
                    ksnprintf(t2, sizeof t2, "Installed on this computer: %s      On this media: %s", iv, OS_VERSION_LONG);
                    fill_rrect(cx, y + 60, w < 540 ? w : 540, 54, 10, TH.card, 255);
                    draw_icon(&ICONS32[IC_LOGO], cx + 14, y + 71);
                    draw_text(&F_UIB, cx + 60, y + 72, TH.text, t2);
                    draw_text(&F_UI, cx, y + 134, TH.dim, "Update now? Your accounts, files and settings are kept. Only the boot area and system");
                    draw_text(&F_UI, cx, y + 156, TH.dim, "manifests are replaced.");
                }
                if (button(cx, yy, 210, 42, "Update (keeps files)", 1, 1)) { afs_update_begin(&ist, afs_disk); last_step = 0; already = 0; page = SP_INSTALL; }
                if (button(cx + 222, yy, 160, 42, "Not now", 0, 1)) { active = 0; os_start_installed(); }
                if (button(cx + 394, yy, 190, 42, "Reinstall (erases)", 0, 1)) { already = 0; afs_installed = 0; }
                break;
            }
            DRAW if (older) draw_text(&F_UIS, cx, y + 190, TH.danger, "This media is older than the installed version. Repairing it would downgrade Auroura.");
            DRAW {
                draw_text(&F_UIL, cx, y, TH.text, "Auroura is already installed");
                draw_text(&F_UI, cx, y + 40, TH.dim, "Setup only runs once. This computer already has Auroura on its disk.");
                char t[96];
                const DiskInfo *d = hal_disk(afs_disk);
                ksnprintf(t, sizeof t, "Installed on drive %d  (%s)", afs_disk, d ? d->model : "?");
                fill_rrect(cx, y + 84, w < 520 ? w : 520, 62, 10, TH.card, 255);
                draw_icon(&ICONS32[IC_FOLDER], cx + 16, y + 99);
                draw_text(&F_UIB, cx + 62, y + 94, TH.text, t);
                draw_text(&F_UIS, cx + 62, y + 118, TH.dim, "Your accounts, files, settings and apps are safe.");
                draw_text(&F_UI, cx, y + 170, TH.dim, media ? "Choose Start Auroura to sign in. Remove the install media afterwards." : "To start over you can reinstall, which erases the drive.");
            }
            if (media && button(cx, yy, 170, 42, "Start Auroura", 1, 1)) { active = 0; os_start_installed(); }
            if (!media && button(cx, yy, 170, 42, "Cancel", 1, 1)) leave(0);
            if (button(cx + 182, yy, 190, 42, "Repair (keeps files)", 0, 1)) { afs_repair_begin(&ist, afs_disk); last_step = 0; already = 0; page = SP_INSTALL; }
            if (button(cx + 382, yy, 190, 42, "Reinstall (erases)", 0, 1)) { already = 0; afs_installed = 0; }
            break;
        }
        DRAW {
            draw_text(&F_UIL, cx, y, TH.text, "Welcome to Auroura");
            draw_text(&F_UI, cx, y + 40, TH.dim, "Choose your preferences, then install.");
            static const char *lab[] = { "Language to install", "Time and currency format", "Keyboard layout" };
            static const char *val[] = { "English (United States)", "English (United States)", "US" };
            for (int i = 0; i < 3; i++) {
                draw_text(&F_UIS, cx, y + 84 + i * 62, TH.faint, lab[i]);
                rrect_bordered(cx, y + 104 + i * 62, w < 420 ? w : 420, 34, 6, TH.field, TH.border);
                draw_text(&F_UI, cx + 12, y + 104 + i * 62 + (34 - F_UI.line_h) / 2, TH.text, val[i]);
            }
        }
        int yy = by - 16;
        if (button(cx, yy, 200, 42, "Install now", 1, 1)) { page = SP_LICENSE; want_next = 0; }
        if (media) {
            if (button(cx + 212, yy, 210, 42, "Try Auroura (live)", 0, 1)) leave(1);
            if (button(cx + 434, yy, 190, 42, "Repair computer", 0, 1)) {
                leave(1);
                Window *t = wm_open(APP_TERM);
                if (t) term_run(t, "lsblk");
            }
        } else if (button(cx + 212, yy, 120, 42, "Cancel", 0, 1)) leave(0);
        break;
    }
    case SP_LICENSE: {
        DRAW {
            draw_text(&F_UIL, cx, y, TH.text, "License terms");
            rrect_bordered(cx, y + 44, w, ch - 200, 8, TH.field, TH.border);
            clip_push(cx + 2, y + 46, w - 4, ch - 204);
            for (int i = 0; i < NLIC; i++)
                draw_text(&F_UI, cx + 14, y + 56 + (i - lic_scroll) * 20, i == 0 ? TH.text : TH.dim, LIC[i]);
            clip_pop();
        }
        checkbox(cx, by - 44, w, "I accept the license terms", &accept);
        if (button(cx + w - 250, by, 110, 38, "Back", 0, 1)) page = SP_WELCOME;
        if (button(cx + w - 130, by, 130, 38, "Next", 1, accept)) { page = SP_DISK; want_next = 0; }
        break;
    }
    case SP_DISK: {
        DRAW draw_text(&F_UIL, cx, y, TH.text, "Where do you want to install Auroura?");
        int n = hal_disk_count();
        if (!n) {
            DRAW {
                fill_rrect(cx, y + 52, w, 96, 8, TH.card, 255);
                draw_text(&F_UIB, cx + 16, y + 64, TH.danger, "No compatible drive was found.");
                draw_text(&F_UI, cx + 16, y + 90, TH.dim, "Setup needs an IDE/ATA disk. In VirtualBox or VMware attach the");
                draw_text(&F_UI, cx + 16, y + 110, TH.dim, "virtual disk to the IDE controller. On a PC set SATA mode to IDE/Compatibility.");
            }
            if (button(cx, y + 170, 120, 36, "Rescan", 0, 1)) hal_disk_init();
        }
        for (int i = 0; i < n && i < 4; i++) {
            const DiskInfo *d = hal_disk(i);
            int ry = y + 52 + i * 62, ok = d->sectors >= AFS_MIN_SECTORS;
            char sz[24], t[96];
            size_text(sz, sizeof sz, d->sectors);
            DRAW {
                rrect_bordered(cx, ry, w, 54, 8, sel == i ? mix(TH.card, TH.accent, 60) : TH.card, sel == i ? TH.accent : TH.border);
                fill_circle(cx + 26, ry + 27, 9, sel == i ? TH.accent : TH.field, 255);
                if (sel != i) fill_circle(cx + 26, ry + 27, 7, TH.card, 255);
                else fill_circle(cx + 26, ry + 27, 4, TH.on_accent, 255);
                ksnprintf(t, sizeof t, "Drive %d:  %s", i, d->model[0] ? d->model : "Unknown disk");
                draw_text_fit(&F_UIB, cx + 48, ry + 8, w - 150, ok ? TH.text : TH.faint, t);
                draw_text(&F_UIS, cx + 48, ry + 30, ok ? TH.dim : TH.danger, ok ? "Unallocated space: whole disk will be used" : "Too small: Auroura needs at least 64 MB");
                draw_text_r(&F_UIB, cx + w - 16, ry + 18, ok ? TH.text : TH.faint, sz);
            }
            if (ok && hit(cx, ry, w, 54)) sel = i;
        }
        if (sel >= hal_disk_count()) sel = -1;
        if (n) checkbox(cx, by - 44, w, "I understand that everything on this drive will be erased", &erase_ok);
        if (button(cx + w - 250, by, 110, 38, "Back", 0, 1)) page = SP_LICENSE;
        if (button(cx + w - 130, by, 130, 38, "Next", 1, sel >= 0 && erase_ok)) { page = SP_ACCOUNT; want_next = 0; msg[0] = 0; }
        break;
    }
    case SP_ACCOUNT: {
        DRAW draw_text(&F_UIL, cx, y, TH.text, "Who will use this computer?");
        static const char *lab[] = { "Your name", "Computer name", "Password (optional)", "Confirm password" };
        static const char *ph[] = { "e.g. Alex", "AUROURA-PC", "Leave empty for no password", "Repeat the password" };
        for (int i = 0; i < 4; i++) {
            int fy = y + 56 + i * 62;
            DRAW { draw_text(&F_UIS, cx, fy - 2, TH.faint, lab[i]); ti_draw(&tf[i], cx, fy + 16, w < 420 ? w : 420, 36, focus == i, ph[i]); }
            if (hit(cx, fy + 16, w < 420 ? w : 420, 36)) { focus = i; ti_click(&tf[i], cx, w < 420 ? w : 420, EV->a); }
        }
        DRAW {
            draw_text(&F_UIS, cx, y + 56 + 4 * 62 - 2, TH.faint, "Theme");
        }
        int ty = y + 56 + 4 * 62 + 16;
        if (button(cx, ty, 100, 32, "Dark", CFG.dark ? 1 : 0, 1)) { CFG.dark = 1; theme_apply(); }
        if (button(cx + 108, ty, 100, 32, "Light", CFG.dark ? 0 : 1, 1)) { CFG.dark = 0; theme_apply(); }
        DRAW if (msg[0]) draw_text(&F_UI, cx + 230, ty + 6, TH.danger, msg);
        if (button(cx + w - 250, by, 110, 38, "Back", 0, 1)) page = SP_DISK;
        if (button(cx + w - 130, by, 130, 38, "Install", 1, 1)) {
            want_next = 0;
            if (!tf[0].len) { kscopy(msg, "Please enter your name", sizeof msg); focus = 0; }
            else if (!tf[1].len) { kscopy(msg, "Please enter a computer name", sizeof msg); focus = 1; }
            else if (!kstreq(tf[2].b, tf[3].b)) { kscopy(msg, "The passwords do not match", sizeof msg); focus = 3; }
            else {
                kscopy(CFG.computer, tf[1].b, sizeof CFG.computer);
                acct_reset();
                acct_sign_in(acct_add(tf[0].b, tf[2].len ? khash(tf[2].b) : 0, 1));      /* the first account is an administrator */
                afs_install_begin(&ist, sel);
                last_step = 0;
                page = SP_INSTALL;
            }
        }
        break;
    }
    case SP_INSTALL: {
        DRAW {
            draw_text(&F_UIL, cx, y, TH.text, ist.err ? "Installation failed" : ist.repair ? "Repairing Auroura" : "Installing Auroura");
            draw_text(&F_UI, cx, y + 40, ist.err ? TH.danger : TH.dim, ist.err ? ist.msg : "Please keep this window open. Your computer will not restart until Setup is done.");
            int py = y + 84;
            fill_rrect(cx, py, w, 14, 7, TH.border, 255);
            if (ist.pct > 0) fill_rrect(cx, py, (w * ist.pct) / 100 + 8, 14, 7, ist.err ? TH.danger : TH.accent, 255);
            char t[96];
            ksnprintf(t, sizeof t, "%d%%   %s", ist.pct, ist.err ? "" : ist.msg);
            draw_text_fit(&F_UI, cx, py + 26, w, TH.text, t);
            static const char *dirs[] = { "Boot", "System", "Program Files", "WindowsApps", "ProgramData", "Users", "VirtualMachines" };
            draw_text(&F_UIB, cx, py + 66, TH.text, "Folders");
            for (int i = 0; i < 7; i++) {
                int fx = cx + (i % 2) * (w / 2), fy = py + 94 + (i / 2) * 34;
                int made = ist.step > 2 || ist.done || (ist.step == 2 && ist.pct > 0) || (ist.step == 1 && i == 0 && ist.pct > 8);
                draw_icon(&ICONS16[IC_FOLDER], fx, fy + 2);
                draw_text(&F_UI, fx + 26, fy + 1, made ? TH.text : TH.faint, dirs[i]);
                if (made) draw_mask(GL_CHECK, fx + (w / 2) - 44, fy, TH.ok);
            }
        }
        if (ist.err && button(cx, by, 200, 38, "Back to disk selection", 0, 1)) { page = SP_DISK; memset(&ist, 0, sizeof ist); }
        break;
    }
    default: {
        DRAW {
            draw_icon(&IC_LOGO_BIG, cx, y);
            draw_text(&F_UIL, cx + 116, y + 14, TH.text, "Auroura is installed");
            draw_text(&F_UI, cx + 116, y + 48, TH.dim, "Your files and settings are saved on the disk.");
            draw_text(&F_UI, cx, y + 140, TH.text, "Next steps");
            draw_text(&F_UI, cx, y + 170, TH.dim, "1.  Remove the installation ISO / disc from the virtual or physical drive.");
            draw_text(&F_UI, cx, y + 196, TH.dim, "2.  Choose Restart. Auroura will start from the disk and show the sign-in screen.");
            draw_text(&F_UI, cx, y + 222, TH.dim, "3.  Sign in as");
            draw_text(&F_UIB, cx + 104, y + 222, TH.text, CFG.user);
            draw_text(&F_UI, cx, y + 262, TH.faint, "Tip: press the Astro key (Windows key) or Ctrl+Esc for the Start menu.");
        }
        if (button(cx, by, 170, 42, "Restart now", 1, 1)) os_power(1);
        if (button(cx + 182, by, 210, 42, "Continue in live session", 0, 1)) leave(1);
        break;
    }
    }
    want_next = 0;
}

int setup_active(void) { return active; }

void setup_draw(void) { EV = 0; run(); }

void setup_event(const Event *e)
{
    if (e->type == EV_KEY) {
        int k = e->a;
        if (page == SP_ACCOUNT) {
            if (k == K_TAB) { focus = (focus + 1) & 3; request_redraw(); return; }
            if (k == K_ENTER) { if (focus < 3) focus++; else want_next = 1; }
            else ti_key(&tf[focus], e);
        } else if (k == K_ENTER) want_next = 1;
        if (!want_next) { request_redraw(); return; }
    } else if (e->type == EV_WHEEL && page == SP_LICENSE) {
        lic_scroll += e->c;
        if (lic_scroll > NLIC - 8) lic_scroll = NLIC - 8;
        if (lic_scroll < 0) lic_scroll = 0;
        request_redraw();
        return;
    } else if (e->type != EV_DOWN) return;
    EV = e;
    run();
    EV = 0;
    request_redraw();
}

int setup_tick(void)
{
    if (!active) return 0;
    if (page == SP_INSTALL && !ist.err && NOW - last_step >= 40) {
        last_step = NOW;
        afs_install_step(&ist);
        if (ist.done) page = SP_DONE;
        return 1;
    }
    static u32 ph;
    if (page == SP_ACCOUNT && NOW / 500 != ph) { ph = NOW / 500; return 1; }
    return 0;
}
