/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Auroura OS - shared kernel header
 *
 * One header on purpose: the whole OS is small enough that a single API
 * surface is easier to read than a maze of includes.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef uint64_t u64;
typedef int64_t s64;

#define OS_NAME    "Auroura"
#define OS_VERSION "0.6"
#define OS_VERSION_LONG OS_VERSION                /* what people see: "0.6" */

#ifdef HOST
#include <string.h>
#else
void  *memset(void *d, int c, size_t n);
void  *memcpy(void *d, const void *s, size_t n);
void  *memmove(void *d, const void *s, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
#endif

/* ------------------------------------------------------------------ util */
int    ksnprintf(char *out, int cap, const char *fmt, ...);
int    kvsnprintf(char *out, int cap, const char *fmt, va_list ap);
void   kscopy(char *d, const char *s, int cap);
int    klen(const char *s);
int    kstreq(const char *a, const char *b);
int    kstrieq(const char *a, const char *b);
int    kstartswith(const char *s, const char *p);
const char *kstrcasestr(const char *h, const char *n);
int    kisalpha(int c);
int    kisdigit(int c);
int    klower(int c);
int    katoi(const char *s);
typedef struct { u32 h[8]; u8 buf[64]; int n; u32 lo, hi; } Sha256;
void sha256_init(Sha256 *s);
void sha256_update(Sha256 *s, const u8 *d, int n);
void sha256_hex(Sha256 *s, char *out);
void   kheap_init(void *base, size_t size);
void  *kalloc(size_t n);
size_t kheap_used(void);
size_t kheap_size(void);
s32    muldiv(s32 a, s32 b, s32 c);
u32    krand(void);

/* ------------------------------------------------------------------- hal */
typedef struct { int year, month, day, hour, min, sec, wday; } DateTime;
typedef struct { void *fb; int pitch, bpp, w, h; } FbInfo;
typedef struct { int type, a, b, c; } Event;
enum { EV_NONE, EV_MOVE, EV_DOWN, EV_UP, EV_WHEEL, EV_KEY };
/* EV_MOVE a=x b=y | EV_DOWN/UP a=x b=y c=button(1 L,2 R,4 M)
 * EV_WHEEL a=x b=y c=+down/-up | EV_KEY a=key b=mods */
enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4, MOD_WIN = 8 };
enum {
    K_BACKSPACE = 8, K_TAB = 9, K_ENTER = 10, K_ESC = 27, K_DELETE = 127,
    K_UP = 256, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_PGUP, K_PGDN, K_INS,
    K_F1 = 270, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_F11, K_F12,
    K_WIN = 290
};
u32  hal_ms(void);
void hal_wait(void);                 /* sleep until next interrupt */
void hal_sleep_ms(int ms);
int  hal_poll(Event *e);
void hal_time(DateTime *dt);         /* RTC (UTC) */
typedef struct { int ok, have_s5, have_reset; u16 pm1a, pm1b, typa, typb, smi_cmd; u8 acpi_enable, reset_space, reset_val; u32 reset_addr; } AcpiInfo;
int  acpi_scan(AcpiInfo *out);           /* parse the ACPI tables: 1 if soft-off is possible */
void acpi_init(void);
void hal_reboot(void);
void hal_shutdown(void);
int  hal_cpu_pct(void);              /* busy percent over the last second */
void hal_fbinfo(FbInfo *fb);

/* ------------------------------------------------------------------- gfx */
typedef struct { s8 xo, yo; u8 w, h, adv; u16 off; } Glyph;
typedef struct { int first, last, line_h, ascent, mono; const Glyph *g; const u8 *d; } Font;
typedef struct { int w, h; const u32 *px; } Icon;     /* ARGB */
typedef struct { int w, h; const u8 *a; } Mask;       /* alpha */
#include "assets.h"

extern int SW, SH;
extern u32 *BB, *WALL, *BLUR;

static inline u32 mix(u32 d, u32 s, int a)
{
    if (a >= 255) return s;
    if (a <= 0) return d;
    int ia = 255 - a;
    u32 rb = (d & 0xFF00FF) * ia + (s & 0xFF00FF) * a + 0x800080;
    rb = ((rb + ((rb >> 8) & 0xFF00FF)) >> 8) & 0xFF00FF;
    u32 g = ((d >> 8) & 255) * ia + ((s >> 8) & 255) * a + 128;
    g = ((g + (g >> 8)) >> 8) & 255;
    return rb | (g << 8);
}
#define RGB(r, g, b) (((u32)(r) << 16) | ((u32)(g) << 8) | (u32)(b))

