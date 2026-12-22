/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - network stack: ARP, IPv4, ICMP, UDP, DHCP, DNS, a minimal TCP client, HTTP GET.
 * Polled and single-threaded. Plain HTTP only: there is no TLS, so no HTTPS yet.
 * Checksums are generated but not verified on receive (the NIC and hypervisor already did). */
#include "aurora.h"

static NetInfo ni;
static u8 txb[1600], rxb[1600], pbuf[1500];
static const u8 BCAST[6] = { 255, 255, 255, 255, 255, 255 };
static struct { u32 ip; u8 mac[6]; } arpc[4];
static int arp_n;
static u16 ipid = 1;

static u16 rd16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static void wr16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void wr32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

static u16 csum(const u8 *d, int n, u32 s)
{
    for (int i = 0; i + 1 < n; i += 2) s += (u32)(d[i] << 8 | d[i + 1]);
    if (n & 1) s += (u32)d[n - 1] << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (u16)~s;
}

const char *ip_str(u32 ip, char *b)
{
    ksnprintf(b, 20, "%d.%d.%d.%d", (int)(ip >> 24), (int)((ip >> 16) & 255), (int)((ip >> 8) & 255), (int)(ip & 255));
    return b;
}

const NetInfo *net_info(void) { return &ni; }

static void eth_send(const u8 *dst, u16 type, int plen)
{
    memcpy(txb, dst, 6);
    memcpy(txb + 6, ni.mac, 6);
    wr16(txb + 12, type);
    if (hal_nic_send(txb, 14 + plen) == 0) ni.tx++;
}

static void arp_send(u16 op, u32 tpa, const u8 *tha)
{
    u8 *a = txb + 14;
    wr16(a, 1); wr16(a + 2, 0x0800); a[4] = 6; a[5] = 4; wr16(a + 6, op);
    memcpy(a + 8, ni.mac, 6); wr32(a + 14, ni.ip);
    memcpy(a + 18, tha, 6); wr32(a + 24, tpa);
    eth_send(op == 1 ? BCAST : tha, 0x0806, 28);
}

static void arp_learn(u32 ip, const u8 *mac)
{
    for (int i = 0; i < arp_n; i++) if (arpc[i].ip == ip) { memcpy(arpc[i].mac, mac, 6); return; }
    int i = arp_n < 4 ? arp_n++ : 0;
    arpc[i].ip = ip; memcpy(arpc[i].mac, mac, 6);
}

static int arp_lookup(u32 ip, u8 *mac)
{
    for (int i = 0; i < arp_n; i++) if (arpc[i].ip == ip) { memcpy(mac, arpc[i].mac, 6); return 1; }
    return 0;
}

static void ip_send(u32 dst, u8 proto, const u8 *payload, int plen);
static void udp_rx(u32 src, const u8 *d, int len);
static void tcp_rx(u32 src, const u8 *d, int len);
static int icmp_got, icmp_id = 0xA0B1, icmp_seq;

static int resolve_mac(u32 dst, u8 *mac)
{
    u32 hop = ((dst ^ ni.ip) & ni.mask) == 0 ? dst : ni.gw;
    if (arp_lookup(hop, mac)) return 1;
    static const u8 zero[6];
    for (int tries = 0; tries < 3; tries++) {
        arp_send(1, hop, zero);
        for (u32 t0 = hal_ms(); hal_ms() - t0 < 300;) {
            net_poll();
            if (arp_lookup(hop, mac)) return 1;
            hal_sleep_ms(1);
        }
    }
    return 0;
}

