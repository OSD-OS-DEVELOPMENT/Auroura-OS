/* Aurora OS - host simulator
 *
 * Links the *same* UI/WM/app code as the kernel against a fake HAL, runs a
 * scripted session (mouse, keyboard, time) and dumps screenshots as PPM.
 * This is how the GUI is regression-tested without booting QEMU.
 *
 * script commands:
 *   wait MS | move X Y | down [B] | up [B] | click X Y [B] | dblclick X Y
 *   key [mod+]NAME | type TEXT | wheel X Y N | shot FILE.ppm
 */
#include "aurora.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u32 vt;
static Event q[512];
static int qh, qt;
static FbInfo fbi;
static u32 *screen;

u32 hal_ms(void) { return vt; }
void hal_wait(void) { vt += 10; }
void hal_sleep_ms(int ms) { vt += (u32)ms; }
int hal_poll(Event *e)
{
    if (qh == qt) return 0;
    *e = q[qh++ % 512];
    return 1;
}
void hal_time(DateTime *d)
{
    d->year = 2026; d->month = 11; d->day = 26;
    int s = 14 * 3600 + 7 * 60 + 30 + (int)(vt / 1000);
    d->hour = s / 3600 % 24; d->min = s / 60 % 60; d->sec = s % 60; d->wday = 0;
}
void hal_reboot(void) { fprintf(stderr, "[sim] reboot\n"); }
void hal_shutdown(void) { fprintf(stderr, "[sim] shutdown\n"); }
int hal_cpu_pct(void) { return 3; }
void hal_fbinfo(FbInfo *f) { *f = fbi; }

/* ---- fake firmware / storage so Setup and AuroraFS can be tested on the host ---- */
static BootInfo bi;
static E820Ent e8;
static FILE *dfile;
static DiskInfo dinfo;
static u8 fake_stage1[512], fake_stage2[2048], fake_kernel[70000];
const BootInfo *hal_bootinfo(void) { return &bi; }
const E820Ent *hal_e820(void) { return &e8; }
int hal_ram_mb(void) { return 256; }
void hal_disk_init(void) { }
int hal_disk_count(void) { return dfile ? 1 : 0; }
const DiskInfo *hal_disk(int i) { return (i == 0 && dfile) ? &dinfo : 0; }
int hal_disk_read(int i, u32 lba, int n, void *buf)
{
    if (i || !dfile || lba + (u32)n > dinfo.sectors) return -1;
    fseek(dfile, (long)lba * 512, SEEK_SET);
    return fread(buf, 512, (size_t)n, dfile) == (size_t)n ? 0 : -1;
}
int hal_disk_write(int i, u32 lba, int n, const void *buf)
{
    if (i || !dfile || lba + (u32)n > dinfo.sectors) return -1;
    fseek(dfile, (long)lba * 512, SEEK_SET);
    return fwrite(buf, 512, (size_t)n, dfile) == (size_t)n ? 0 : -1;
}
void hal_serial_puts(const char *s) { (void)s; }
const u8 *sys_stage1(void) { return fake_stage1; }
const u8 *sys_stage2(void) { return fake_stage2; }
const u8 *sys_kernel(int *len) { if (len) *len = (int)sizeof fake_kernel; return fake_kernel; }