void gfx_init(const FbInfo *fb, u32 *bb, u32 *wall, u32 *blur);
void clip_reset(void);
void clip_push(int x, int y, int w, int h);
void clip_pop(void);
void fill_rect(int x, int y, int w, int h, u32 c);
void blend_rect(int x, int y, int w, int h, u32 c, int a);
void fill_rrect(int x, int y, int w, int h, int r, u32 c, int a);
void rrect_bordered(int x, int y, int w, int h, int r, u32 fill, u32 border);
void fill_circle(int cx, int cy, int r, u32 c, int a);
void gradient_v(int x, int y, int w, int h, u32 c1, u32 c2);
void acrylic(int x, int y, int w, int h, int r, u32 tint, int a);
void shadow(int x, int y, int w, int h, int spread, int strength, int yoff);
void blit(int x, int y, int w, int h, const u32 *src, int stride);
void hline(int x, int y, int w, u32 c, int a);
void vline(int x, int y, int h, u32 c, int a);
int  text_w(const Font *f, const char *s);
int  text_wn(const Font *f, const char *s, int n);
int  draw_text(const Font *f, int x, int y, u32 c, const char *s);
int  draw_text_n(const Font *f, int x, int y, u32 c, const char *s, int n);
void draw_text_c(const Font *f, int cx, int y, u32 c, const char *s);
void draw_text_r(const Font *f, int rx, int y, u32 c, const char *s);
void draw_text_fit(const Font *f, int x, int y, int maxw, u32 c, const char *s);
void draw_icon(const Icon *ic, int x, int y);
void draw_icon_a(const Icon *ic, int x, int y, int alpha);
void draw_mask(int glyph, int x, int y, u32 c);
void draw_mask_a(int glyph, int x, int y, u32 c, int a);
void wall_render(int style, u32 *out, int w, int h, int stride);
void wall_build(int style);
#define WALL_COUNT 6
const char *wall_name(int style);
int  wall_is_light(int style);
void present_full(void);
extern void (*gfx_busy_cb)(void);
void splash_draw_frame(unsigned t);
void shadow_invalidate(int x, int y, int w, int h);
void present_rect(int x, int y, int w, int h);
void cursor_kind_set(int kind);
void cursor_move(int x, int y);
void cursor_draw_after_present(int x, int y);
enum { CUR_ARROW, CUR_IBEAM, CUR_EW, CUR_NS, CUR_NWSE, CUR_NESW, CUR_COUNT };