static void ip_send(u32 dst, u8 proto, const u8 *payload, int plen)
{
    u8 mac[6];
    if (dst == 0xFFFFFFFFu) memcpy(mac, BCAST, 6);
    else if (!resolve_mac(dst, mac)) return;
    u8 *ip = txb + 14;
    ip[0] = 0x45; ip[1] = 0; wr16(ip + 2, (u16)(20 + plen)); wr16(ip + 4, ipid++); wr16(ip + 6, 0);
    ip[8] = 64; ip[9] = proto; wr16(ip + 10, 0); wr32(ip + 12, ni.ip); wr32(ip + 16, dst);
    wr16(ip + 10, csum(ip, 20, 0));
    memmove(ip + 20, payload, (size_t)plen);
    eth_send(mac, 0x0800, 20 + plen);
}

static void udp_send(u32 dst, u16 sport, u16 dport, const u8 *d, int len)
{
    static u8 u[1500];
    wr16(u, sport); wr16(u + 2, dport); wr16(u + 4, (u16)(8 + len)); wr16(u + 6, 0);
    memcpy(u + 8, d, (size_t)len);
    ip_send(dst, 17, u, 8 + len);
}

/* ---------------------------------------------------------------- DHCP */
static int dhcp_state;
static u32 dhcp_xid, dhcp_t0, dhcp_offer, dhcp_server;

static void dhcp_send(int type)
{
    u8 *p = pbuf;
    memset(p, 0, 300);
    p[0] = 1; p[1] = 1; p[2] = 6;
    wr32(p + 4, dhcp_xid); wr16(p + 10, 0x8000);
    memcpy(p + 28, ni.mac, 6);
    p[236] = 99; p[237] = 130; p[238] = 83; p[239] = 99;
    int o = 240;
    p[o++] = 53; p[o++] = 1; p[o++] = (u8)type;
    if (type == 3) { p[o++] = 50; p[o++] = 4; wr32(p + o, dhcp_offer); o += 4; p[o++] = 54; p[o++] = 4; wr32(p + o, dhcp_server); o += 4; }
    p[o++] = 55; p[o++] = 4; p[o++] = 1; p[o++] = 3; p[o++] = 6; p[o++] = 51;
    p[o++] = 255;
    u32 keep = ni.ip;
    ni.ip = 0;
    udp_send(0xFFFFFFFFu, 68, 67, p, 300);
    ni.ip = keep;
}

static void dhcp_rx(const u8 *d, int len)
{
    if (len < 244 || d[0] != 2 || rd32(d + 4) != dhcp_xid) return;
    int type = 0;
    u32 mask = 0, gw = 0, dns = 0, server = 0;
    for (int o = 240; o < len && d[o] != 255;) {
        if (d[o] == 0) { o++; continue; }
        int l = d[o + 1];
        if (d[o] == 53) type = d[o + 2];
        else if (d[o] == 1) mask = rd32(d + o + 2);
        else if (d[o] == 3) gw = rd32(d + o + 2);
        else if (d[o] == 6) dns = rd32(d + o + 2);
        else if (d[o] == 54) server = rd32(d + o + 2);
        o += 2 + l;
    }
    if (type == 2 && dhcp_state == 1) {
        dhcp_offer = rd32(d + 16); dhcp_server = server; dhcp_state = 2;
        dhcp_send(3);
    } else if (type == 5 && dhcp_state == 2) {
        ni.ip = rd32(d + 16); ni.mask = mask ? mask : 0xFFFFFF00u; ni.gw = gw; ni.dns = dns ? dns : gw;
        ni.up = 1; dhcp_state = 3;
        char a[20], b[20];
        klog("net: DHCP lease %s via %s", ip_str(ni.ip, a), ip_str(ni.gw, b));
        notify("Network", "Connected");
    }
}

void net_dhcp_renew(void)
{
    if (!ni.present) return;
    ni.up = 0; ni.ip = 0; arp_n = 0;
    dhcp_state = 1; dhcp_xid = krand(); dhcp_t0 = NOW;
    dhcp_send(1);
}

/* ------------------------------------------------------------------ DNS */
static u16 dns_id, dns_sport;
static u32 dns_ans;
static int dns_done;

