/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - host simulator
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
static int sim_mx = 512, sim_my = 384, sim_btn;
void input_push(int type, int a, int b, int c) { q[qt++ % 512] = (Event){ type, a, b, c }; }
void input_mouse_move(int dx, int dy, int buttons, int wheel)
{
    sim_mx += dx; sim_my += dy;
    if (sim_mx < 0) sim_mx = 0; if (sim_my < 0) sim_my = 0; if (sim_mx > 1023) sim_mx = 1023; if (sim_my > 767) sim_my = 767;
    if (dx || dy) input_push(EV_MOVE, sim_mx, sim_my, 0);
    for (int bit = 1; bit <= 4; bit <<= 1) {
        if ((buttons & bit) && !(sim_btn & bit)) input_push(EV_DOWN, sim_mx, sim_my, bit);
        if (!(buttons & bit) && (sim_btn & bit)) input_push(EV_UP, sim_mx, sim_my, bit);
    }
    sim_btn = buttons;
    if (wheel) input_push(EV_WHEEL, sim_mx, sim_my, wheel);
}
void input_mouse_abs(int nx, int ny, int buttons) { input_mouse_move((int)((long)nx * 1023 / 32767) - sim_mx, (int)((long)ny * 767 / 32767) - sim_my, buttons, 0); }
/* a small fake PC: host bridge, VGA, Intel NIC, xHCI USB, AHCI SATA, Wi-Fi, Bluetooth */
static const struct { u16 ven, dev; u32 cls; u8 slot; } FAKE_PCI[] = {
    { 0x8086, 0x1237, 0x06000002, 0 }, { 0x80EE, 0xBEEF, 0x03000000, 2 }, { 0x8086, 0x100E, 0x02000002, 3 },
    { 0x8086, 0xA12F, 0x0C033031, 20 }, { 0x8086, 0xA102, 0x01060131, 23 }, { 0x8086, 0x24FD, 0x02800034, 28 }, { 0x8087, 0x0A2B, 0x0D110100, 29 },
};
u32 hal_pci_read(int bus, int dev, int fn, int reg)
{
    for (unsigned i = 0; i < sizeof FAKE_PCI / sizeof FAKE_PCI[0]; i++)
        if (bus == 0 && dev == FAKE_PCI[i].slot && fn == 0) {
            if (reg == 0) return (u32)FAKE_PCI[i].dev << 16 | FAKE_PCI[i].ven;
            if (reg == 8) return FAKE_PCI[i].cls;
            return 0;
        }
    return 0xFFFFFFFFu;
}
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

/* ---- fake firmware / storage so Setup and AurouraFS can be tested on the host ---- */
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
const char *WEB_BODY = "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n<html><body>Hello from the simulated Auroura web server</body></html>";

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


/* ---------------------------------------------------------------- fake GitHub (releases API + asset download) */
static struct { char tag[32], mode[24]; u8 *iso; int isolen; } rel;
static int nic_off;
static struct { u8 *resp; int len, sent, active, fin; u32 cip; u16 cport, sport; } srv;
static u32 sim_epoch(void)
{
    int y = 2026, m = 11, d = 26;
    if (m <= 2) y--;
    int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (u32)(era * 146097 + doe - 719468) * 86400u + 14 * 3600 + 7 * 60 + 30 + vt / 1000;
}

static void srv_pump(int segs)
{
    for (int i = 0; i < segs && srv.active; i++) {
        if (srv.sent < srv.len) {
            int n = srv.len - srv.sent < 1400 ? srv.len - srv.sent : 1400;
            tcp_reply(MYM, 0x5DB8D822u, srv.cip, 80, srv.cport, 1001 + (u32)srv.sent, srv.sport, 0x18, (const char *)srv.resp + srv.sent, n);
            srv.sent += n;
        } else if (!srv.fin) {
            tcp_reply(MYM, 0x5DB8D822u, srv.cip, 80, srv.cport, 1001 + (u32)srv.sent, srv.sport, 0x11, 0, 0);
            srv.fin = 1; srv.active = 0;
        }
    }
}