/* -------------------------------------------------------------------- fs */
#define FS_MAX 256
#define FS_CAP 8192
#define FSF_RAW 1                 /* node maps to the raw boot area (kernel image) */
#define FSF_BLOB 2                /* large file stored in the update region of the disk (System/Updates) */
#define FSF_NODATA (FSF_RAW | FSF_BLOB)
#define UPD_LBA 8192              /* update region: 16 MiB right after the file slots */
#define UPD_MAX (16u << 20)
typedef struct {
    char name[28];
    u8 used, dir;
    s16 parent;
    int size;
    u16 mtime;           /* minutes since midnight at last write */
    u16 flags;
    u8 dirty;
    u32 raw_lba, raw_len;
    char *data;
} FsNode;
typedef struct { const char *path; int dir; const char *text; } TreeEnt;
extern const TreeEnt TREE[];
extern const int TREE_N;
extern FsNode fs_nodes[FS_MAX];
extern int fs_dirty;
void fs_init(const char *user);          /* builds the default tree (Boot, System, Users/<user>...) */
int  fs_user_dir(const char *sub);       /* /Users/<profile>/<sub>, or the home dir for "" */
int  fs_find(int dir, const char *name);
int  fs_resolve(int cwd, const char *path);
int  fs_mkdir(int dir, const char *name);
int  fs_create(int dir, const char *name);
int  fs_write(int idx, const char *data, int len);
int  fs_append(int idx, const char *data, int len);
int  fs_remove(int idx);
int  fs_rename(int idx, const char *name);
void fs_path(int idx, char *out, int cap);
int  fs_children(int dir, int *out, int max);
void fs_unique(int dir, const char *base, const char *ext, char *out, int cap);
int  fs_count(void);
void fs_kind(int idx, char *out, int cap);
/* permissions: 0 = own profile / Public (free), 1 = system area (needs elevation), 2 = another user's profile */
#define FSE_ACCESS 2
#define FSE_CRITICAL 3          /* protected by the operating system: SYSTEM account only */
#define FSE_CURSED 4            /* a reserved file: only Startup Repair can delete, move or rename it */
#define FSE_BADNAME 5           /* reserved name: this file cannot be created on your system */
extern int fs_dev_create, fs_repairing;
int  fs_cursed_name(const char *name);
int  fs_is_cursed(int idx);
int  fs_cursed_count(void);
int  fs_move(int idx, int newdir);
int  fs_copy(int idx, int newdir);
int  fs_icon_kind(int idx);                              /* IC_* for a file or folder, by type */
extern int fs_adm_event;                                 /* a .adm file was just created or renamed to .adm */
const char *msgbox_text(void);                           /* test hook */
int  fs_blob_create(int dir, const char *name, u32 len);
u8  *upd_buf(u32 cap);                          /* RAM staging buffer for a downloaded update */
int  blob_commit(int node, u32 len);            /* write the staged bytes to the disk region (installed systems) */
int  blob_read(int node, u32 off, u8 *dst, int n);
void afs_blob_wipe(int node);
u32  blob_alloc(u32 len);                       /* first free run of sectors in the large-file area, 0 if full */
typedef struct { int w, h; u32 *px; } Img;      /* decoded image: ARGB pixels in a shared buffer */
int  img_decode(const u8 *data, int len, Img *out, char *err, int cap);
int  img_load(int node, Img *out, char *err, int cap);        /* a file or large file in the filesystem */
void draw_image(const Img *im, int dx, int dy, int dw, int dh);   /* scaled, clipped, alpha over a checkerboard */
void photos_open_node(int node);
void fs_refresh_version(void);                  /* rewrite /System/version.txt + components.txt from the built-in manifests */
extern int fs_system, fs_doom;
int  fs_critical(int idx);
int  fs_integrity(char *why, int cap);
int  fs_repair(void);
int  fs_restore(void);
extern int fs_last_err, fs_trusted;
extern u32 elev_until;
int  fs_prot(int idx);
int  fs_can_read(int idx);
int  fs_can_write(int idx);
void fs_make_profile(const char *profile);

/* ------------------------------------------------------------- accounts */
#define MAX_ACCT 8
typedef struct { char name[22]; char profile[26]; u8 admin, used; u32 passhash; u8 pad[2]; } Account;
extern Account ACCT[MAX_ACCT];
extern int cur_acct;
int  acct_count(void);
int  acct_admins(void);
int  acct_add(const char *name, u32 hash, int admin);     /* returns index or -1 */
int  acct_remove(int i);
void acct_sign_in(int i);
int  acct_is_admin(void);
void acct_reset(void);