static void dns_rx(const u8 *d, int len)
{
    if (len < 12 || rd16(d) != dns_id || !(d[2] & 0x80)) return;
    int qd = rd16(d + 4), an = rd16(d + 6), o = 12;
    for (int i = 0; i < qd && o < len; i++) { while (o < len && d[o]) o += d[o] + 1; o += 5; }
    for (int i = 0; i < an && o + 12 <= len; i++) {
        if ((d[o] & 0xC0) == 0xC0) o += 2; else { while (o < len && d[o]) o += d[o] + 1; o++; }
        int type = rd16(d + o), rdl = rd16(d + o + 8);
        if (type == 1 && rdl == 4) { dns_ans = rd32(d + o + 10); dns_done = 1; return; }
        o += 10 + rdl;
    }
    dns_done = -1;
}

int net_dns(const char *name, u32 *ip)
{
    u32 a = 0;
    int parts = 0, v = 0, ok = *name != 0;
    for (const char *p = name;; p++) {
        if (kisdigit(*p)) v = v * 10 + (*p - '0');
        else if (*p == '.' || !*p) { if (v > 255) ok = 0; a = a << 8 | (u32)v; parts++; v = 0; if (!*p) break; }
        else { ok = 0; break; }
    }
    if (ok && parts == 4) { *ip = a; return 0; }
    if (!ni.up || !ni.dns) return -1;
    u8 *q = pbuf;
    memset(q, 0, 12);
    dns_id = (u16)krand(); dns_sport = (u16)(40000 + krand() % 2000);
    wr16(q, dns_id); wr16(q + 2, 0x0100); wr16(q + 4, 1);
    int o = 12;
    for (const char *p = name; *p;) {
        int l = 0;
        while (p[l] && p[l] != '.') l++;
        if (l > 63 || o + l + 6 > 400) return -1;
        q[o++] = (u8)l; memcpy(q + o, p, (size_t)l); o += l; p += l; if (*p == '.') p++;
    }
    q[o++] = 0; wr16(q + o, 1); wr16(q + o + 2, 1); o += 4;
    dns_done = 0;
    for (int tries = 0; tries < 2 && !dns_done; tries++) {
        udp_send(ni.dns, dns_sport, 53, q, o);
        for (u32 t0 = hal_ms(); hal_ms() - t0 < 1500 && !dns_done;) { net_poll(); hal_sleep_ms(1); }
    }
    if (dns_done != 1) return -1;
    *ip = dns_ans;
    return 0;
}

/* ----------------------------------------------------------------- ICMP */
int net_ping(u32 ip, int *ms)
{
    if (!ni.up) return -1;
    u8 *p = pbuf;
    p[0] = 8; p[1] = 0; wr16(p + 2, 0); wr16(p + 4, (u16)icmp_id); wr16(p + 6, (u16)++icmp_seq);
    memset(p + 8, 'a', 32);
    wr16(p + 2, csum(p, 40, 0));
    icmp_got = 0;
    u32 t0 = hal_ms();
    ip_send(ip, 1, p, 40);
    while (hal_ms() - t0 < 1500 && !icmp_got) { net_poll(); hal_sleep_ms(1); }
    if (!icmp_got) return -1;
    if (ms) *ms = (int)(hal_ms() - t0);
    return 0;
}

static void icmp_rx(u32 src, const u8 *d, int len)
{
    if (len < 8) return;
    if (d[0] == 8 && !CFG.firewall) {                     /* echo request: answer only when the firewall is off */
        static u8 r[1500];
        memcpy(r, d, (size_t)len);
        r[0] = 0; wr16(r + 2, 0); wr16(r + 2, csum(r, len, 0));
        ip_send(src, 1, r, len);
    } else if (d[0] == 0 && rd16(d + 4) == (u16)icmp_id) icmp_got = 1;
}