static char ai_mode[16] = "ok";
static void srv_respond(const char *path, const char *host)
{
    if (strstr(path, "/ask?")) {                                            /* a fake Lumi AI relay */
        char q[240] = "", head[300]; int n = 0;
        const char *p = strstr(path, "q=");
        for (p = p ? p + 2 : ""; *p && *p != '&' && n < 230; p++) {
            if (*p == '+') q[n++] = ' ';
            else if (*p == '%' && p[1] && p[2]) { unsigned v; sscanf(p + 1, "%2x", &v); q[n++] = (char)v; p += 2; }
            else q[n++] = *p;
        }
        q[n] = 0;
        char body[300];
        int status = !strcmp(ai_mode, "err500") ? 502 : !strcmp(ai_mode, "limit") ? 429 : 200;
        int bl = status == 200 ? snprintf(body, sizeof body, "Mock AI answer: %s", q) : snprintf(body, sizeof body, "provider error");
        int hl = snprintf(head, sizeof head, "HTTP/1.0 %d X\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n\r\n", status, bl);
        free(srv.resp);
        srv.resp = malloc((size_t)(hl + bl));
        memcpy(srv.resp, head, (size_t)hl); memcpy(srv.resp + hl, body, (size_t)bl);
        srv.len = hl + bl; srv.sent = 0; srv.fin = 0; srv.active = 1;
        return;
    }
    char hex[65] = "";
    if (rel.iso) { Sha256 h; sha256_init(&h); sha256_update(&h, rel.iso, rel.isolen); sha256_hex(&h, hex); }
    if (!strcmp(rel.mode, "baddigest")) hex[0] = hex[0] == '0' ? '1' : '0';
    static char json[6000], head[400];
    free(srv.resp);
    srv.resp = 0;
    const char *ver = rel.tag[0] == 'v' ? rel.tag + 1 : rel.tag;
    int status = 200, bl = 0;
    const char *ctype = "application/json";
    u8 *body = (u8 *)json;
    char extra[200] = "";
    if (strstr(path, "/releases/latest")) {
        if (!strcmp(rel.mode, "notfound")) { status = 404; bl = snprintf(json, sizeof json, "{\"message\":\"Not Found\"}"); }
        else if (!strcmp(rel.mode, "serverr")) { status = 500; bl = snprintf(json, sizeof json, "{\"message\":\"Server Error\"}"); }
        else if (!strcmp(rel.mode, "ratelimit")) { status = 403; snprintf(extra, sizeof extra, "X-RateLimit-Remaining: 0\r\nX-RateLimit-Reset: %u\r\n", sim_epoch() + 900); bl = snprintf(json, sizeof json, "{\"message\":\"API rate limit exceeded for 1.2.3.4.\"}"); }
        else {
            int hasiso = strcmp(rel.mode, "noiso") != 0;
            int dig = strcmp(rel.mode, "nodigest") != 0;
            int note = !strcmp(rel.mode, "notesdigest");
            bl = snprintf(json, sizeof json,
                "{\"url\":\"https://api.github.com/repos/OSD-OS-DEVELOPMENT/Auroura-Updates/releases/1\",\"id\":1,\"tag_name\":\"%s\",\"name\":\"Auroura %s\",\"draft\":false,\"prerelease\":false,"
                "\"assets\":[%s{\"url\":\"https://api.github.com/x/1\",\"id\":7,\"node_id\":\"A_1\",\"name\":\"auroura-%s.iso\",\"label\":null,"
                "\"uploader\":{\"login\":\"octo\",\"id\":3,\"node_id\":\"U_1\",\"avatar_url\":\"https://avatars/x\",\"type\":\"User\",\"site_admin\":false},"
                "\"content_type\":\"application/x-iso9660-image\",\"state\":\"uploaded\",\"size\":%d,%s\"download_count\":2,\"created_at\":\"2026-11-20T10:00:00Z\","
                "\"browser_download_url\":\"https://github.com/OSD-OS-DEVELOPMENT/Auroura-Updates/releases/download/%s/auroura-%s.iso\"}],"
                "\"body\":\"Release notes\\nAROUCODE: %s%s\\n\"}",
                rel.tag, ver, hasiso ? "" : "", ver, rel.isolen, (dig && hasiso && !note) ? "\"digest\":\"sha256:" : "", rel.tag, ver, "", "");
            if (dig && hasiso && !note) {                                    /* splice the digest in properly */
                char tmp[6000];
                snprintf(tmp, sizeof tmp,
                    "{\"url\":\"https://api.github.com/repos/OSD-OS-DEVELOPMENT/Auroura-Updates/releases/1\",\"id\":1,\"tag_name\":\"%s\",\"name\":\"Auroura %s\",\"draft\":false,\"prerelease\":false,"
                    "\"assets\":[{\"url\":\"https://api.github.com/x/1\",\"id\":7,\"node_id\":\"A_1\",\"name\":\"auroura-%s.iso\",\"label\":null,"
                    "\"uploader\":{\"login\":\"octo\",\"id\":3,\"node_id\":\"U_1\",\"avatar_url\":\"https://avatars/x\",\"type\":\"User\",\"site_admin\":false},"
                    "\"content_type\":\"application/x-iso9660-image\",\"state\":\"uploaded\",\"size\":%d,\"digest\":\"sha256:%s\",\"download_count\":2,\"created_at\":\"2026-11-20T10:00:00Z\","
                    "\"browser_download_url\":\"https://github.com/OSD-OS-DEVELOPMENT/Auroura-Updates/releases/download/%s/auroura-%s.iso\"}],\"body\":\"Release notes\"}",
                    rel.tag, ver, ver, rel.isolen, hex, rel.tag, ver);
                bl = (int)strlen(tmp); memcpy(json, tmp, (size_t)bl + 1);
            } else {
                char tmp[6000];
                snprintf(tmp, sizeof tmp,
                    "{\"id\":1,\"tag_name\":\"%s\",\"name\":\"Auroura %s\",\"draft\":false,\"prerelease\":false,\"assets\":[%s],\"body\":\"Release notes\\n%s\\n\"}",
                    rel.tag, ver,
                    hasiso ? "{\"name\":\"auroura.iso\",\"size\":0,\"browser_download_url\":\"https://github.com/x/y/releases/download/t/auroura.iso\"}" : "",
                    note ? "AROUCODE: sha256=" : "no checksum here");
                bl = (int)strlen(tmp);
                memcpy(json, tmp, (size_t)bl + 1);
                if (hasiso) {                                                /* a real asset object: name, size, url */
                    snprintf(tmp, sizeof tmp,
                        "{\"id\":1,\"tag_name\":\"%s\",\"name\":\"Auroura %s\",\"draft\":false,\"prerelease\":false,\"assets\":[{\"name\":\"auroura-%s.iso\",\"size\":%d,"
                        "\"browser_download_url\":\"https://github.com/OSD-OS-DEVELOPMENT/Auroura-Updates/releases/download/%s/auroura-%s.iso\"}],\"body\":\"Release notes\\n%s%s\\n\"}",
                        rel.tag, ver, ver, rel.isolen, rel.tag, ver, note ? "AROUCODE: sha256=" : "no checksum here", note ? hex : "");
                    bl = (int)strlen(tmp);
                    memcpy(json, tmp, (size_t)bl + 1);
                }
            }
        }
    } else if (strstr(path, "/releases/download/")) {                       /* like GitHub: 302 to the object store */
        status = 302; bl = 0;
        snprintf(extra, sizeof extra, "Location: https://objects.githubusercontent.com/dl/auroura-%s.iso\r\n", ver);
    } else if (strstr(path, "/dl/auroura-") && rel.iso) {
        body = rel.iso; bl = rel.isolen; ctype = "application/octet-stream";
    } else { status = 404; bl = snprintf(json, sizeof json, "{\"message\":\"Not Found\"}"); }
    int hl = snprintf(head, sizeof head, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %d\r\n%sConnection: close\r\n\r\n", status,
                      status == 200 ? "OK" : status == 302 ? "Found" : "Error", ctype, bl, extra);
    (void)host;
    srv.resp = malloc((size_t)(hl + bl));
    memcpy(srv.resp, head, (size_t)hl);
    memcpy(srv.resp + hl, body, (size_t)bl);
    srv.len = hl + bl; srv.sent = 0; srv.fin = 0; srv.active = 1;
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
    if (nic_off) return 0;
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
        srv.cip = src; srv.cport = sp; srv.sport = (u16)(seq + (u32)dl);
        if (fl & 2) tcp_reply(MYM, dst, src, dp, sp, 1000, seq + 1, 0x12, 0, 0);
        else if (dl > 0) {
            char path[300] = "/", host[80] = "";
            const char *rq = (const char *)l4 + hl;
            if (!strncmp(rq, "GET ", 4)) { int i = 0; while (rq[4 + i] && rq[4 + i] != ' ' && i < 299) { path[i] = rq[4 + i]; i++; } path[i] = 0; }
            const char *hh = strstr(rq, "Host: ");
            if (hh) { int i = 0; while (hh[6 + i] && hh[6 + i] != '\r' && i < 79) { host[i] = hh[6 + i]; i++; } host[i] = 0; }
            if ((rel.tag[0] && (strstr(path, "/repos/") || strstr(path, "/releases/download/") || strstr(path, "/dl/"))) || strstr(path, "/ask?")) {
                srv_respond(path, host);
                srv_pump(2);
            } else {
                int bl = (int)strlen(WEB_BODY);
                tcp_reply(MYM, dst, src, dp, sp, 1001, seq + (u32)dl, 0x18, WEB_BODY, bl);
                tcp_reply(MYM, dst, src, dp, sp, 1001 + (u32)bl, seq + (u32)dl, 0x11, 0, 0);
            }
        } else if ((fl & 0x10) && srv.active && !(fl & 1)) srv_pump(1);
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

static int shot_nostep;
static void shot(const char *file)
{
    if (!shot_nostep) step(2);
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
    fbi.w = getenv("SIM_W") ? atoi(getenv("SIM_W")) : 1024; fbi.h = getenv("SIM_H") ? atoi(getenv("SIM_H")) : 768;   /* SIM_W/SIM_H: try other screens */
    fbi.bpp = 32; fbi.pitch = fbi.w * 4;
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
        } else if (!strncmp(line, "down", 4) && (line[4] == 0 || line[4] == ' ')) { sscanf(line, "down %d", &b); push(EV_DOWN, mx, my, b); step(1); }
        else if (line[0] == 'u' && line[1] == 'p' && (line[2] == 0 || line[2] == ' ')) { sscanf(line, "up %d", &b); push(EV_UP, mx, my, b); step(1); }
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
        else if (!strncmp(line, "expect_nobsod", 13)) { if (os_mode_id() == 5) fail("unexpected stop screen", ""); }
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
        else if (!strncmp(line, "nic_down ", 9)) nic_off = atoi(line + 9);
        else if (!strncmp(line, "set_relay", 9)) { snprintf(CFG.upd_host, sizeof CFG.upd_host, "%s", line[9] ? line + 10 : ""); }
        else if (!strncmp(line, "fake_release ", 13)) {
            char tag[32], mode[24], file[200];
            if (sscanf(line + 13, "%31s %23s %199s", tag, mode, file) == 3) {
                snprintf(rel.tag, sizeof rel.tag, "%s", tag); snprintf(rel.mode, sizeof rel.mode, "%s", mode);
                free(rel.iso); rel.iso = 0; rel.isolen = 0;
                FILE *fi = fopen(file, "rb");
                if (fi) { fseek(fi, 0, SEEK_END); rel.isolen = (int)ftell(fi); fseek(fi, 0, SEEK_SET); rel.iso = malloc((size_t)rel.isolen); if (fread(rel.iso, 1, (size_t)rel.isolen, fi) != (size_t)rel.isolen) fail("fixture unreadable", file); fclose(fi); }
                else fail("fixture missing", file);
            }
        }
        else if (!strncmp(line, "set_ai", 6)) { snprintf(CFG.ai_host, sizeof CFG.ai_host, "%s", line[6] ? line + 7 : ""); CFG.ai_on = CFG.ai_host[0] != 0; }
        else if (!strncmp(line, "fake_ai ", 8)) snprintf(ai_mode, sizeof ai_mode, "%s", line + 8);
        else if (!strncmp(line, "lumi_say ", 9)) lumi_ask(line + 9);
        else if (!strncmp(line, "expect_lumi_last ", 17)) { if (!strstr(lumi_last_reply(), line + 17)) { fprintf(stderr, "[sim] Lumi said: %s\n", lumi_last_reply()); fail("Lumi's last reply lacks:", line + 17); } }
        else if (!strncmp(line, "upd_check", 9)) { upd_check(); step(1); }
        else if (!strncmp(line, "upd_download", 12)) { upd_download(); step(1); }
        else if (!strncmp(line, "upd_delete", 10)) { upd_delete(); step(1); }
        else if (!strncmp(line, "upd_wait", 8)) { for (int i = 0; i < 4000; i++) { step(1); int st = upd_state()->state; if (st != U_CHECKING && st != U_DOWNLOADING && st != U_VERIFYING) break; } }
        else if (!strncmp(line, "expect_upd ", 11)) {
            static const char *N[] = { "idle", "checking", "uptodate", "available", "downloading", "verifying", "ready", "error" };
            int st = upd_state()->state;
            if (strcmp(line + 11, N[st])) { fprintf(stderr, "[sim] update state is %s: %s\n", N[st], upd_state()->msg); fail("update state, wanted", line + 11); }
        }
        else if (!strncmp(line, "expect_updmsg ", 14)) { if (!strstr(upd_state()->msg, line + 14)) { fprintf(stderr, "[sim] update message: %s\n", upd_state()->msg); fail("update message lacks:", line + 14); } }
        else if (!strncmp(line, "expect_check ", 13)) { int f = 0; for (int i = 0; i < upd_state()->nchecks; i++) if (strstr(upd_state()->check[i], line + 13)) f = 1; if (!f) fail("AROUCODE check missing:", line + 13); }
        else if (!strncmp(line, "expect_vercmp ", 14)) { char a[30], b[30]; int sg; if (sscanf(line + 14, "%29s %29s %d", a, b, &sg) == 3 && upd_vercmp(a, b) != sg) fail("version compare wrong:", line + 14); }
        else if (!strncmp(line, "set_installed_version ", 22)) {
            int n = fs_resolve(0, "/System/version.txt");
            char t[80]; snprintf(t, sizeof t, "Auroura OS %s\nChannel: preview\n", line + 22);
            int was = fs_trusted; fs_trusted = 1; if (n > 0) fs_write(n, t, (int)strlen(t)); fs_trusted = was; afs_flush();
        }
        else if (!strncmp(line, "hid_attach ", 11)) {
            static const u8 KBD[] = { 0x05,0x01,0x09,0x06,0xA1,0x01,0x05,0x07,0x19,0xE0,0x29,0xE7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,0x95,0x01,0x75,0x08,0x81,0x01,0x95,0x05,0x75,0x01,0x05,0x08,0x19,0x01,0x29,0x05,0x91,0x02,0x95,0x01,0x75,0x03,0x91,0x01,0x95,0x06,0x75,0x08,0x15,0x00,0x25,0x65,0x05,0x07,0x19,0x00,0x29,0x65,0x81,0x00,0xC0 };
            static const u8 MOUSE[] = { 0x05,0x01,0x09,0x02,0xA1,0x01,0x09,0x01,0xA1,0x00,0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,0x95,0x03,0x75,0x01,0x81,0x02,0x95,0x01,0x75,0x05,0x81,0x01,0x05,0x01,0x09,0x30,0x09,0x31,0x09,0x38,0x15,0x81,0x25,0x7F,0x75,0x08,0x95,0x03,0x81,0x06,0xC0,0xC0 };
            static const u8 TABLET[] = { 0x05,0x01,0x09,0x02,0xA1,0x01,0x09,0x01,0xA1,0x00,0x05,0x09,0x19,0x01,0x29,0x02,0x15,0x00,0x25,0x01,0x95,0x02,0x75,0x01,0x81,0x02,0x95,0x01,0x75,0x06,0x81,0x01,0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x00,0x26,0xFF,0x7F,0x75,0x10,0x95,0x02,0x81,0x02,0xC0,0xC0 };
            /* keyboard with report id 1 + consumer-control report id 2 */
            static const u8 COMBO[] = { 0x05,0x01,0x09,0x06,0xA1,0x01,0x85,0x01,0x05,0x07,0x19,0xE0,0x29,0xE7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,0x95,0x01,0x75,0x08,0x81,0x01,0x95,0x06,0x75,0x08,0x15,0x00,0x25,0x65,0x05,0x07,0x19,0x00,0x29,0x65,0x81,0x00,0xC0,0x05,0x0C,0x09,0x01,0xA1,0x01,0x85,0x02,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x04,0x09,0xE9,0x09,0xEA,0x09,0xE2,0x09,0xB5,0x81,0x02,0x95,0x04,0x81,0x01,0xC0 };
            const char *k = line + 11;
            int id = !strcmp(k, "kbd") ? hid_attach(KBD, sizeof KBD, "USB keyboard") : !strcmp(k, "mouse") ? hid_attach(MOUSE, sizeof MOUSE, "USB mouse")
                   : !strcmp(k, "tablet") ? hid_attach(TABLET, sizeof TABLET, "USB tablet") : !strcmp(k, "combo") ? hid_attach(COMBO, sizeof COMBO, "USB keyboard + media keys") : -1;
            if (id < 0) fail("hid_attach failed for", k);
        }
        else if (!strncmp(line, "hid_report ", 11)) {
            int id; unsigned v; u8 r[64]; int n = 0; const char *p = line + 11; char *end;
            id = (int)strtol(p, &end, 10); p = end;
            while (n < 64 && sscanf(p, " %x%n", &v, &(int){0}) == 1) { r[n++] = (u8)v; while (*p == ' ') p++; while (*p && *p != ' ') p++; }
            hid_report(id, r, n); step(1);
        }
        else if (!strncmp(line, "hid_tick", 8)) { vt += atoi(line + 8 ? line + 8 : "0"); hid_tick(); step(1); }
        else if (!strncmp(line, "expect_hid_count ", 17)) { if (hid_count() != atoi(line + 17)) fail("hid device count differs from", line + 17); }
        else if (!strncmp(line, "expect_mouse ", 13)) { int x, y; if (sscanf(line + 13, "%d %d", &x, &y) == 2 && (abs(sim_mx - x) > 2 || abs(sim_my - y) > 2)) { fprintf(stderr, "[sim] pointer at %d,%d\n", sim_mx, sim_my); fail("pointer position differs from", line + 13); } }
        else if (!strncmp(line, "hid_fuzz ", 9)) {
            unsigned seed = (unsigned)atoi(line + 9);
            for (int round = 0; round < 3000; round++) {
                u8 d[160]; int n = 1 + (int)(rand_r(&seed) % 150);
                for (int i = 0; i < n; i++) d[i] = (u8)rand_r(&seed);
                int id = hid_attach(d, n, "fuzz");
                for (int k = 0; k < 6 && id >= 0; k++) { u8 r[40]; int m = (int)(rand_r(&seed) % 40); for (int i = 0; i < m; i++) r[i] = (u8)rand_r(&seed); hid_report(id, r, m); }
                if (id >= 0) hid_detach(id);
            }
            while (qh != qt) qh++;                                                  /* discard the junk events */
        }
        else if (!strncmp(line, "install_apps", 12)) {                                   /* as if everything was installed from the Store */
            int wa = fs_resolve(0, "/WindowsApps");
            int was = fs_trusted; fs_trusted = 1;
            for (int i = APP_STORE + 1; i < APP_COUNT; i++) if (wa >= 0 && fs_find(wa, APPS[i]->name) < 0) { int d = fs_mkdir(wa, APPS[i]->name); if (d >= 0) { int m = fs_create(d, "manifest.txt"); if (m >= 0) fs_write(m, "name\n", 5); } }
            fs_trusted = was;
        }
        else if (!strncmp(line, "app_selftests", 13)) {
            extern int ms_selftest(void), ttt_selftest(void), pomo_selftest(void), conv_selftest(void);
            int r;
            if ((r = ms_selftest())) { fprintf(stderr, "[sim] minesweeper self-test failed: %d\n", r); exit(1); }
            if ((r = ttt_selftest())) { fprintf(stderr, "[sim] tic-tac-toe self-test failed: %d\n", r); exit(1); }
            if ((r = pomo_selftest())) { fprintf(stderr, "[sim] pomodoro self-test failed: %d\n", r); exit(1); }
            if ((r = conv_selftest())) { fprintf(stderr, "[sim] converter self-test failed: %d\n", r); exit(1); }
        }
        else if (!strncmp(line, "expect_fb_sync", 14)) {              /* the screen must equal the back buffer, except under the pointer */
            step(2);
            int bad = 0, firstx = -1, firsty = -1;
            for (int yy = 0; yy < SH; yy++) for (int xx = 0; xx < SW; xx++) {
                if (abs(xx - MX) < 30 && abs(yy - MY) < 30) continue;
                if ((screen[yy * SW + xx] & 0xFFFFFF) != (BB[yy * SW + xx] & 0xFFFFFF)) { if (!bad) { firstx = xx; firsty = yy; } bad++; }
            }
            if (bad) { fprintf(stderr, "[sim] %d screen pixels differ from the back buffer, first at %d,%d\n", bad, firstx, firsty); fail("screen out of sync", ""); }
        }
        else if (!strncmp(line, "splash_shot ", 12)) { unsigned t; char f[200]; if (sscanf(line + 12, "%u %199s", &t, f) == 2) { fill_rect(0, 0, SW, SH, 0x000000); draw_icon(&IC_LOGO_BIG, SW / 2 - 48, SH / 2 - 100); splash_draw_frame(t); present_full(); shot_nostep = 1; shot(f); shot_nostep = 0; } }
        else if (!strncmp(line, "expect_msgbox ", 14)) { if (!strstr(msgbox_text(), line + 14)) { fprintf(stderr, "[sim] message box: \"%s\"\n", msgbox_text()); fail("message box lacks:", line + 14); } }
        else if (!strncmp(line, "expect_nomsgbox", 15)) { if (msgbox_active()) fail("unexpected message box:", msgbox_text()); }
        else if (!strncmp(line, "expect_dm ", 10)) { if (CFG.dm_enrolled != atoi(line + 10)) fail("device management state differs from", line + 10); }
        else if (!strncmp(line, "expect_clip ", 12)) { int n; const char *cs = clip_text(&n); if (strcmp(cs, line + 12)) { fprintf(stderr, "[sim] clipboard = \"%s\"\n", cs); fail("clipboard differs from", line + 12); } }
        else if (!strncmp(line, "expect_sha ", 11)) {
            char data[200], want[80];
            if (sscanf(line + 11, "%199s %79s", data, want) == 2) {
                Sha256 h; char hex[65];
                sha256_init(&h);
                if (!strcmp(data, "million_a")) { u8 chunk[1000]; memset(chunk, 'a', sizeof chunk); for (int i = 0; i < 1000; i++) sha256_update(&h, chunk, 1000); }
                else if (!strcmp(data, "empty")) { }
                else sha256_update(&h, (const u8 *)data, (int)strlen(data));
                sha256_hex(&h, hex);
                if (strcmp(hex, want)) { fprintf(stderr, "[sim] sha256 = %s\n", hex); fail("sha256 mismatch for", data); }
            }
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