/* --------------------------------------------- UAC, notifications, logging */
typedef void (*UacCb)(int ok, void *ctx);
void uac_ask(const char *what, UacCb cb, void *ctx);
int  uac_active(void);
void uac_draw(void);
int  uac_event(const Event *e);
int  uac_elevated(void);
void notify(const char *title, const char *text);
int  toast_tick(void);
void msgbox_show(const char *title, const char *text, void (*cb)(void *), void *ctx);
int  msgbox_active(void);
void msgbox_draw(void);
int  msgbox_event(const Event *e);
void toast_draw(void);
void klog(const char *fmt, ...);
const char *klog_buf(void);
void hal_serial_puts(const char *s);
void store_request(int app, int install);
void bsod_draw(const char *code, u32 hexcode, const char *detail, int pct, const char *foot);
void recovery_draw(const char *reason, int busy, const char *result);
void bugcheck(const char *code, u32 hexcode, const char *detail);
/* ---- updates (System/Shell/update.c) ---- */
enum { U_IDLE, U_CHECKING, U_UPTODATE, U_AVAILABLE, U_DOWNLOADING, U_VERIFYING, U_READY, U_ERROR };
typedef struct {
    int state, pct, newer, nchecks;
    char msg[160], tag[32], asset[64], digest[72], file[40];
    u32 size;
    char check[8][96];
    int ok[8];
} UpdState;
const UpdState *upd_state(void);
void upd_check(void);
void upd_download(void);                 /* needs consent: the Settings page asks through UAC first */
void upd_delete(void);
void upd_tick(void);
int  upd_vercmp(const char *a, const char *b);
/* ---- Lumi AI (System/Shell/lumiai.c) ---- */
int  ai_ready(void);                                   /* enabled, relay set, network up, HTTP client free */
int  ai_start(const char *question, const char *context);
int  ai_poll(char *out, int cap);                      /* 0 running, 1 done (out = answer), -1 failed (out = reason) */
void ai_cancel(void);
int  upd_installed_version(char *out, int cap);      /* version recorded in /System/version.txt */
/* ---- input hooks and HID (System/Drivers/hid.c) ---- */
void input_push(int type, int a, int b, int c);
void input_mouse_move(int dx, int dy_down, int buttons, int wheel);   /* relative pointer */
void input_mouse_abs(int nx, int ny, int buttons);                    /* absolute pointer, 0..32767 on both axes */
int  hid_attach(const u8 *desc, int len, const char *name);           /* -> device id, or -1 */
void hid_detach(int id);
void hid_report(int id, const u8 *report, int len);
void hid_tick(void);
int  hid_count(void);
int  hid_info(int idx, char *out, int cap);
/* ---- PCI list (System/Shell/devinfo.c) ---- */
typedef struct { u8 bus, dev, fn, cls, sub, pif; u16 vendor, device; } PciDev;
u32  hal_pci_read(int bus, int dev, int fn, int reg);
int  pci_scan(void);
int  pci_count(void);
const PciDev *pci_get(int i);
const char *pci_vendor(u16 v);
const char *pci_class(const PciDev *p);
int  dev_exec(const char *line, void (*out)(void *, int, const char *), void *ctx);   /* hidden DEV/ commands */
void os_clear_lockout(void);
enum { SET_PERS, SET_SYS, SET_NET, SET_SEC, SET_PRIV, SET_ACC, SET_UPD, SET_AI, SET_DEV };

/* ----------------------------------------------- storage: disks, AurouraFS */
typedef struct { u32 fb, pitch, w, h, bpp, flags, drive, e820n; } BootInfo;
typedef struct { u32 base_lo, base_hi, len_lo, len_hi, type, ext; } E820Ent;
#define BI_CD 2
const BootInfo *hal_bootinfo(void);
const E820Ent *hal_e820(void);
typedef struct { char model[41]; u32 sectors; int chan, drv; } DiskInfo;
void hal_disk_init(void);
int  hal_disk_count(void);
const DiskInfo *hal_disk(int i);
int  hal_disk_read(int i, u32 lba, int n, void *buf);
int  hal_disk_write(int i, u32 lba, int n, const void *buf);
const u8 *sys_stage1(void);                /* pristine 512-byte boot sector */
const u8 *sys_stage2(void);                /* pristine 2048-byte stage 2 */
const u8 *sys_kernel(int *len);            /* pristine kernel image */

#define AFS_MIN_SECTORS 131072             /* 64 MiB is the smallest disk Setup accepts */
extern int afs_installed, afs_disk;
int  afs_mount(void);                      /* find an installed disk, load fs + settings */
void afs_flush(void);                      /* write changed files and settings */
typedef struct { int disk, step, steps, pct, done, err, repair; char msg[72]; } InstallState;
void afs_destroy_boot(void);                 /* zero the kernel in the boot area (deleting it is catastrophic) */
void afs_repair_begin(InstallState *s, int disk);
void afs_update_begin(InstallState *s, int disk);   /* like repair, and refreshes the recorded version */   /* rewrite boot area only; files untouched */
void afs_install_begin(InstallState *s, int disk);
void afs_install_step(InstallState *s);    /* does one slice of work; call until done/err */
u32  khash(const char *s);