/* ---------------------------------------------------------------- fake network */
static u8 nq[32][1600];
static int nql[32], nh, nt;
static const u8 GWM[6] = { 0x52, 0x55, 0x0a, 0x00, 0x02, 0x02 };
static const u8 MYM[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
#define W16(p, v) do { (p)[0] = (u8)((v) >> 8); (p)[1] = (u8)(v); } while (0)
#define W32(p, v) do { (p)[0] = (u8)((v) >> 24); (p)[1] = (u8)((v) >> 16); (p)[2] = (u8)((v) >> 8); (p)[3] = (u8)(v); } while (0)
#define R16(p) ((u16)((p)[0] << 8 | (p)[1]))
#define R32(p) ((u32)(p)[0] << 24 | (u32)(p)[1] << 16 | (u32)(p)[2] << 8 | (p)[3])
const char *WEB_BODY = "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n<html><body>Hello from the simulated Aurora web server</body></html>";

static void qpush(const u8 *f, int n) { if (nt - nh < 32) { memcpy(nq[nt & 31], f, (size_t)n); nql[nt & 31] = n; nt++; } }

static int build_ip(u8 *f, const u8 *dmac, u32 src, u32 dst, u8 proto, const u8 *pl, int plen)
{
    memcpy(f, dmac, 6); memcpy(f + 6, GWM, 6); W16(f + 12, 0x0800);
    u8 *ip = f + 14;
    ip[0] = 0x45; ip[1] = 0; W16(ip + 2, 20 + plen); W16(ip + 4, 1); W16(ip + 6, 0); ip[8] = 64; ip[9] = proto; W16(ip + 10, 0);
    W32(ip + 12, src); W32(ip + 16, dst);
    memcpy(ip + 20, pl, (size_t)plen);
    return 34 + plen;
}

static void tcp_reply(const u8 *cmac, u32 srv, u32 cli, u16 sport, u16 dport, u32 seq, u32 ack, u8 fl, const char *data, int dl)
{
    u8 seg[1500], fr[1600];
    memset(seg, 0, 20);
    W16(seg, sport); W16(seg + 2, dport); W32(seg + 4, seq); W32(seg + 8, ack); seg[12] = 0x50; seg[13] = fl; W16(seg + 14, 8192);
    if (dl) memcpy(seg + 20, data, (size_t)dl);
    int n = build_ip(fr, cmac, srv, cli, 6, seg, 20 + dl);
    qpush(fr, n);
}

int hal_nic_present(void) { return 1; }
void hal_nic_mac(u8 *m) { memcpy(m, MYM, 6); }
const char *hal_nic_name(void) { return "Simulated Intel PRO/1000 (e1000)"; }
int hal_nic_recv(void *b, int cap)
{
    if (nh == nt) return 0;
    int n = nql[nh & 31] < cap ? nql[nh & 31] : cap;
    memcpy(b, nq[nh & 31], (size_t)n);
    nh++;
    return n;
}

int hal_nic_send(const void *frame, int len)
{
    const u8 *f = frame;
    u8 out[1600];
    if (R16(f + 12) == 0x0806 && R16(f + 20) == 1) {                      /* ARP request: the gateway answers for everyone */
        memcpy(out, f + 6, 6); memcpy(out + 6, GWM, 6); W16(out + 12, 0x0806);
        u8 *a = out + 14;
        W16(a, 1); W16(a + 2, 0x0800); a[4] = 6; a[5] = 4; W16(a + 6, 2);
        memcpy(a + 8, GWM, 6); memcpy(a + 14, f + 38, 4); memcpy(a + 18, f + 22, 6); memcpy(a + 24, f + 28, 4);
        qpush(out, 42);
        return 0;
    }
    if (R16(f + 12) != 0x0800) return 0;
    const u8 *ip = f + 14, *l4 = ip + 20;
    u32 src = R32(ip + 12), dst = R32(ip + 16);
    u8 proto = ip[9];
    if (proto == 17 && R16(l4 + 2) == 67) {                                /* DHCP */
        const u8 *d = l4 + 8;
        int type = 0;
        for (int o = 240; d[o] != 255 && o < 300;) { if (d[o] == 53) type = d[o + 2]; o += 2 + d[o + 1]; }
        u8 p[320];
        memset(p, 0, sizeof p);
        p[0] = 2; p[1] = 1; p[2] = 6; memcpy(p + 4, d + 4, 4); W32(p + 16, 0x0A00020Fu); memcpy(p + 28, d + 28, 6);
        p[236] = 99; p[237] = 130; p[238] = 83; p[239] = 99;
        int o = 240;
        p[o++] = 53; p[o++] = 1; p[o++] = type == 1 ? 2 : 5;
        p[o++] = 54; p[o++] = 4; W32(p + o, 0x0A000202u); o += 4;
        p[o++] = 1; p[o++] = 4; W32(p + o, 0xFFFFFF00u); o += 4;
        p[o++] = 3; p[o++] = 4; W32(p + o, 0x0A000202u); o += 4;
        p[o++] = 6; p[o++] = 4; W32(p + o, 0x0A000203u); o += 4;
        p[o++] = 255;
        u8 udp[400];
        W16(udp, 67); W16(udp + 2, 68); W16(udp + 4, 8 + 300); W16(udp + 6, 0); memcpy(udp + 8, p, 300);
        qpush(out, build_ip(out, MYM, 0x0A000202u, 0xFFFFFFFFu, 17, udp, 308));
    } else if (proto == 17 && R16(l4 + 2) == 53) {                         /* DNS: every name is 93.184.216.34 */
        const u8 *q = l4 + 8;
        int ql = R16(l4 + 4) - 8;
        u8 udp[600];
        W16(udp, 53); udp[2] = l4[0]; udp[3] = l4[1]; (void)q;
        W16(udp, 53); W16(udp + 2, R16(l4)); W16(udp + 4, 8 + ql + 16); W16(udp + 6, 0);
        memcpy(udp + 8, l4 + 8, (size_t)ql);
        W16(udp + 10, 0x8180); W16(udp + 14, 1);
        u8 *an = udp + 8 + ql;
        an[0] = 0xC0; an[1] = 12; W16(an + 2, 1); W16(an + 4, 1); W32(an + 6, 60); W16(an + 10, 4); W32(an + 12, 0x5DB8D822u);
        qpush(out, build_ip(out, MYM, dst, src, 17, udp, 8 + ql + 16));
    } else if (proto == 1 && l4[0] == 8) {                                  /* ping */
        u8 ic[200];
        int n = R16(ip + 2) - 20;
        memcpy(ic, l4, (size_t)n);
        ic[0] = 0;
        qpush(out, build_ip(out, MYM, dst, src, 1, ic, n));
    } else if (proto == 6 && dst == 0x5DB8D822u && R16(l4 + 2) == 80) {     /* the web server */
        u16 sp = R16(l4), dp = R16(l4 + 2);
        u32 seq = R32(l4 + 4);
        u8 fl = l4[13];
        int hl = (l4[12] >> 4) * 4, dl = R16(ip + 2) - 20 - hl;
        if (fl & 2) tcp_reply(MYM, dst, src, dp, sp, 1000, seq + 1, 0x12, 0, 0);
        else if (dl > 0) {
            int bl = (int)strlen(WEB_BODY);
            tcp_reply(MYM, dst, src, dp, sp, 1001, seq + (u32)dl, 0x18, WEB_BODY, bl);
            tcp_reply(MYM, dst, src, dp, sp, 1001 + (u32)bl, seq + (u32)dl, 0x11, 0, 0);
        }
    }
    return 0;
}

static void push(int type, int a, int b, int c)
{
    q[qt++ % 512] = (Event){ type, a, b, c };
}

static int mx, my;
static void step(int n)
{
    for (int i = 0; i < n; i++) { vt += 20; os_step(); }
}

static void shot(const char *file)
{
    step(2);
    FILE *f = fopen(file, "wb");
    if (!f) { perror(file); return; }
    fprintf(f, "P6\n%d %d\n255\n", fbi.w, fbi.h);
    for (int i = 0; i < fbi.w * fbi.h; i++) {
        u32 p = screen[i];
        fputc((int)(p >> 16) & 255, f); fputc((int)(p >> 8) & 255, f); fputc((int)p & 255, f);
    }
    fclose(f);
}


static int keycode(const char *n)
{
    static const struct { const char *n; int k; } T[] = {
        { "enter", K_ENTER }, { "esc", K_ESC }, { "tab", K_TAB }, { "bs", K_BACKSPACE }, { "del", K_DELETE },
        { "up", K_UP }, { "down", K_DOWN }, { "left", K_LEFT }, { "right", K_RIGHT }, { "home", K_HOME },
        { "end", K_END }, { "win", K_WIN }, { "f2", K_F2 }, { "f4", K_F4 }, { "space", ' ' }, { "pgup", K_PGUP }, { "pgdn", K_PGDN }
    };
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) if (!strcmp(n, T[i].n)) return T[i].k;
    return (unsigned char)n[0];
}