/* -------------------------------------------------- TCP + HTTP (streaming client) */
static struct {
    int st, fin, rst, hdr_done, hlen, req_sent, tries, started;
    u32 raddr, snd, rcv, isn, t_last;
    u16 lport, rport;
    HttpSink sink; void *sctx;
    char hdr[1100], host[64], path[1000], extra[220];
    HttpInfo info;
} tcb;

const HttpInfo *http_info(void) { return &tcb.info; }
int http_busy(void) { return tcb.started; }

static void tcp_send(u8 flags, const void *data, int len)
{
    static u8 s[1500];
    memset(s, 0, 20);
    wr16(s, tcb.lport); wr16(s + 2, tcb.rport); wr32(s + 4, tcb.snd); wr32(s + 8, flags & 0x10 ? tcb.rcv : 0);
    s[12] = 5 << 4; s[13] = flags; wr16(s + 14, 8192);
    if (len) memcpy(s + 20, data, (size_t)len);
    u8 ph[12];
    wr32(ph, ni.ip); wr32(ph + 4, tcb.raddr); ph[8] = 0; ph[9] = 6; wr16(ph + 10, (u16)(20 + len));
    u32 sum = 0;
    for (int i = 0; i < 12; i += 2) sum += (u32)(ph[i] << 8 | ph[i + 1]);
    wr16(s + 16, csum(s, 20 + len, sum));
    ip_send(tcb.raddr, 6, s, 20 + len);
}

static void deliver(const u8 *d, int n)
{
    if (n <= 0) return;
    tcb.info.got += n;
    if (tcb.sink) tcb.sink(tcb.sctx, d, n);
}

static void parse_headers(char *h)
{
    tcb.info.status = 0; tcb.info.clen = -1; tcb.info.loc[0] = 0; tcb.info.rl_rem = -1; tcb.info.rl_reset = 0;
    if (kstartswith(h, "HTTP/")) { char *p = h; while (*p && *p != ' ') p++; tcb.info.status = katoi(p); }
    for (char *line = h; *line;) {
        char *e = line;
        while (*e && !(e[0] == '\r' && e[1] == '\n')) e++;
        int last = !*e;
        *e = 0;
        if (kstrcasestr(line, "content-length:") == line) tcb.info.clen = katoi(line + 15);
        else if (kstrcasestr(line, "location:") == line) { const char *v = line + 9; while (*v == ' ') v++; kscopy(tcb.info.loc, v, sizeof tcb.info.loc); }
        else if (kstrcasestr(line, "x-ratelimit-remaining:") == line) tcb.info.rl_rem = katoi(line + 22);
        else if (kstrcasestr(line, "x-ratelimit-reset:") == line) tcb.info.rl_reset = (u32)katoi(line + 18);
        if (last) break;
        line = e + 2;
    }
}

static void http_feed(const u8 *d, int n)
{
    if (tcb.hdr_done) { deliver(d, n); return; }
    int room = (int)sizeof tcb.hdr - 1 - tcb.hlen, take = n < room ? n : room;
    memcpy(tcb.hdr + tcb.hlen, d, (size_t)take);
    tcb.hlen += take;
    tcb.hdr[tcb.hlen] = 0;
    char *end = 0;
    for (int i = 0; i + 3 < tcb.hlen; i++) if (tcb.hdr[i] == '\r' && tcb.hdr[i + 1] == '\n' && tcb.hdr[i + 2] == '\r' && tcb.hdr[i + 3] == '\n') { end = tcb.hdr + i; break; }
    if (!end) { if (take < n) tcb.rst = 1; return; }                  /* headers too big or malformed */
    int body_off = (int)(end - tcb.hdr) + 4;
    *end = 0;
    parse_headers(tcb.hdr);
    tcb.hdr_done = 1;
    deliver((const u8 *)tcb.hdr + body_off, tcb.hlen - body_off);
    if (take < n) deliver(d + take, n - take);
}