/* ----------------------------------------------------- settings & theme */
typedef struct {
    int dark, accent, wall, transp, centered, rounded, h24, meter, tz;
    char user[24];
    u32 passhash;            /* FNV-1a of the password; 0 = no password */
    char computer[24];
    char profile[28];        /* folder name under /Users (current session) */
    int uac;                 /* 1 = always ask before administrator actions, 0 = never ask (admins only) */
    int anim;                /* window and menu animations */
    int devmode;             /* developer mode: unlocks advanced tools (SYSTEM access) */
    int badboots;            /* consecutive boots with reserved (cursed) files present */
    char upd_host[40];       /* update relay "host[:port]" (plain HTTP in front of api.github.com) */
    char upd_repo[64];       /* GitHub "owner/repo" whose latest release is the update source */
    char ai_host[40];        /* Lumi AI relay "host[:port]" (plain HTTP in front of an AI provider) */
    int ai_on;               /* use the AI relay for questions the on-device engine does not understand */
    int mouse_speed;         /* 0..4, 2 = normal */
    int nat_scroll;          /* reverse the mouse wheel */
    int clock_secs;          /* show seconds on the taskbar clock */
    int dm_enrolled;         /* enrolled in the Device Management Program (.adm policy files) */
    int autolock;            /* minutes of inactivity before the screen locks (0 = never) */
    int firewall;            /* 1 = drop unsolicited network traffic */
} Config;
extern Config CFG;

typedef struct {
    u32 window, side, title, title_off, text, dim, faint, border, field, hover,
        press, card, accent, accent_hi, on_accent, tint, danger, ok;
    int tint_a;
} Theme;
extern Theme TH;
#define ACCENT_COUNT 6
extern const char *const ACCENT_NAMES[ACCENT_COUNT];
extern const u32 ACCENT_COLORS[ACCENT_COUNT];
void theme_apply(void);
void wall_set(int style);

/* --------------------------------------------------------------- widgets */
extern int MX, MY, MB;
extern u32 NOW;
extern int CURSOR_HINT;
void request_redraw(void);
int  ui_hot(int x, int y, int w, int h);
void ui_button(int x, int y, int w, int h, const char *label, int kind, int glyph);
void ui_icon_button(int x, int y, int w, int h, int glyph, int enabled);
void ui_switch(int x, int y, int on);
void ui_scrollbar(int x, int y, int h, int total, int visible, int pos);
extern u32 ANIM_DT;                                  /* ms since the previous frame (set by the shell) */
int  hover_lv(int x, int y, int w, int h, int salt, int target);    /* smoothed 0..255 hover/toggle level */
void fade_begin(int x, int y, int w, int h);          /* snapshot a region ... */
void fade_end(int alpha);                            /* ... and blend what was drawn since over it */
static inline int ease_out(u32 t0, u32 dur)           /* 0..256, cubic ease-out; 256 when done or animations are off */
{
    if (!CFG.anim) return 256;
    u32 d = NOW - t0;
    if (d >= dur) return 256;
    int x = (int)(d * 256 / dur), inv = 256 - x;
    return 256 - ((inv * inv * inv) >> 16);
}
void tb_target(int app, int *x, int *y);
int  ui_blink(void);

typedef struct { char b[96]; int len, cur, max, pw, fresh, sel_on, sel_a; } TI;
void        clip_set(const char *s, int n);          /* system clipboard (text) */
const char *clip_text(int *n);
void ti_init(TI *t, int max);
void ti_set(TI *t, const char *s);
int  ti_key(TI *t, const Event *e);           /* 0 ignored, 1 edited, 2 enter, 3 esc */
void ti_draw(TI *t, int x, int y, int w, int h, int focus, const char *placeholder);
void ti_click(TI *t, int x, int w, int mx);

typedef struct { const char *label; int id; int enabled; int glyph; } MenuItem;
void menu_open(int x, int y, const MenuItem *items, int n,
               void (*cb)(int id, void *ctx), void *ctx);
void menu_close(void);
int  menu_is_open(void);
void menu_draw(void);
int  menu_event(const Event *e);

