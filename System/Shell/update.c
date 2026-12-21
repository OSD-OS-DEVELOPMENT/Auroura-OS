/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - software updates from a GitHub release.
 *
 *   check    GET /repos/OSD-OS-DEVELOPMENT/Auroura-Updates/releases/latest   (GitHub's JSON)
 *   compare  release "tag_name" against the running version
 *   download the attached .iso into System/Updates
 *   verify   AROUCODE - reject and delete the file if anything is wrong or missing
 *
 * GitHub only speaks HTTPS and Auroura has no TLS, so requests go to a plain-HTTP relay that forwards
 * them (System/Tools/update-relay.py). The relay sees the request path and a Host header, exactly what
 * GitHub would get. Settings > Updates holds the relay address.
 *
 * AROUCODE v1 (Auroura Release Origin and Update Code check) accepts an ISO only if ALL of these pass:
 *   1 SIZE      256 KB .. 16 MB, a whole number of 2048-byte sectors
 *   2 SHA-256   equals the checksum published with the release (asset "digest", or an
 *               "AROUCODE: sha256=<hex>" line in the release notes); a release with none is rejected
 *   3 ISO9660   a valid ISO 9660 image
 *   4 BOOT      a bootable El Torito no-emulation entry with a valid catalog checksum
 *   5 KERNEL    the boot image has a 0x55AA boot sector and the Auroura kernel signature (AURORAK1)
 *   6 VERSION   the build stamp inside the kernel equals the release tag
 * Limit: v1 proves integrity and structure, not authorship (there is no signing key yet). */
#include "aurora.h"

#define API_HEADERS "Host: api.github.com\r\nAccept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n"
enum { J_NONE, J_JSON, J_DL, J_VERIFY };

static UpdState us;
static int job, redirects, vnode, vstage;
static char *jbuf;
static int jlen;
static u8 *dl;
static u32 dlgot, vpos;
static Sha256 vsha;
static char dl_url[260];
#define JCAP 24000

const UpdState *upd_state(void) { return &us; }

/* ----------------------------------------------------------- versions */
static int parse_ver(const char *s, int *v)
{
    int n = 0;
    while (*s && !kisdigit(*s)) s++;                      /* skip "v", "Auroura " ... */
    while (n < 4) {
        int x = 0, any = 0;
        while (kisdigit(*s)) { x = x * 10 + (*s++ - '0'); any = 1; }
        if (!any) break;
        v[n++] = x;
        if (*s != '.') break;
        s++;
    }
    return n;
}

int upd_vercmp(const char *a, const char *b)
{
    int x[4] = { 0, 0, 0, 0 }, y[4] = { 0, 0, 0, 0 };
    parse_ver(a, x); parse_ver(b, y);
    for (int i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] > y[i] ? 1 : -1;
    return 0;
}

int upd_installed_version(char *out, int cap)
{
    int n = fs_resolve(0, "/System/version.txt");
    out[0] = 0;
    if (n <= 0 || !fs_nodes[n].data) return 0;
    const char *p = fs_nodes[n].data;
    while (*p && !kisdigit(*p)) p++;
    int i = 0;
    while ((kisdigit(*p) || *p == '.') && i < cap - 1) out[i++] = *p++;
    out[i] = 0;
    return i > 0;
}

/* ------------------------------------------------------------- JSON */
static const char *sfind(const char *p, const char *end, const char *pat)
{
    int l = klen(pat);
    for (; p + l <= end; p++) if (*p == pat[0] && memcmp(p, pat, (size_t)l) == 0) return p;
    return 0;
}

static const char *jfind(const char *from, const char *end, const char *key)
{
    char pat[48];
    ksnprintf(pat, sizeof pat, "\"%s\"", key);
    for (const char *p = from; (p = sfind(p, end, pat)); p++) {
        const char *q = p + klen(pat);
        while (q < end && (*q == ' ' || *q == '\n' || *q == '\r' || *q == '\t')) q++;
        if (q < end && *q == ':') { q++; while (q < end && *q == ' ') q++; return q; }
    }
    return 0;
}

static int jstr(const char *v, const char *end, char *out, int cap)
{
    int o = 0;
    if (!v || v >= end || *v != '"') { out[0] = 0; return 0; }
    for (v++; v < end && *v != '"' && o < cap - 1; v++) {
        if (*v == '\\' && v + 1 < end) { v++; out[o++] = *v == 'n' ? '\n' : *v == 't' ? ' ' : *v; }
        else out[o++] = *v;
    }
    out[o] = 0;
    return o;
}

static const char *skip_obj(const char *p, const char *end)       /* p at '{' -> just past the matching '}' */
{
    int depth = 0, str = 0;
    for (; p < end; p++) {
        if (str) { if (*p == '\\') p++; else if (*p == '"') str = 0; continue; }
        if (*p == '"') str = 1;
        else if (*p == '{') depth++;
        else if (*p == '}' && --depth == 0) return p + 1;
    }
    return 0;
}

static int hexval(char c) { return kisdigit(c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1; }

static int get_hex64(const char *p, char *out)                    /* 64 hex chars -> lowercase */
{
    for (int i = 0; i < 64; i++) { if (hexval(p[i]) < 0) return 0; out[i] = (char)klower((u8)p[i]); }
    out[64] = 0;
    return 1;
}

/* ----------------------------------------------------------- helpers */
static void fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(us.msg, sizeof us.msg, fmt, ap);
    va_end(ap);
    us.state = U_ERROR; us.pct = 0; job = J_NONE;
    klog("update: %s", us.msg);
    request_redraw();
}

static const char *net_err(int r)
{
    switch (r) {
    case -1: return "You are offline. Connect to a network first (Settings > Network).";
    case -2: return "Could not find the update server (DNS lookup failed). Are you offline?";
    case -3: return "Could not connect to the update server. Check the relay address and your network.";
    case -4: return "The update server stopped responding (timed out).";
    default: return "The connection to the update server was reset.";
    }
}

static int relay_target(char *host, u16 *port)
{
    const char *r = CFG.upd_host;
    int i = 0;
    while (r[i] && r[i] != ':' && i < 63) { host[i] = r[i]; i++; }
    host[i] = 0;
    *port = r[i] == ':' ? (u16)katoi(r + i + 1) : 80;
    return i > 0;
}

static u32 epoch_now(void)
{
    DateTime d;
    hal_time(&d);
    int y = d.year, m = d.month;
    if (m <= 2) y--;
    int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d.day - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int days = era * 146097 + doe - 719468;
    return (u32)days * 86400u + (u32)(d.hour * 3600 + d.min * 60 + d.sec);
}

static void json_sink(void *c, const u8 *d, int n)
{
    (void)c;
    int take = n < JCAP - 1 - jlen ? n : JCAP - 1 - jlen;
    if (take > 0) { memcpy(jbuf + jlen, d, (size_t)take); jlen += take; jbuf[jlen] = 0; }
}

static void dl_sink(void *c, const u8 *d, int n)
{
    (void)c;
    if (!dl || dlgot + (u32)n > us.size + 4096) return;           /* never write past the buffer */
    memcpy(dl + dlgot, d, (size_t)n);
    dlgot += (u32)n;
}

/* "https://host/path?x" -> host, path */
static int split_url(const char *u, char *host, int hc, char *path, int pc)
{
    if (kstartswith(u, "https://")) u += 8; else if (kstartswith(u, "http://")) u += 7;
    int i = 0;
    while (u[i] && u[i] != '/' && u[i] != ':' && i < hc - 1) { host[i] = u[i]; i++; }
    host[i] = 0;
    while (u[i] && u[i] != '/') i++;
    kscopy(path, u[i] ? u + i : "/", pc);
    return host[0] != 0;
}

/* start an HTTP request through the relay for an https:// style URL (relay maps by Host) */
static int relay_get(const char *url, const char *extra_headers, HttpSink sink)
{
    char rh[64], uh[64], path[300], hdr[260];
    u16 port;
    if (!relay_target(rh, &port)) return -3;
    if (!split_url(url, uh, sizeof uh, path, sizeof path)) return -3;
    ksnprintf(hdr, sizeof hdr, "Host: %s\r\n%s", uh, extra_headers);
    return http_start(rh, port, path, hdr, sink, 0);
}

/* ------------------------------------------------------------ check */
void upd_check(void)
{
    if (job != J_NONE) return;
    memset(&us, 0, sizeof us);
    if (!net_info()->present) { fail("No network adapter found. Add an Intel PRO/1000 (e1000) adapter to the VM."); return; }
    if (!net_info()->up) { fail("%s", net_err(-1)); return; }
    if (!CFG.upd_host[0]) { fail("No update server is set. GitHub only speaks HTTPS and Auroura has no TLS yet, so updates go through a relay: enter its address below."); return; }
    if (!jbuf) jbuf = kalloc(JCAP);
    if (!jbuf) { fail("Out of memory."); return; }
    jlen = 0; jbuf[0] = 0; redirects = 0;
    char rh[64], path[300];
    u16 port;
    relay_target(rh, &port);
    ksnprintf(path, sizeof path, "/repos/%s/releases/latest", CFG.upd_repo[0] ? CFG.upd_repo : "OSD-OS-DEVELOPMENT/Auroura-Updates");
    int r = http_start(rh, port, path, API_HEADERS, json_sink, 0);
    if (r < 0) { fail("%s", net_err(r == -1 ? -1 : r == -2 ? -2 : -3)); return; }
    us.state = U_CHECKING; job = J_JSON;
    kscopy(us.msg, "Checking for updates...", sizeof us.msg);
    request_redraw();
}

static void json_done(void)
{
    const HttpInfo *hi = http_info();
    int st = hi->status;
    if ((st == 301 || st == 302 || st == 307 || st == 308) && hi->loc[0] && redirects++ < 3) {
        jlen = 0; jbuf[0] = 0;
        if (relay_get(hi->loc, "Accept: application/vnd.github+json\r\n", json_sink) == 0) { job = J_JSON; return; }
    }
    if (st == 403 || st == 429 || (st == 200 && 0)) {
        int limited = hi->rl_rem == 0 || (jbuf && kstrcasestr(jbuf, "rate limit"));
        if (limited) {
            u32 now = epoch_now();
            int mins = hi->rl_reset > now ? (int)((hi->rl_reset - now) / 60) + 1 : 0;
            if (mins > 0) fail("GitHub's API limit was reached. Try again in about %d minute%s.", mins, mins == 1 ? "" : "s");
            else fail("GitHub's API limit was reached. Try again in a little while.");
        } else fail("GitHub refused the request (HTTP %d).", st);
        return;
    }
    if (st == 404) { fail("No release has been published yet (HTTP 404)."); return; }
    if (st >= 500) { fail("GitHub is having problems (HTTP %d). Try again later.", st); return; }
    if (st != 200) { fail("Unexpected reply from the update server (HTTP %d). Is the relay address right?", st); return; }

    const char *end = jbuf + jlen;
    char tag[32];
    jstr(jfind(jbuf, end, "tag_name"), end, tag, sizeof tag);
    if (!tag[0]) { fail("The reply was not a GitHub release (no tag_name). Is the relay address right?"); return; }
    kscopy(us.tag, tag, sizeof us.tag);
    int cmp = upd_vercmp(tag, OS_VERSION);
    if (cmp <= 0) {
        us.state = U_UPTODATE; job = J_NONE;
        ksnprintf(us.msg, sizeof us.msg, cmp == 0 ? "You're up to date. Auroura %s is the latest version." : "You're up to date. This build (%s) is newer than the latest release (%s).", cmp == 0 ? OS_VERSION : OS_VERSION, tag);
        request_redraw();
        return;
    }
    /* newer: find the attached .iso */
    const char *a = jfind(jbuf, end, "assets");
    const char *iso = 0, *iso_end = 0;
    char name[64] = "";
    if (a && *a == '[') {
        for (const char *p = a + 1; p < end && !iso;) {
            while (p < end && *p != '{' && *p != ']') p++;
            if (p >= end || *p == ']') break;
            const char *oe = skip_obj(p, end);
            if (!oe) break;
            jstr(jfind(p, oe, "name"), oe, name, sizeof name);
            int nl = klen(name);
            if (nl > 4 && kstrieq(name + nl - 4, ".iso")) { iso = p; iso_end = oe; }
            p = oe;
        }
    }
    if (!iso) { fail("Release %s has no .ISO file attached, so there is nothing to download.", tag); return; }
    kscopy(us.asset, name, sizeof us.asset);
    const char *sv = jfind(iso, iso_end, "size");
    us.size = sv ? (u32)katoi(sv) : 0;
    jstr(jfind(iso, iso_end, "browser_download_url"), iso_end, dl_url, sizeof dl_url);
    char dig[80];
    us.digest[0] = 0;
    if (jstr(jfind(iso, iso_end, "digest"), iso_end, dig, sizeof dig) && kstartswith(dig, "sha256:")) get_hex64(dig + 7, us.digest);
    if (!us.digest[0]) {                                       /* or an "AROUCODE: sha256=..." line in the release notes */
        char body[1200];
        jstr(jfind(jbuf, end, "body"), end, body, sizeof body);
        const char *k = kstrcasestr(body, "aroucode");
        if (k) { const char *s = kstrcasestr(k, "sha256"); if (s) { s += 6; while (*s == '=' || *s == ':' || *s == ' ') s++; get_hex64(s, us.digest); } }
    }
    if (!dl_url[0]) { fail("The .ISO asset has no download address."); return; }
    us.newer = 1; us.state = U_AVAILABLE; job = J_NONE;
    ksnprintf(us.msg, sizeof us.msg, "Update available: Auroura %s (you have %s). %s, %d KB.", tag, OS_VERSION, name, (int)(us.size / 1024));
    request_redraw();
}

/* --------------------------------------------------------- download */
void upd_download(void)
{
    if (us.state != U_AVAILABLE || job != J_NONE) return;
    if (!us.size || us.size > UPD_MAX) { fail("The update file is %s (limit 16 MB). Not downloading.", us.size ? "too large" : "empty or of unknown size"); return; }
    dl = upd_buf(us.size);
    if (!dl) { fail("Out of memory for the download."); return; }
    dlgot = 0; redirects = 0;
    int r = relay_get(dl_url, "", dl_sink);
    if (r < 0) { fail("%s", net_err(r == -1 ? -1 : r == -2 ? -2 : -3)); return; }
    us.state = U_DOWNLOADING; job = J_DL; us.pct = 0;
    ksnprintf(us.msg, sizeof us.msg, "Downloading %s...", us.asset);
    request_redraw();
}

static void reject(const char *why)
{
    if (vnode > 0 && fs_nodes[vnode].used) { int was = fs_trusted; fs_trusted = 1; fs_remove(vnode); fs_trusted = was; }
    vnode = 0;
    us.file[0] = 0;
    fail("AROUCODE rejected the update: %s. The file was deleted.", why);
}

static void dl_done(int r)
{
    const HttpInfo *hi = http_info();
    if (r < 0) { fail("Download failed: %s", net_err(r)); return; }
    if ((hi->status == 301 || hi->status == 302 || hi->status == 307 || hi->status == 308) && hi->loc[0] && redirects++ < 4) {
        dlgot = 0;
        if (relay_get(hi->loc, "", dl_sink) == 0) { job = J_DL; return; }
    }
    if (hi->status != 200) { fail("The download was refused (HTTP %d).", hi->status); return; }
    if (dlgot != us.size) { fail("The download is incomplete (%d of %d bytes).", (int)dlgot, (int)us.size); return; }
    /* save it to System/Updates first, then check the saved copy */
    int was = fs_trusted;
    fs_trusted = 1;
    int dir = fs_resolve(0, "/System/Updates");
    if (dir < 0) dir = fs_mkdir(fs_resolve(0, "/System"), "Updates");
    for (int i = 1; i < FS_MAX; i++) if (fs_nodes[i].used && fs_nodes[i].parent == dir && (fs_nodes[i].flags & FSF_BLOB)) fs_remove(i);   /* one update at a time */
    char fname[40];
    ksnprintf(fname, sizeof fname, "Auroura%s.iso", us.tag[0] == 'v' || us.tag[0] == 'V' ? us.tag + 1 : us.tag);
    vnode = dir >= 0 ? fs_blob_create(dir, fname, dlgot) : -1;
    fs_trusted = was;
    if (vnode < 0) { fail("Could not save the update into System/Updates."); return; }
    if (blob_commit(vnode, dlgot) < 0) { reject("it could not be written to the disk"); return; }
    kscopy(us.file, fname, sizeof us.file);
    afs_flush();
    us.state = U_VERIFYING; job = J_VERIFY; vstage = 0; vpos = 0; us.nchecks = 0;
    sha256_init(&vsha);
    kscopy(us.msg, "Running the AROUCODE security check...", sizeof us.msg);
    request_redraw();
}

/* -------------------------------------------------------- AROUCODE */
static void note(int ok, const char *fmt, ...)
{
    if (us.nchecks >= 8) return;
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(us.check[us.nchecks], sizeof us.check[0], fmt, ap);
    va_end(ap);
    us.ok[us.nchecks++] = ok;
}

static u8 *scratch(void)                                     /* 24 KB workspace, allocated once on first use (not permanent BSS) */
{
    static u8 *ws;
    if (!ws) ws = kalloc(24576);
    return ws;
}

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static int arocode_structure(int node, char *why)
{
    u8 *ws = scratch();
    if (!ws) { kscopy(why, "out of memory", 96); return 0; }
    u8 *sec = ws, *cat = ws + 2048, *img = ws + 4096;
    if (blob_read(node, 16 * 2048, sec, 2048) != 2048 || sec[0] != 1 || memcmp(sec + 1, "CD001", 5)) { kscopy(why, "not a valid ISO 9660 image", 96); note(0, "ISO 9660 image: invalid"); return 0; }
    note(1, "ISO 9660 image: valid");
    if (blob_read(node, 17 * 2048, sec, 2048) != 2048 || memcmp(sec + 7, "EL TORITO SPECIFICATION", 23)) { kscopy(why, "the image is not bootable (no El Torito record)", 96); note(0, "Boot record: missing"); return 0; }
    u32 catlba = le32(sec + 71);
    if (blob_read(node, catlba * 2048, cat, 2048) != 2048) { kscopy(why, "the boot catalog is unreadable", 96); note(0, "Boot catalog: unreadable"); return 0; }
    u32 sum = 0;
    for (int i = 0; i < 32; i += 2) sum += (u32)(cat[i] | cat[i + 1] << 8);
    if (cat[0] != 1 || cat[30] != 0x55 || cat[31] != 0xAA || (sum & 0xFFFF) || cat[32] != 0x88 || cat[33] != 0) { kscopy(why, "the El Torito boot catalog is damaged", 96); note(0, "Boot catalog: damaged"); return 0; }
    note(1, "Bootable El Torito entry: valid");
    u32 blba = le32(cat + 40);
    if (blob_read(node, blba * 2048, img, 4096) != 4096 || img[510] != 0x55 || img[511] != 0xAA) { kscopy(why, "the boot image has no boot sector", 96); note(0, "Boot sector: missing"); return 0; }
    if (blob_read(node, blba * 2048 + 4096, img, 16) != 16 || memcmp(img + 2, "AURORAK1", 8)) { kscopy(why, "this is not an Auroura kernel (signature missing)", 96); note(0, "Auroura kernel signature: missing"); return 0; }
    note(1, "Auroura kernel signature: found");
    /* the build stamp must equal the release tag */
    u8 *chunk = ws + 8192;
    u32 base = blba * 2048 + 4096;
    for (u32 off = 0; off < 600 * 1024 && base + off < fs_nodes[node].raw_len; off += 4096) {
        int n = blob_read(node, base + off, chunk, 4104);
        if (n <= 0) break;
        chunk[n < 4104 ? n : 4103] = 0;
        for (int i = 0; i + 13 < n; i++) {
            if (chunk[i] == 'A' && !memcmp(chunk + i, "AURORA-BUILD", 12) && chunk[i + 12] == ':') {   /* (this literal also sits in the kernel, without the colon) */
                char ver[16];
                int k = 0;
                for (const u8 *q = chunk + i + 13; (kisdigit(*q) || *q == '.') && k < 15; q++) ver[k++] = (char)*q;
                ver[k] = 0;
                if (!k) continue;                                  /* not a real stamp (e.g. an example in a text file): keep looking */
                if (upd_vercmp(ver, us.tag) == 0) { note(1, "Version stamp %s matches release %s", ver, us.tag); return 1; }
                ksnprintf(why, 96, "the version inside the ISO (%s) does not match the release (%s)", ver, us.tag);
                note(0, "Version stamp %s does not match release %s", ver, us.tag);
                return 0;
            }
        }
    }
    kscopy(why, "no version stamp found in the kernel", 96);
    note(0, "Version stamp: missing");
    return 0;
}

static void verify_step(void)
{
    u8 *buf = scratch() ? scratch() + 16384 : 0;
    u32 len = fs_nodes[vnode].raw_len;
    if (!buf) { reject("out of memory"); return; }
    if (vstage == 0) {                                          /* SIZE, then SHA-256 in slices so the UI keeps moving */
        if (!vpos) {
            if (len < 256 * 1024 || len > UPD_MAX || len % 2048) { note(0, "Size %d bytes: out of range", (int)len); reject("the file size is not valid"); return; }
            note(1, "Size: %d KB, whole sectors", (int)(len / 1024));
            if (!us.digest[0]) { note(0, "Checksum: the release publishes none"); reject("the release has no AROUCODE checksum (digest) to check against"); return; }
        }
        for (int i = 0; i < 16 && vpos < len; i++) {
            int n = blob_read(vnode, vpos, buf, 8192);
            if (n <= 0) { reject("the saved file could not be read back"); return; }
            sha256_update(&vsha, buf, n);
            vpos += (u32)n;
        }
        us.pct = (int)(vpos * 100u / (len ? len : 1)) * 8 / 10;
        if (vpos < len) return;
        char hex[65];
        sha256_hex(&vsha, hex);
        if (memcmp(hex, us.digest, 64) != 0) { note(0, "SHA-256: does not match the published checksum"); reject("the SHA-256 checksum does not match"); return; }
        note(1, "SHA-256: matches the published checksum");
        vstage = 1;
        return;
    }
    char why[96];
    us.pct = 90;
    if (!arocode_structure(vnode, why)) { reject(why); return; }
    us.state = U_READY; us.pct = 100; job = J_NONE;
    ksnprintf(us.msg, sizeof us.msg, "Update %s passed AROUCODE and is saved in System/Updates.", us.tag);
    notify("Auroura update", "Update downloaded and verified (AROUCODE)");
    klog("update: %s verified, saved as %s", us.tag, us.file);
    afs_flush();
    request_redraw();
}

void upd_delete(void)
{
    if (job != J_NONE) return;
    int was = fs_trusted;
    fs_trusted = 1;
    int dir = fs_resolve(0, "/System/Updates");
    int n = 0;
    if (dir >= 0) for (int i = 1; i < FS_MAX; i++) if (fs_nodes[i].used && fs_nodes[i].parent == dir && (fs_nodes[i].flags & FSF_BLOB)) { fs_remove(i); n++; }
    fs_trusted = was;
    afs_flush();
    memset(&us, 0, sizeof us);
    ksnprintf(us.msg, sizeof us.msg, n ? "The downloaded update was deleted." : "There is no downloaded update.");
    request_redraw();
}

void upd_tick(void)
{
    if (job == J_NONE) return;
    for (int i = 0; i < 8; i++) {
        if (job == J_JSON) { int r = http_poll(); if (r == 0) break; job = J_NONE; if (r < 0) fail("%s", net_err(r)); else json_done(); if (job != J_JSON) break; }
        else if (job == J_DL) {
            int r = http_poll();
            us.pct = us.size ? (int)(dlgot * 100u / us.size) : 0;
            ksnprintf(us.msg, sizeof us.msg, "Downloading %s... %d%%", us.asset, us.pct);
            if (r == 0) break;
            job = J_NONE;
            dl_done(r);
            break;
        } else if (job == J_VERIFY) { verify_step(); break; }
    }
    request_redraw();
}