static void tcp_rx(u32 src, const u8 *d, int len)
{
    if (!tcb.st || src != tcb.raddr || len < 20 || rd16(d) != tcb.rport || rd16(d + 2) != tcb.lport) return;
    u8 fl = d[13];
    u32 seq = rd32(d + 4), ack = rd32(d + 8);
    if (fl & 4) { tcb.rst = 1; return; }
    if (tcb.st == 1) {
        if ((fl & 0x12) == 0x12 && ack == tcb.snd) { tcb.rcv = seq + 1; tcb.st = 2; tcp_send(0x10, 0, 0); }
        return;
    }
    int hl = (d[12] >> 4) * 4, plen = len - hl;
    if (plen < 0) return;
    tcb.t_last = NOW;
    if (seq == tcb.rcv) {
        http_feed(d + hl, plen);
        tcb.rcv += (u32)plen;
        if (fl & 1) { tcb.rcv++; tcb.fin = 1; }
        if (plen || (fl & 1)) tcp_send(0x10, 0, 0);
    } else if (plen) tcp_send(0x10, 0, 0);              /* out of order: re-ACK what we have */
}

void http_abort(void) { if (tcb.st == 2) tcp_send(0x11, 0, 0); tcb.st = 0; tcb.started = 0; }

/* start a GET. extra = additional header lines ("Name: value\r\n"...) or NULL. 0 = started, <0 = error */
int http_start(const char *host, u16 port, const char *path, const char *extra, HttpSink sink, void *ctx)
{
    u32 ip;
    if (!ni.up) return -1;
    if (net_dns(host, &ip) != 0) return -2;
    memset(&tcb, 0, sizeof tcb);
    tcb.raddr = ip; tcb.rport = port; tcb.lport = (u16)(49152 + krand() % 8000);
    tcb.isn = tcb.snd = krand(); tcb.st = 1; tcb.sink = sink; tcb.sctx = ctx; tcb.started = 1;
    tcb.info.clen = -1; tcb.info.rl_rem = -1;
    kscopy(tcb.host, host, sizeof tcb.host); kscopy(tcb.path, path, sizeof tcb.path);
    if (extra) kscopy(tcb.extra, extra, sizeof tcb.extra);
    tcp_send(0x02, 0, 0);
    tcb.snd = tcb.isn + 1;
    tcb.t_last = NOW; tcb.tries = 1;
    return 0;
}

/* 0 = running, 1 = finished, -3 = could not connect, -4 = timed out, -5 = connection reset */
int http_poll(void)
{
    net_poll();
    if (!tcb.started) return -3;
    if (tcb.st == 1 && NOW - tcb.t_last > 1500) {
        if (tcb.tries >= 3) { tcb.st = 0; tcb.started = 0; return -3; }
        tcb.tries++; tcb.t_last = NOW;
        tcb.snd = tcb.isn; tcp_send(0x02, 0, 0); tcb.snd = tcb.isn + 1;
    }
    if (tcb.st == 2 && !tcb.req_sent) {
        char req[1500];
        int rl = ksnprintf(req, sizeof req, "GET %s HTTP/1.0\r\n", tcb.path);
        if (!kstrcasestr(tcb.extra, "host:")) rl += ksnprintf(req + rl, (int)sizeof req - rl, "Host: %s\r\n", tcb.host);   /* a relay can override Host */
        rl += ksnprintf(req + rl, (int)sizeof req - rl, "%sUser-Agent: Auroura/%s\r\nAccept: */*\r\nConnection: close\r\n\r\n", tcb.extra, OS_VERSION);
        tcp_send(0x18, req, rl);
        tcb.snd += (u32)rl;
        tcb.req_sent = 1;
        tcb.t_last = NOW;
    }
    int complete = tcb.fin || (tcb.hdr_done && tcb.info.clen >= 0 && tcb.info.got >= tcb.info.clen);
    if (tcb.rst && !complete) { int ok = tcb.hdr_done && tcb.info.clen < 0 && tcb.info.got > 0; tcb.started = 0; tcb.st = 0; return ok ? 1 : -5; }
    if (complete) { http_abort(); return 1; }
    if (tcb.st == 2 && NOW - tcb.t_last > 12000) { int ok = tcb.hdr_done && tcb.info.clen < 0 && tcb.info.got > 0; http_abort(); return ok ? 1 : -4; }
    return 0;
}