static void do_key(const char *spec)
{
    char buf[64];
    strncpy(buf, spec, 63); buf[63] = 0;
    int mods = 0;
    char *p = buf;
    for (;;) {
        char *plus = strchr(p, '+');
        if (!plus || !plus[1]) break;
        *plus = 0;
        if (!strcmp(p, "alt")) mods |= MOD_ALT;
        else if (!strcmp(p, "ctrl")) mods |= MOD_CTRL;
        else if (!strcmp(p, "shift")) mods |= MOD_SHIFT;
        else if (!strcmp(p, "win")) mods |= MOD_WIN;
        p = plus + 1;
    }
    push(EV_KEY, keycode(p), mods, 0);
    step(1);
}

static void move_to(int x, int y)
{
    int sx = mx, sy = my;
    for (int i = 1; i <= 6; i++) { push(EV_MOVE, sx + (x - sx) * i / 6, sy + (y - sy) * i / 6, 0); step(1); }
    mx = x; my = y;
}

static void fuzz(int n, unsigned seed)
{
    static const int specials[] = { K_ENTER, K_ESC, K_TAB, K_BACKSPACE, K_DELETE, K_UP, K_DOWN, K_LEFT, K_RIGHT,
                                    K_HOME, K_END, K_PGUP, K_PGDN, K_F2, K_F4, K_WIN };
    srand(seed);
    for (int i = 0; i < n; i++) {
        int r = rand() % 100;
        int x = rand() % 1024, y = rand() % 768;
        if (r < 30) { move_to(x, y); }
        else if (r < 55) { move_to(x, y); push(EV_DOWN, x, y, 1); step(1); push(EV_UP, x, y, 1); step(1); }
        else if (r < 62) { move_to(x, y); push(EV_DOWN, x, y, 2); step(1); push(EV_UP, x, y, 2); step(1); }
        else if (r < 70) { int x2 = rand() % 1024, y2 = rand() % 768; move_to(x, y); push(EV_DOWN, x, y, 1); step(1); move_to(x2, y2); push(EV_UP, x2, y2, 1); step(1); }
        else if (r < 80) { push(EV_WHEEL, mx, my, (rand() % 7) - 3); step(1); }
        else if (r < 92) { push(EV_KEY, 32 + rand() % 95, 0, 0); step(1); }
        else { int m = (rand() % 4 == 0) ? MOD_ALT : (rand() % 4 == 0) ? MOD_CTRL : 0; push(EV_KEY, specials[rand() % 16], m, 0); step(1); }
        if (rand() % 40 == 0) { vt += 700; step(1); }
    }
}