/* ---------------------------------------------------- windows and apps */
#define MAXWIN   16
#define TITLE_H  34
#define TASK_H   48
typedef struct Window Window;
typedef struct App {
    const char *name;
    int icon, dw, dh, minw, minh;
    int ssize;
    void (*init)(Window *);
    void (*draw)(Window *, int x, int y, int w, int h);
    void (*event)(Window *, const Event *, int x, int y, int w, int h);
    int  (*tick)(Window *);
    int  blink;
} App;
struct Window {
    int used, id;
    const App *app;
    char title[72];
    int x, y, w, h;
    int minimized, maximized, snapped;
    int rx, ry, rw, rh, has_restore;
    void *st;
    u32 opened;
    int closing, akind;          /* window animation: ANIM_* */
    u32 at0;
    int fx, fy, fw, fh;          /* animation start rectangle */
};
enum { ANIM_NONE, ANIM_OPEN, ANIM_CLOSE, ANIM_MIN, ANIM_RESTORE, ANIM_RECT };
enum { APP_FILES, APP_NOTES, APP_TERM, APP_SETTINGS, APP_LUMI, APP_STORE, APP_CALC, APP_PAINT, APP_MONITOR, APP_SNAKE, APP_CLOCK, APP_CALENDAR, APP_2048, APP_TASKS, APP_MINES, APP_TTT, APP_POMO, APP_CONV, APP_COUNT };
extern const App *const APPS[APP_COUNT];
extern Window wins[MAXWIN];
extern Window *zorder[MAXWIN];
extern int nz;
enum { SNAP_LEFT = 1, SNAP_RIGHT, SNAP_MAX, SNAP_RESTORE };
enum { RZ_L = 1, RZ_R = 2, RZ_T = 4, RZ_B = 8 };
enum { H_NONE, H_CLIENT, H_TITLE, H_MIN, H_MAX, H_CLOSE, H_RESIZE };
typedef struct { Window *w; int part; int rz; } Hit;

Window *wm_open(int app);
void    wm_close(Window *w);
void    wm_focus(Window *w);
Window *wm_top(void);
Window *wm_find_app(int app);
void    wm_set_title(Window *w, const char *s);
void    wm_toggle_min(Window *w);
void    wm_snap(Window *w, int mode);
void    wm_content(Window *w, int *x, int *y, int *cw, int *ch);
Hit     wm_hit(int x, int y);
void    wm_draw_all(void);
void    wm_minimize_all(void);
void    wm_cycle(void);
int     wm_tick(void);
void    wm_close_all(void);
void    wm_minimize(Window *w);
void    wm_set_rect(Window *w, int x, int y, int ww, int hh);

/* app helpers used across apps */
void notes_open_node(int node);
void notes_open_text(const char *title, const char *text);
void files_open_dir(int dir);
void settings_open_page(int page);
int  lumi_respond(const char *in, char *out, int cap);
void lumi_global_tick(void);
extern char lumi_sug[3][32];
void lumi_ask(const char *q);
int  eval_math(const char *s, char *out, int cap);

/* shell hooks implemented in shell.c */
void os_lock(void);
void os_power(int restart);
void os_open_app(int app);
int  os_app_installed(int app);
void os_start_toggle(void);
int  os_uptime_s(void);
void os_boot_desktop(void);
void os_fmt_time(char *out, int cap, const DateTime *dt, int secs);
void os_local_time(DateTime *dt);

/* Setup wizard (System/Shell/setup.c) */
void setup_start(int from_installer_media);
int  setup_active(void);
void os_resume_desktop(void);
void os_start_installed(void);
void os_enter_setup(int media);
int  hal_ram_mb(void);
void setup_draw(void);
void setup_event(const Event *e);
int  setup_tick(void);
void term_run(Window *w, const char *line);
Window *term_open_system(void);
const char *term_unlock_code(void);       /* test hook: the pending psexec code of the top terminal */
int  os_mode_id(void);                    /* test hook */

/* ---- network (System/Drivers/net.c, e1000.c) ---- */
typedef struct { int present, up; u8 mac[6]; u32 ip, mask, gw, dns; char name[40]; u32 rx, tx; } NetInfo;
const NetInfo *net_info(void);
void net_init(void);
void net_poll(void);
int  net_dns(const char *name, u32 *ip);
int  net_ping(u32 ip, int *ms);
int  net_http_get(const char *host, u16 port, const char *path, char *out, int cap);   /* body only; see http_info() */
typedef void (*HttpSink)(void *ctx, const u8 *data, int n);
typedef struct { int status, clen, got; char loc[200]; int rl_rem; u32 rl_reset; } HttpInfo;
int  http_busy(void);
int  http_start(const char *host, u16 port, const char *path, const char *extra, HttpSink sink, void *ctx);
int  http_poll(void);
void http_abort(void);
const HttpInfo *http_info(void);
void net_dhcp_renew(void);
const char *ip_str(u32 ip, char *buf);
const char *lumi_last_reply(void);                      /* test hook */
int  hal_nic_present(void);
void hal_nic_mac(u8 *mac);
int  hal_nic_send(const void *frame, int len);
int  hal_nic_recv(void *buf, int cap);
const char *hal_nic_name(void);

void os_init(void);
void os_step(void);