/* blocking GET into a buffer (terminal and small requests). Returns body bytes, or <0 */
static struct { char *out; int cap, got; } gb;
static void gb_sink(void *c, const u8 *d, int n)
{
    (void)c;
    int take = n < gb.cap - 1 - gb.got ? n : gb.cap - 1 - gb.got;
    if (take > 0) { memcpy(gb.out + gb.got, d, (size_t)take); gb.got += take; gb.out[gb.got] = 0; }
}

int net_http_get(const char *host, u16 port, const char *path, char *out, int cap)
{
    gb.out = out; gb.cap = cap; gb.got = 0; out[0] = 0;
    int r = http_start(host, port, path, 0, gb_sink, 0);
    if (r < 0) return r == -2 ? -2 : -3;
    for (u32 t0 = hal_ms(); hal_ms() - t0 < 25000;) {
        r = http_poll();
        if (r != 0) break;
        hal_sleep_ms(1);
    }
    if (r < 0) return r;
    return gb.got > 0 ? gb.got : -4;
}

/* ------------------------------------------------------- input and init */
static void udp_rx(u32 src, const u8 *d, int len)
{
    if (len < 8) return;
    int sp = rd16(d), dp = rd16(d + 2);
    if (dp == 68) dhcp_rx(d + 8, len - 8);
    else if (sp == 53 && dp == dns_sport) dns_rx(d + 8, len - 8);
    (void)src;
}

static void frame_rx(const u8 *f, int n)
{
    if (n < 14) return;
    ni.rx++;
    u16 type = rd16(f + 12);
    const u8 *p = f + 14;
    if (type == 0x0806 && n >= 42) {
        u16 op = rd16(p + 6);
        u32 spa = rd32(p + 14), tpa = rd32(p + 24);
        arp_learn(spa, p + 8);
        if (op == 1 && ni.ip && tpa == ni.ip) arp_send(2, spa, p + 8);
    } else if (type == 0x0800 && n >= 34) {
        int ihl = (p[0] & 15) * 4, tot = rd16(p + 2);
        u32 src = rd32(p + 12), dst = rd32(p + 16);
        if (tot > n - 14) tot = n - 14;
        if (dst != ni.ip && dst != 0xFFFFFFFFu && ni.ip) return;
        if (p[9] == 1) icmp_rx(src, p + ihl, tot - ihl);
        else if (p[9] == 17) udp_rx(src, p + ihl, tot - ihl);
        else if (p[9] == 6) tcp_rx(src, p + ihl, tot - ihl);
    }
}

void net_poll(void)
{
    if (!ni.present) return;
    for (int i = 0; i < 16; i++) {
        int n = hal_nic_recv(rxb, sizeof rxb);
        if (n <= 0) break;
        frame_rx(rxb, n);
    }
    if (!ni.up && dhcp_state && NOW - dhcp_t0 > 3000 && dhcp_state < 3) { dhcp_t0 = NOW; dhcp_state = 1; dhcp_send(1); }
}

void net_init(void)
{
    memset(&ni, 0, sizeof ni);
    ni.present = hal_nic_present();
    if (!ni.present) { klog("net: no supported network adapter"); return; }
    hal_nic_mac(ni.mac);
    kscopy(ni.name, hal_nic_name(), sizeof ni.name);
    klog("net: %s, MAC %02x:%02x:%02x:%02x:%02x:%02x", ni.name, ni.mac[0], ni.mac[1], ni.mac[2], ni.mac[3], ni.mac[4], ni.mac[5]);
    net_dhcp_renew();
}