static int expect_fail;
static void fail(const char *what, const char *arg)
{
    fprintf(stderr, "[sim] EXPECTATION FAILED: %s %s\n", what, arg);
    expect_fail = 1;
}

static int has_app(const char *name)
{
    for (int i = 0; i < nz; i++) if (!zorder[i]->closing && !strcmp(zorder[i]->app->name, name)) return 1;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: sim script.txt [cd|hdd] [disk.img]\n"); return 1; }
    nh = nt = 0;
    for (int i = 0; i < 512; i++) fake_stage1[i] = (u8)(i * 7);
    memcpy(fake_stage1, "SIMBOOT1", 8);
    for (int i = 0; i < 2048; i++) fake_stage2[i] = (u8)(i * 3);
    for (int i = 0; i < (int)sizeof fake_kernel; i++) fake_kernel[i] = (u8)(i * 11 + (i >> 8));
    bi.flags = (argc > 2 && !strcmp(argv[2], "cd")) ? BI_CD : 0;
    if (argc > 3) {
        dfile = fopen(argv[3], "r+b");
        if (!dfile) { dfile = fopen(argv[3], "w+b"); if (dfile) { fseek(dfile, 128L * 1024 * 1024 - 1, SEEK_SET); fputc(0, dfile); } }
        strcpy(dinfo.model, "SIM VIRTUAL DISK");
        dinfo.sectors = 262144;
    }
    size_t heap = 96u << 20;
    kheap_init(malloc(heap), heap);
    fbi.w = 1024; fbi.h = 768; fbi.bpp = 32; fbi.pitch = 1024 * 4;
    screen = calloc((size_t)fbi.w * fbi.h, 4);
    fbi.fb = screen;
    vt = 5000;
    os_init();
    FILE *f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 1; }
    char line[512];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        char a[200] = "";
        int x = 0, y = 0, b = 1, n = 0;
        if (sscanf(line, "wait %d", &n) == 1) { step(n / 20 + 1); }
        else if (sscanf(line, "move %d %d", &x, &y) >= 2) move_to(x, y);
        else if (!strncmp(line, "dblclick", 8) && sscanf(line, "dblclick %d %d", &x, &y) == 2) {
            move_to(x, y);
            for (int k = 0; k < 2; k++) { push(EV_DOWN, x, y, 1); step(1); push(EV_UP, x, y, 1); step(1); }
        } else if (!strncmp(line, "click", 5) && sscanf(line, "click %d %d %d", &x, &y, &b) >= 2) {
            move_to(x, y);
            push(EV_DOWN, x, y, b); step(1); push(EV_UP, x, y, b); step(1);
        } else if (!strncmp(line, "drag", 4) && sscanf(line, "drag %d %d %d %d", &x, &y, &n, &b) == 4) {
            move_to(x, y);
            push(EV_DOWN, x, y, 1); step(1);
            move_to(n, b);
            push(EV_UP, n, b, 1); step(1);
        } else if (!strncmp(line, "down", 4)) { sscanf(line, "down %d", &b); push(EV_DOWN, mx, my, b); step(1); }
        else if (!strncmp(line, "up", 2)) { sscanf(line, "up %d", &b); push(EV_UP, mx, my, b); step(1); }
        else if (!strncmp(line, "wheel", 5) && sscanf(line, "wheel %d %d %d", &x, &y, &n) == 3) { move_to(x, y); push(EV_WHEEL, x, y, n); step(1); }
        else if (!strncmp(line, "expect_lumi ", 12)) {
            char q[160], want[100];
            char *sep = strstr(line + 12, " => ");
            if (sep) {
                snprintf(q, sizeof q, "%.*s", (int)(sep - (line + 12)), line + 12);
                snprintf(want, sizeof want, "%s", sep + 4);
                char out[300];
                lumi_respond(q, out, sizeof out);
                if (!strstr(out, want)) { fprintf(stderr, "[sim] lumi(\"%s\") = \"%s\"\n", q, out); fail("lumi reply lacks:", want); }
            }
        }
        else if (!strncmp(line, "set_devmode ", 12)) CFG.devmode = atoi(line + 12);
        else if (!strncmp(line, "open_system", 11)) term_open_system();
        else if (!strncmp(line, "type_unlock", 11)) {
            char t[200];
            snprintf(t, sizeof t, "sudo psexec --confirm %s I-ACCEPT-THE-RISK", term_unlock_code());
            for (const char *p = t; *p; p++) { push(EV_KEY, (unsigned char)*p, 0, 0); step(1); }
        }
        else if (!strncmp(line, "expect_title ", 13)) { int f = 0; for (int i = 0; i < nz; i++) if (strstr(zorder[i]->title, line + 13)) f = 1; if (!f) fail("no window titled:", line + 13); }
        else if (!strncmp(line, "expect_bsod", 11)) { if (os_mode_id() != 5) fail("not on the stop screen, mode", ""); }
        else if (!strncmp(line, "expect_recovery", 15)) { if (os_mode_id() != 6) fail("not in Automatic Repair, mode", ""); }
        else if (!strncmp(line, "expect_netup", 12)) { net_poll(); if (!net_info()->up) fail("network not up", ""); }
        else if (!strncmp(line, "expect_dns ", 11)) {
            char nm[100], want[40]; u32 ip = 0; char b[24];
            if (sscanf(line + 11, "%99s %39s", nm, want) == 2) { if (net_dns(nm, &ip) != 0 || strcmp(ip_str(ip, b), want)) fail("dns failed:", line + 11); }
        }
        else if (!strncmp(line, "expect_ping ", 12)) { u32 ip; int ms; if (net_dns(line + 12, &ip) != 0 || net_ping(ip, &ms) != 0) fail("ping failed:", line + 12); }
        else if (!strncmp(line, "expect_http ", 12)) {
            char host[80], path[80], want[100];
            static char buf[4096];
            if (sscanf(line + 12, "%79s %79s %99[^\n]", host, path, want) == 3) { int n = net_http_get(host, 80, path, buf, sizeof buf); if (n <= 0 || !strstr(buf, want)) fail("http failed:", line + 12); }
        }
        else if (!strncmp(line, "expect_app ", 11)) { if (!has_app(line + 11)) fail("app not open:", line + 11); }
        else if (!strncmp(line, "expect_noapp ", 13)) { if (has_app(line + 13)) fail("app should not be open:", line + 13); }
        else if (!strncmp(line, "expect_path ", 12)) { if (fs_resolve(0, line + 12) < 0) fail("path missing:", line + 12); }
        else if (!strncmp(line, "expect_nopath ", 14)) { if (fs_resolve(0, line + 14) >= 0) fail("path should not exist:", line + 14); }
        else if (!strncmp(line, "expect_user ", 12)) { int f = 0; for (int i = 0; i < MAX_ACCT; i++) if (ACCT[i].used && !strcmp(ACCT[i].name, line + 12)) f = 1; if (!f) fail("no such account:", line + 12); }
        else if (!strncmp(line, "expect_admin ", 13)) { if (!acct_is_admin() != !atoi(line + 13)) fail("admin state wrong, wanted", line + 13); }
        else if (!strncmp(line, "expect_file ", 12)) {
            char path[200], sub[200];
            if (sscanf(line + 12, "%199s %199[^\n]", path, sub) == 2) {
                int nd = fs_resolve(0, path);
                if (nd < 0 || !fs_nodes[nd].data || !strstr(fs_nodes[nd].data, sub)) fail("file content missing:", line + 12);
            }
        }
        else if (sscanf(line, "fuzz %d %d", &n, &x) == 2) fuzz(n, (unsigned)x);
        else if (!strncmp(line, "key ", 4)) do_key(line + 4);
        else if (!strncmp(line, "type ", 5)) { for (const char *s = line + 5; *s; s++) push(EV_KEY, (unsigned char)*s, 0, 0), step(1); }
        else if (sscanf(line, "shot %199s", a) == 1) { shot(a); fprintf(stderr, "[sim] wrote %s\n", a); }
        else fprintf(stderr, "[sim] ?? %s\n", line);
    }
    fclose(f);
    if (dfile) fclose(dfile);
    return expect_fail;
}

/* a symbol the kernel build gets from arch.c */
