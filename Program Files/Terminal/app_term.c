/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Terminal */
#include "aurora.h"

#define TL 240
#define TC 118
#define NHIST 12

enum { C_TXT, C_ACC, C_DIM, C_ERR, C_OK };

typedef struct {
    char l[TL][TC + 1];
    u8 col[TL];
    int nl, scroll;
    char in[160];
    int len, cur, sel_on, sel_a;
    char hist[NHIST][160];
    int nh, hpos;
    int cwd;
    char cap[2048];
    int capping, caplen;
    char sudo_line[160];
    int system;
    char code[12];
} TermSt;
static void run(Window *w, TermSt *s, char *line);
static void cmd(Window *w, TermSt *s, char *raw);
static void addline(TermSt *s, int col, const char *t, int n);
static void term_sudo_cb(int ok, void *ctx)
{
    Window *w = ctx;
    TermSt *s = w->st;
    if (ok) { char l[160]; kscopy(l, s->sudo_line, sizeof l); cmd(w, s, l); }
    else { addline(s, C_ERR, "sudo: cancelled", 15); }
    request_redraw();
}

static void addline(TermSt *s, int col, const char *t, int n)
{
    if (s->nl == TL) {
        memmove(s->l[0], s->l[1], (size_t)(TL - 1) * (TC + 1));
        memmove(s->col, s->col + 1, TL - 1);
        s->nl--;
    }
    if (n > TC) n = TC;
    memcpy(s->l[s->nl], t, (size_t)n);
    s->l[s->nl][n] = 0;
    s->col[s->nl++] = (u8)col;
}

static void tp(TermSt *s, int col, const char *fmt, ...)
{
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (s->capping) {
        int n = klen(buf);
        if (s->caplen + n + 1 < (int)sizeof s->cap) {
            memcpy(s->cap + s->caplen, buf, (size_t)n);
            s->caplen += n;
            s->cap[s->caplen++] = '\n';
            s->cap[s->caplen] = 0;
        }
        return;
    }
    const char *p = buf;
    for (;;) {
        int n = 0;
        while (p[n] && p[n] != '\n') n++;
        while (n > TC) { addline(s, col, p, TC); p += TC; n -= TC; }
        addline(s, col, p, n);
        p += n;
        if (!*p) break;
        p++;
        if (!*p) break;
    }
    s->scroll = 0;
}

static const char *accent_name(void) { return ACCENT_NAMES[CFG.accent % ACCENT_COUNT]; }

static void banner(TermSt *s)
{
    tp(s, C_ACC, "Auroura OS %s  -  type 'help' to get started", OS_VERSION_LONG);
    tp(s, C_DIM, "Tip: 'lumi open files', 'neofetch', 'theme light', 'calc 12*(3+4)'");
    tp(s, C_TXT, "");
}

static void t_init(Window *w)
{
    TermSt *s = w->st;
    s->cwd = fs_user_dir("");
    if (s->cwd < 0) s->cwd = 0;
    banner(s);
}

static int split(char *line, char **argv, int max)
{
    int n = 0;
    char *p = line;
    while (*p && n < max) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p == '"') {
            argv[n++] = ++p;
            while (*p && *p != '"') p++;
        } else {
            argv[n++] = p;
            while (*p && *p != ' ') p++;
        }
        if (*p) *p++ = 0;
    }
    return n;
}

/* split "dir/name" into the parent directory node and the final name */
static int parent_of(TermSt *s, const char *path, char *name, int cap)
{
    int k = klen(path);
    while (k > 0 && path[k - 1] != '/') k--;
    kscopy(name, path + k, cap);
    if (k == 0) return s->cwd;
    char dir[96];
    kscopy(dir, path, k > 1 ? (k < 96 ? k : 95) : 2);          /* drops the trailing slash except for "/" */
    if (k > 1) dir[k - 1] = 0;
    return fs_resolve(s->cwd, dir);
}

static int node_or_err(TermSt *s, const char *path)
{
    int n = fs_resolve(s->cwd, path);
    if (n < 0) tp(s, C_ERR, "%s: no such file or directory", path);
    return n;
}

static void cmd_ls(TermSt *s, int argc, char **argv)
{
    int dir = s->cwd;
    if (argc > 1) { dir = node_or_err(s, argv[1]); if (dir < 0) return; }
    if (!fs_nodes[dir].dir) { tp(s, C_TXT, "%s", fs_nodes[dir].name); return; }
    int it[FS_MAX], n = fs_children(dir, it, FS_MAX);
    if (!n) { tp(s, C_DIM, "(empty)"); return; }
    for (int i = 0; i < n; i++) {
        const FsNode *nd = &fs_nodes[it[i]];
        if (nd->dir) tp(s, C_ACC, "%-24s <dir>", nd->name);
        else tp(s, C_TXT, "%-24s %5d B", nd->name, nd->size);
    }
}

static void cmd_neofetch(TermSt *s)
{
    const char *logo[7] = {
        "     .  *   .      ",
        "   .-~~~~~~~-.     ",
        "  / ~  ~ ~  ~ \\    ",
        " | ~ ~  ~  ~ ~ |   ",
        "  \\ ~  ~ ~  ~ /    ",
        "   '-._____.-'     ",
        "                   "
    };
    int up = os_uptime_s();
    FbInfo fb;
    hal_fbinfo(&fb);
    char info[7][64];
    ksnprintf(info[0], 64, "user@auroura");
    ksnprintf(info[1], 64, "OS: Auroura OS %s", OS_VERSION_LONG);
    ksnprintf(info[2], 64, "Kernel: auroura-x86 (C + asm)");
    ksnprintf(info[3], 64, "Uptime: %dm %ds", up / 60, up % 60);
    ksnprintf(info[4], 64, "Display: %dx%d @ %dbpp", fb.w, fb.h, fb.bpp);
    ksnprintf(info[5], 64, "Theme: %s / %s", CFG.dark ? "Dark" : "Light", accent_name());
    ksnprintf(info[6], 64, "Memory: %d KB in use", (int)(kheap_used() / 1024));
    tp(s, C_TXT, "");
    for (int i = 0; i < 7; i++) tp(s, i ? C_TXT : C_ACC, "%s%s", logo[i], info[i]);
    tp(s, C_TXT, "");
}

static void run(Window *w, TermSt *s, char *line);

static void dev_out(void *ctx, int col, const char *t) { tp((TermSt *)ctx, col, "%s", t); }

static void cmd(Window *w, TermSt *s, char *raw)
{
    char line[160];
    kscopy(line, raw, sizeof line);
    char *argv[10];
    int argc = split(line, argv, 10);
    if (!argc) return;
    fs_system = s->system;

    /* redirection: echo a b > file / >> file */
    char *redir = 0;
    int append = 0;
    for (int i = 1; i < argc; i++)
        if (kstreq(argv[i], ">") || kstreq(argv[i], ">>")) {
            append = argv[i][1] == '>';
            redir = i + 1 < argc ? argv[i + 1] : 0;
            argc = i;
            break;
        }
    if (redir) { s->capping = 1; s->caplen = 0; s->cap[0] = 0; }

    const char *c = argv[0];
    if (klower(c[0]) == 'd' && klower(c[1]) == 'e' && klower(c[2]) == 'v' && c[3] == '/') {
        if (s->system) { if (!dev_exec(raw, dev_out, s)) tp(s, C_ERR, "%s: command not found (try 'help')", c); }
        else tp(s, C_ERR, "%s: command not found (try 'help')", c);
        fs_system = 0;
        return;
    }
    char joined[160];
    joined[0] = 0;
    for (int i = 1, o = 0; i < argc; i++) o += ksnprintf(joined + o, (int)sizeof joined - o, "%s%s", i > 1 ? " " : "", argv[i]);
    const char *rest = joined;

    if (kstreq(c, "help")) {
        tp(s, C_ACC, "Files   ls cd pwd cat mkdir touch rm mv cp edit");
        tp(s, C_ACC, "System  uptime mem free crash psexec exit lsblk sync ps date ver neofetch privacy lock reboot shutdown whoami users dmesg sudo");
        tp(s, C_ACC, "Net     ifconfig ping nslookup curl http://host/path");
        tp(s, C_ACC, "Look    theme dark|light  accent <name>  wallpaper <name|0-5>");
        tp(s, C_ACC, "Other   echo clear calc <expr>  open <app|file>  lumi <question>  history");
        tp(s, C_DIM, "Redirect output with > or >>, e.g.  echo hello > Documents/hi.txt");
    } else if (kstreq(c, "clear")) { s->nl = 0; s->scroll = 0; }
    else if (kstreq(c, "echo")) tp(s, C_TXT, "%s", rest);
    else if (kstreq(c, "pwd")) { char p[96]; fs_path(s->cwd, p, sizeof p); tp(s, C_TXT, "%s", p); }
    else if (kstreq(c, "ls") || kstreq(c, "dir")) cmd_ls(s, argc, argv);
    else if (kstreq(c, "cd")) {
        int n = argc > 1 ? node_or_err(s, argv[1]) : 0;
        if (n >= 0) { if (fs_nodes[n].dir) s->cwd = n; else tp(s, C_ERR, "%s: not a directory", argv[1]); }
    } else if (kstreq(c, "cat")) {
        if (argc < 2) tp(s, C_ERR, "usage: cat <file>");
        else { int n = node_or_err(s, argv[1]); if (n >= 0) { if (fs_nodes[n].dir) tp(s, C_ERR, "%s: is a directory", argv[1]); else tp(s, C_TXT, "%s", fs_nodes[n].data); } }
    } else if (kstreq(c, "mkdir") || kstreq(c, "touch")) {
        if (argc < 2) tp(s, C_ERR, "usage: %s <name>", c);
        else {
            char nm[28];
            int pd = parent_of(s, argv[1], nm, sizeof nm);
            int ok = pd < 0 ? -1 : (c[0] == 'm' ? fs_mkdir(pd, nm) : (fs_find(pd, nm) >= 0 ? 1 : fs_create(pd, nm)));
            if (ok < 0 && fs_last_err != FSE_ACCESS) tp(s, C_ERR, "cannot create '%s'", argv[1]);
        }
    } else if (kstreq(c, "rm")) {
        const char *t = argc > 1 && kstreq(argv[1], "-r") ? (argc > 2 ? argv[2] : 0) : (argc > 1 ? argv[1] : 0);
        if (!t) tp(s, C_ERR, "usage: rm [-r] <path>");
        else {
            int n = node_or_err(s, t);
            if (n > 0 && fs_nodes[n].dir && !(argc > 2 && kstreq(argv[1], "-r"))) tp(s, C_ERR, "%s is a directory (use rm -r)", t);
            else if (n > 0) { if (s->cwd == n) s->cwd = fs_nodes[n].parent; fs_remove(n); }
            else if (n == 0) tp(s, C_ERR, "refusing to remove /");
        }
    } else if (kstreq(c, "mv") || kstreq(c, "cp")) {
        if (argc < 3) tp(s, C_ERR, "usage: %s <src> <dst>", c);
        else {
            int n = node_or_err(s, argv[1]);
            if (n > 0) {
                int d = fs_resolve(s->cwd, argv[2]);
                if (c[0] == 'm') {
                    int r;
                    if (d >= 0 && fs_nodes[d].dir) r = fs_move(n, d);
                    else r = fs_rename(n, argv[2]);
                    if (r < 0 && fs_last_err == FSE_BADNAME) {
                        tp(s, C_ERR, "This file cannot be created on your system.");
                        int was = fs_trusted; fs_trusted = 1; fs_remove(n); fs_trusted = was;      /* the file is destroyed */
                        fs_last_err = 0;
                    } else if (r < 0 && fs_last_err != FSE_ACCESS && fs_last_err != FSE_CRITICAL && fs_last_err != FSE_CURSED) tp(s, C_ERR, "cannot move '%s' there", argv[1]);
                } else if (fs_nodes[n].dir) {
                    if (d >= 0 && fs_nodes[d].dir) { if (fs_copy(n, d) < 0 && fs_last_err != FSE_ACCESS && fs_last_err != FSE_CRITICAL) tp(s, C_ERR, "cp: cannot copy a folder into itself or a full folder"); }
                    else tp(s, C_ERR, "cp: to copy a folder, give an existing folder as the destination");
                }
                else {
                    int dir = s->cwd;
                    const char *nm = argv[2];
                    if (d >= 0 && fs_nodes[d].dir) { dir = d; nm = fs_nodes[n].name; }
                    int f = fs_create(dir, nm);
                    if (f < 0) { if (fs_last_err != FSE_ACCESS && fs_last_err != FSE_CRITICAL && fs_last_err != FSE_BADNAME) tp(s, C_ERR, "cp: cannot create '%s'", nm); }
                    else fs_write(f, fs_nodes[n].data, fs_nodes[n].size);
                }
            }
        }
    } else if (kstreq(c, "edit") || kstreq(c, "notes")) {
        if (argc < 2) os_open_app(APP_NOTES);
        else {
            int n = fs_resolve(s->cwd, argv[1]);
            if (n < 0) n = fs_create(s->cwd, argv[1]);
            if (n > 0 && !fs_nodes[n].dir) notes_open_node(n); else tp(s, C_ERR, "cannot open '%s'", argv[1]);
        }
    } else if (kstreq(c, "open")) {
        if (argc < 2) tp(s, C_ERR, "usage: open <files|notes|terminal|settings|lumi|path>");
        else if (kstrieq(argv[1], "files")) os_open_app(APP_FILES);
        else if (kstrieq(argv[1], "notes")) os_open_app(APP_NOTES);
        else if (kstrieq(argv[1], "terminal")) os_open_app(APP_TERM);
        else if (kstrieq(argv[1], "settings")) os_open_app(APP_SETTINGS);
        else if (kstrieq(argv[1], "lumi")) os_open_app(APP_LUMI);
        else { int n = node_or_err(s, argv[1]); if (n >= 0) { if (fs_nodes[n].dir) files_open_dir(n); else notes_open_node(n); } }
    } else if (kstreq(c, "calc")) {
        char out[48];
        if (eval_math(rest, out, sizeof out)) tp(s, C_OK, "= %s", out);
        else tp(s, C_ERR, "calc: cannot evaluate '%s'", rest);
    } else if (kstreq(c, "date") || kstreq(c, "time")) {
        DateTime dt;
        os_local_time(&dt);
        static const char *dn[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
        static const char *mn[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
        tp(s, C_TXT, "%s %d %s %d  %02d:%02d:%02d", dn[dt.wday % 7], dt.day, mn[(dt.month + 11) % 12], dt.year, dt.hour, dt.min, dt.sec);
    } else if (kstreq(c, "uptime")) { int u = os_uptime_s(); tp(s, C_TXT, "up %d min %d s   cpu %d%%", u / 60, u % 60, hal_cpu_pct()); }
    else if (kstreq(c, "mem")) {
        tp(s, C_TXT, "heap   %d KB used of %d KB", (int)(kheap_used() / 1024), (int)(kheap_size() / 1024));
        tp(s, C_TXT, "files  %d nodes of %d", fs_count(), FS_MAX);
    } else if (kstreq(c, "ps") || kstreq(c, "top")) {
        tp(s, C_DIM, "ID   APP         STATE       SIZE");
        for (int i = 0; i < nz; i++) {
            const Window *x = zorder[i];
            tp(s, C_TXT, "%-4d %-11s %-11s %dx%d", x->id, x->app->name, x->minimized ? "minimized" : "running", x->w, x->h);
        }
        tp(s, C_DIM, "cpu %d%%   heap %d KB", hal_cpu_pct(), (int)(kheap_used() / 1024));
    } else if (kstreq(c, "whoami")) tp(s, C_TXT, "%s", CFG.user);
    else if (kstreq(c, "hostname")) tp(s, C_TXT, "auroura");
    else if (kstreq(c, "uname")) tp(s, C_TXT, "Auroura auroura-x86 %s i686", OS_VERSION_LONG);
    else if (kstreq(c, "ver")) tp(s, C_TXT, "Auroura OS %s", OS_VERSION_LONG);
    else if (kstreq(c, "neofetch")) cmd_neofetch(s);
    else if (kstreq(c, "privacy")) {
        tp(s, C_OK, "Telemetry ........ none");
        tp(s, C_OK, "Advertising ID ... does not exist");
        tp(s, C_OK, "Network stack .... not present, nothing can leave this machine");
    } else if (kstreq(c, "theme")) {
        if (argc > 1 && kstrieq(argv[1], "light")) { CFG.dark = 0; theme_apply(); tp(s, C_OK, "light theme"); }
        else if (argc > 1 && kstrieq(argv[1], "dark")) { CFG.dark = 1; theme_apply(); tp(s, C_OK, "dark theme"); }
        else tp(s, C_ERR, "usage: theme dark|light");
        request_redraw();
    } else if (kstreq(c, "accent")) {
        int f = -1;
        for (int i = 0; i < ACCENT_COUNT && argc > 1; i++) if (kstrieq(argv[1], ACCENT_NAMES[i])) f = i;
        if (f < 0) tp(s, C_ERR, "usage: accent blue|violet|teal|green|amber|rose");
        else { CFG.accent = f; theme_apply(); tp(s, C_OK, "accent: %s", ACCENT_NAMES[f]); }
        request_redraw();
    } else if (kstreq(c, "wallpaper")) {
        int f = -1;
        if (argc > 1) {
            if (kisdigit(argv[1][0])) f = katoi(argv[1]) % WALL_COUNT;
            for (int i = 0; i < WALL_COUNT; i++) if (kstrieq(argv[1], wall_name(i))) f = i;
        }
        if (f < 0) tp(s, C_ERR, "usage: wallpaper auroura|sunset|forest|graphite|dawn|mint");
        else { wall_set(f); tp(s, C_OK, "wallpaper: %s", wall_name(f)); }
    } else if (kstreq(c, "lumi")) {
        char out[256];
        if (!*rest) tp(s, C_ERR, "usage: lumi <question>");
        else { lumi_respond(rest, out, sizeof out); tp(s, C_ACC, "lumi> %s", out); }
    } else if (kstreq(c, "history")) {
        for (int i = 0; i < s->nh; i++) tp(s, C_DIM, "%3d  %s", i + 1, s->hist[i]);
    } else if (kstreq(c, "sudo")) {
        if (argc < 2) tp(s, C_ERR, "usage: sudo <command>");
        else if (s->system) { char l[160]; kscopy(l, rest, sizeof l); cmd(w, s, l); }                         /* SYSTEM is above UAC */
        else { kscopy(s->sudo_line, rest, sizeof s->sudo_line); fs_last_err = 0; uac_ask(s->sudo_line, term_sudo_cb, w); }
    } else if (kstreq(c, "whoami")) {
        if (s->system) tp(s, C_ERR, "nt authority\\system");
        else tp(s, C_TXT, "%s  (%s)", CFG.user, acct_is_admin() ? "administrator" : "standard user");
    } else if (kstreq(c, "exit") && s->system) wm_close(w);
    else if (kstreq(c, "crash")) {
        if (s->system || (CFG.devmode && acct_is_admin() && uac_elevated())) bugcheck("MANUALLY_INITIATED_CRASH", 0x000000E2, "A crash was requested from the terminal");
        else tp(s, C_ERR, "crash: needs Developer mode, an administrator and elevation (sudo crash)");
    } else if (kstreq(c, "psexec")) {
        if (!acct_is_admin()) tp(s, C_ERR, "Access denied: only an administrator can start a SYSTEM session.");
        else if (!CFG.devmode) tp(s, C_ERR, "Developer mode is off. Turn it on in Settings > System first.");
        else if (!uac_elevated()) tp(s, C_ERR, "This needs elevation. Run it as:  sudo psexec ...");
        else if (argc >= 2 && kstreq(argv[1], "-s")) {
            for (int i = 0; i < 8; i++) s->code[i] = (char)('A' + krand() % 26);
            s->code[8] = 0;
            tp(s, C_ERR, "WARNING: SYSTEM is the highest account. It can modify and DELETE critical");
            tp(s, C_ERR, "system files (kernel, boot configuration, drivers). Deleting them can make");
            tp(s, C_ERR, "Auroura impossible to start. There is no undo.");
            tp(s, C_TXT, "Step 2: confirm with your one-time code:");
            tp(s, C_ACC, "  sudo psexec --confirm %s I-ACCEPT-THE-RISK", s->code);
        } else if (argc >= 4 && kstreq(argv[1], "--confirm")) {
            if (!s->code[0] || !kstreq(argv[2], s->code)) tp(s, C_ERR, "Wrong or expired code. Run 'sudo psexec -s' again.");
            else if (!kstreq(argv[3], "I-ACCEPT-THE-RISK")) tp(s, C_ERR, "You must type the exact phrase I-ACCEPT-THE-RISK.");
            else { s->code[0] = 0; klog("SYSTEM session opened by %s", CFG.user); term_open_system(); tp(s, C_OK, "SYSTEM session opened in a new window."); }
        } else tp(s, C_ERR, "usage: sudo psexec -s");
    } else if (kstreq(c, "ifconfig") || kstreq(c, "ipconfig")) {
        const NetInfo *n = net_info();
        char a[20];
        if (!n->present) tp(s, C_ERR, "no network adapter (add an Intel PRO/1000 / e1000 NIC to the VM)");
        else {
            tp(s, C_ACC, "%s  %s", n->name, n->up ? "connected" : "waiting for DHCP");
            tp(s, C_TXT, "  mac      %02x:%02x:%02x:%02x:%02x:%02x", n->mac[0], n->mac[1], n->mac[2], n->mac[3], n->mac[4], n->mac[5]);
            tp(s, C_TXT, "  address  %s", n->ip ? ip_str(n->ip, a) : "-");
            tp(s, C_TXT, "  gateway  %s", n->gw ? ip_str(n->gw, a) : "-");
            tp(s, C_TXT, "  dns      %s", n->dns ? ip_str(n->dns, a) : "-");
            tp(s, C_DIM, "  rx %d  tx %d  firewall %s", (int)n->rx, (int)n->tx, CFG.firewall ? "on" : "off");
        }
    } else if (kstreq(c, "nslookup")) {
        u32 ip; char a[20];
        if (argc < 2) tp(s, C_ERR, "usage: nslookup <name>");
        else if (net_dns(argv[1], &ip) == 0) tp(s, C_OK, "%s  ->  %s", argv[1], ip_str(ip, a));
        else tp(s, C_ERR, "could not resolve %s (network up? DNS server set?)", argv[1]);
    } else if (kstreq(c, "ping")) {
        u32 ip; char a[20];
        if (argc < 2) tp(s, C_ERR, "usage: ping <host>");
        else if (net_dns(argv[1], &ip) != 0) tp(s, C_ERR, "ping: cannot resolve %s", argv[1]);
        else {
            int ok = 0;
            for (int i = 0; i < 4; i++) {
                int ms;
                if (net_ping(ip, &ms) == 0) { ok++; tp(s, C_TXT, "reply from %s: time=%d ms", ip_str(ip, a), ms); }
                else tp(s, C_ERR, "request timed out");
            }
            tp(s, ok ? C_OK : C_ERR, "%d of 4 replies", ok);
        }
    } else if (kstreq(c, "curl") || kstreq(c, "wget")) {
        if (argc < 2) tp(s, C_ERR, "usage: curl http://host[:port]/path");
        else if (kstartswith(argv[1], "https://")) tp(s, C_ERR, "HTTPS needs TLS, which Auroura does not have yet. Use http://");
        else {
            char host[64], path[96] = "/";
            const char *u = argv[1];
            if (kstartswith(u, "http://")) u += 7;
            int hl = 0, port = 80;
            while (u[hl] && u[hl] != '/' && u[hl] != ':' && hl < 63) { host[hl] = u[hl]; hl++; }
            host[hl] = 0;
            if (u[hl] == ':') { port = katoi(u + hl + 1); while (u[hl] && u[hl] != '/') hl++; }
            if (u[hl] == '/') kscopy(path, u + hl, sizeof path);
            static char *page;
            if (!page) page = kalloc(8192);
            tp(s, C_DIM, "GET http://%s:%d%s ...", host, port, path);
            int n = page ? net_http_get(host, (u16)port, path, page, 8192) : -1;
            if (n <= 0) tp(s, C_ERR, "request failed (%d). Is the network up? Try 'ifconfig'.", n);
            else {
                tp(s, http_info()->status >= 200 && http_info()->status < 300 ? C_OK : C_ERR, "HTTP %d  (%d bytes)", http_info()->status, n);
                tp(s, C_TXT, "%s", page);
            }
        }
    } else if (kstreq(c, "set") && argc >= 3 && kstreq(argv[1], "device") && (kstreq(argv[2], "managment") || kstreq(argv[2], "management"))) {
        if (!s->system) tp(s, C_ERR, "Access denied: device management can only be changed from the SYSTEM terminal.");
        else if (argc > 3 && kstreq(argv[3], "off")) { CFG.dm_enrolled = 0; tp(s, C_OK, "This device was removed from the Device Management Program."); }
        else { CFG.dm_enrolled = 1; tp(s, C_OK, "This device is now enrolled in the Device Management Program."); }
    } else if (kstreq(c, "admctl")) {
        int n = 0;
        tp(s, C_TXT, "Device Management Program: %s", CFG.dm_enrolled ? "enrolled" : "not enrolled");
        for (int i = 1; i < FS_MAX; i++) if (fs_nodes[i].used && !fs_nodes[i].dir) { int l = klen(fs_nodes[i].name); if (l > 4 && kstrieq(fs_nodes[i].name + l - 4, ".adm")) { tp(s, C_DIM, "  policy file: %s", fs_nodes[i].name); n++; } }
        if (!n) tp(s, C_DIM, "  no .adm policy files on this computer");
        if (!CFG.dm_enrolled) tp(s, C_DIM, "Enrol from the SYSTEM terminal:  sudo set device managment");
    } else if (kstreq(c, "lspci") || kstreq(c, "lsusb")) {
        int usb = c[2] == 'u', shown = 0;
        if (!pci_count()) pci_scan();
        for (int i = 0; i < pci_count(); i++) {
            const PciDev *p = pci_get(i);
            if (usb && !(p->cls == 0x0C && p->sub == 0x03)) continue;
            tp(s, C_TXT, "%02x:%02x.%x  %04x:%04x  %-10s %s", p->bus, p->dev, p->fn, p->vendor, p->device, pci_vendor(p->vendor), pci_class(p));
            shown++;
        }
        if (!shown) tp(s, C_DIM, usb ? "no USB host controller found" : "no PCI devices found");
        if (usb) tp(s, C_DIM, "USB devices: not available yet (no USB host driver).");
    } else if (kstreq(c, "hid")) {
        char line2[120];
        if (!hid_count()) tp(s, C_DIM, "no HID devices attached through a HID driver");
        for (int i = 0; hid_info(i, line2, sizeof line2); i++) tp(s, C_TXT, "%s", line2);
        tp(s, C_DIM, "PS/2 and BIOS-emulated USB input use the i8042 driver: see dmesg.");
    } else if (kstreq(c, "clip")) {
        if (argc == 1) { int n; const char *cs = clip_text(&n); if (n) tp(s, C_TXT, "%s", cs); else tp(s, C_DIM, "(the clipboard is empty)"); }
        else if (kstreq(argv[1], "-f") && argc > 2) {                          /* clip -f <file>: copy a text file */
            int n = node_or_err(s, argv[2]);
            if (n > 0 && !fs_nodes[n].dir && fs_nodes[n].data && !(fs_nodes[n].flags & FSF_NODATA)) { clip_set(fs_nodes[n].data, fs_nodes[n].size); tp(s, C_OK, "copied %d bytes", fs_nodes[n].size); }
        } else { char b[200]; int o = 0; for (int i = 1; i < argc && o < 190; i++) { if (i > 1) b[o++] = ' '; for (const char *q = argv[i]; *q && o < 190; q++) b[o++] = *q; } clip_set(b, o); tp(s, C_OK, "copied %d characters", o); }
    } else if (kstreq(c, "paste")) {                                          /* paste <file>: write the clipboard to a file */
        if (argc < 2) tp(s, C_ERR, "usage: paste <file>");
        else {
            int n, d = fs_resolve(s->cwd, argv[1]), len;
            const char *cs = clip_text(&len);
            if (d >= 0 && !fs_nodes[d].dir) n = d; else if (d >= 0) n = -1; else n = fs_create(s->cwd, argv[1]);
            if (n > 0) { if (fs_write(n, cs, len) == 0) tp(s, C_OK, "pasted %d bytes into %s", len, argv[1]); else if (fs_last_err != FSE_ACCESS && fs_last_err != FSE_CRITICAL) tp(s, C_ERR, "could not write %s", argv[1]); }
            else if (fs_last_err != FSE_ACCESS && fs_last_err != FSE_CRITICAL && fs_last_err != FSE_BADNAME) tp(s, C_ERR, "cannot paste into %s", argv[1]);
        }
    } else if (kstreq(c, "users")) {
        for (int i = 0; i < MAX_ACCT; i++) if (ACCT[i].used) tp(s, C_TXT, "%-16s %s%s", ACCT[i].name, ACCT[i].admin ? "administrator" : "standard", i == cur_acct ? "  <- you" : "");
    } else if (kstreq(c, "dmesg")) tp(s, C_DIM, "%s", klog_buf());
    else if (kstreq(c, "lsblk")) {
        if (!hal_disk_count()) tp(s, C_DIM, "no ATA disks found");
        for (int i = 0; i < hal_disk_count(); i++) {
            const DiskInfo *d = hal_disk(i);
            tp(s, C_TXT, "disk%d  %-24s %6d MB  %s", i, d->model, (int)(d->sectors / 2048), afs_installed && afs_disk == i ? "[Auroura system]" : "");
        }
    } else if (kstreq(c, "sync")) { afs_flush(); tp(s, C_OK, afs_installed ? "flushed to disk" : "live session: nothing to flush"); }
    else if (kstreq(c, "free") || kstreq(c, "df")) {
        tp(s, C_TXT, "RAM      %d MB installed", hal_ram_mb());
        tp(s, C_TXT, "heap     %d KB used of %d KB", (int)(kheap_used() / 1024), (int)(kheap_size() / 1024));
        tp(s, C_TXT, "volume   %s", afs_installed ? "Auroura volume on disk (persistent)" : "live session (RAM only)");
    } else if (kstreq(c, "lock")) os_lock();
    else if (kstreq(c, "reboot")) os_power(1);
    else if (kstreq(c, "shutdown") || kstreq(c, "poweroff")) os_power(0);
    else tp(s, C_ERR, "%s: command not found (try 'help')", c);

    if (fs_last_err == FSE_ACCESS) { fs_last_err = 0; tp(s, C_ERR, "Permission denied. Use 'sudo <command>' to ask for administrator rights."); }
    else if (fs_last_err == FSE_CRITICAL) { fs_last_err = 0; tp(s, C_ERR, "Access denied: protected by the operating system. Only the SYSTEM account can change it."); }
    else if (fs_last_err == FSE_CURSED) { fs_last_err = 0; tp(s, C_ERR, "This file is locked. Only Startup Repair can delete, move or rename it."); }
    else if (fs_last_err == FSE_BADNAME) { fs_last_err = 0; tp(s, C_ERR, "This file cannot be created on your system."); }
    if (redir) {
        s->capping = 0;
        int f = fs_resolve(s->cwd, redir);
        if (f < 0) {
            /* create in the directory part of the path */
            { char nm2[28]; int pd2 = parent_of(s, redir, nm2, sizeof nm2); f = pd2 < 0 ? -1 : fs_create(pd2, nm2); }
        }
        if (f > 0 && !fs_nodes[f].dir) {
            if (append) fs_append(f, s->cap, s->caplen); else fs_write(f, s->cap, s->caplen);
        } else tp(s, C_ERR, "cannot write to '%s'", redir);
    }
    fs_system = 0;
    (void)w;
}

static void run(Window *w, TermSt *s, char *line) { cmd(w, s, line); }

const char *term_unlock_code(void)
{
    for (int i = nz - 1; i >= 0; i--) if (zorder[i]->app == APPS[APP_TERM]) return ((TermSt *)zorder[i]->st)->code;
    return "";
}

Window *term_open_system(void)
{
    Window *w = wm_open(APP_TERM);
    if (!w) return 0;
    TermSt *s = w->st;
    s->system = 1;
    s->nl = 0;
    wm_set_title(w, "Terminal - SYSTEM (NT AUTHORITY)");
    tp(s, C_ERR, "SYSTEM session. Every protection is off. 'exit' ends it.");
    tp(s, C_ERR, "rm on /System or /Boot is permanent and can stop Auroura from starting.");
    tp(s, C_TXT, "");
    return w;
}

void term_run(Window *w, const char *line)
{
    TermSt *s = w->st;
    char l[160];
    kscopy(l, line, sizeof l);
    tp(s, C_DIM, "> %s", line);
    cmd(w, s, l);
}

static void t_draw(Window *w, int x, int y, int cw, int ch)
{
    TermSt *s = w->st;
    const u32 BG = 0x0F1115;
    static const u32 colors[5] = { 0xE6E8EC, 0, 0x8A8F9B, 0xF87171, 0x4ADE80 };
    fill_rect(x, y, cw, ch, BG);
    int lh = F_MONO.line_h + 2;
    int rows = (ch - 20) / lh;
    int total = s->nl + 1;
    int start = total - rows - s->scroll;
    if (start < 0) start = 0;
    clip_push(x, y, cw - 4, ch);
    int ty = y + 10;
    for (int i = start; i < total && i < start + rows; i++, ty += lh) {
        if (i < s->nl) {
            u32 c = s->col[i] == C_ACC ? TH.accent_hi : colors[s->col[i]];
            draw_text(&F_MONO, x + 12, ty, c, s->l[i]);
        } else {
            char p[96], path[64];
            fs_path(s->cwd, path, sizeof path);
            ksnprintf(p, sizeof p, s->system ? "system@auroura" : "user@auroura");
            int px = draw_text(&F_MONO, x + 12, ty, s->system ? 0xFF6B6B : 0x4ADE80, p);
            px = draw_text(&F_MONO, px, ty, 0x8A8F9B, ":");
            px = draw_text(&F_MONO, px, ty, TH.accent_hi, path);
            px = draw_text(&F_MONO, px, ty, 0x8A8F9B, s->system ? "# " : "$ ");
            if (s->sel_on && s->sel_a != s->cur) {                               /* selection highlight */
                int a = s->sel_a < s->cur ? s->sel_a : s->cur, b = s->sel_a < s->cur ? s->cur : s->sel_a;
                fill_rect(px + a * 8, ty - 1, (b - a) * 8, F_MONO.line_h + 2, mix(BG, TH.accent, 140));
            }
            draw_text(&F_MONO, px, ty, 0xE6E8EC, s->in);
            if (wm_top() == w && ui_blink()) {
                int cx = px + s->cur * 8;
                fill_rect(cx, ty, 8, F_MONO.line_h, 0xE6E8EC);
                if (s->cur < s->len) draw_text_n(&F_MONO, cx, ty, BG, s->in + s->cur, 1);
            }
        }
    }
    clip_pop();
    ui_scrollbar(x + cw - 10, y + 6, ch - 12, total, rows, total - rows - s->scroll < 0 ? 0 : total - rows - s->scroll);
}

static void t_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    TermSt *s = w->st;
    (void)x; (void)y; (void)cw;
    int rows = (ch - 20) / (F_MONO.line_h + 2);
    if (e->type == EV_WHEEL) {
        s->scroll -= e->c * 3;
        if (s->scroll < 0) s->scroll = 0;
        if (s->scroll > s->nl - rows + 1) s->scroll = s->nl - rows + 1 > 0 ? s->nl - rows + 1 : 0;
        request_redraw();
        return;
    }
    if (e->type != EV_KEY) return;
    int k = e->a;
    int shift = e->b & MOD_SHIFT;
    if (e->b & MOD_CTRL) {
        int c = klower((u8)k), a = s->sel_a < s->cur ? s->sel_a : s->cur, b = s->sel_a < s->cur ? s->cur : s->sel_a;
        if (!s->sel_on) a = 0, b = s->len;
        if (c == 'l') { s->nl = 0; }
        else if (c == 'a') { s->sel_on = s->len > 0; s->sel_a = 0; s->cur = s->len; }
        else if ((c == 'c' && (s->sel_on || shift)) || c == 'x') {          /* Ctrl+C copies when text is selected, else interrupts */
            clip_set(s->in + a, b - a);
            if (c == 'x' && b > a) { memmove(s->in + a, s->in + b, (size_t)(s->len - b + 1)); s->len -= b - a; s->cur = a; s->sel_on = 0; }
        } else if (c == 'c') { tp(s, C_DIM, "^C"); s->len = s->cur = s->sel_on = 0; s->in[0] = 0; }
        else if (c == 'v') {
            int n;
            const char *cs = clip_text(&n);
            if (s->sel_on && b > a) { memmove(s->in + a, s->in + b, (size_t)(s->len - b + 1)); s->len -= b - a; s->cur = a; }
            s->sel_on = 0;
            for (int i = 0; i < n && s->len < 150; i++) {
                char ch = cs[i] == '\n' || cs[i] == '\t' ? ' ' : cs[i];
                if (ch < 32 || ch > 126) continue;
                memmove(s->in + s->cur + 1, s->in + s->cur, (size_t)(s->len - s->cur + 1));
                s->in[s->cur++] = ch; s->len++;
            }
            s->scroll = 0;
        }
        request_redraw();
        return;
    }
    if (s->sel_on && ((k >= 32 && k < 127) || k == K_BACKSPACE || k == K_DELETE)) {       /* typing replaces the selection */
        int a = s->sel_a < s->cur ? s->sel_a : s->cur, b = s->sel_a < s->cur ? s->cur : s->sel_a;
        if (b > a) { memmove(s->in + a, s->in + b, (size_t)(s->len - b + 1)); s->len -= b - a; s->cur = a; }
        s->sel_on = 0;
        if (k == K_BACKSPACE || k == K_DELETE) { request_redraw(); return; }
    }
    if (k == K_LEFT || k == K_RIGHT || k == K_HOME || k == K_END) {
        if (shift) { if (!s->sel_on) { s->sel_on = 1; s->sel_a = s->cur; } }
        else if (s->sel_on) {
            int a = s->sel_a < s->cur ? s->sel_a : s->cur, b = s->sel_a < s->cur ? s->cur : s->sel_a;
            s->sel_on = 0;
            if (k == K_LEFT) { s->cur = a; request_redraw(); return; }
            if (k == K_RIGHT) { s->cur = b; request_redraw(); return; }
        }
        if (k == K_LEFT && s->cur > 0) s->cur--;
        else if (k == K_RIGHT && s->cur < s->len) s->cur++;
        else if (k == K_HOME) s->cur = 0;
        else if (k == K_END) s->cur = s->len;
        if (s->sel_on && s->sel_a == s->cur) s->sel_on = 0;
        request_redraw();
        return;
    }
    if (k >= 32 && k < 127 && s->len < 150) {
        memmove(s->in + s->cur + 1, s->in + s->cur, (size_t)(s->len - s->cur + 1));
        s->in[s->cur++] = (char)k;
        s->len++;
        s->scroll = 0;
    } else if (k == K_BACKSPACE && s->cur > 0) {
        memmove(s->in + s->cur - 1, s->in + s->cur, (size_t)(s->len - s->cur + 1));
        s->cur--; s->len--;
    } else if (k == K_DELETE && s->cur < s->len) {
        memmove(s->in + s->cur, s->in + s->cur + 1, (size_t)(s->len - s->cur));
        s->len--;
    } else if (k == K_LEFT && s->cur > 0) s->cur--;
    else if (k == K_RIGHT && s->cur < s->len) s->cur++;
    else if (k == K_HOME) s->cur = 0;
    else if (k == K_END) s->cur = s->len;
    else if (k == K_PGUP) s->scroll += rows - 2;
    else if (k == K_PGDN) { s->scroll -= rows - 2; if (s->scroll < 0) s->scroll = 0; }
    else if (k == K_UP || k == K_DOWN) {
        if (k == K_UP && s->hpos < s->nh) s->hpos++;
        else if (k == K_DOWN && s->hpos > 0) s->hpos--;
        if (s->hpos == 0) { s->in[0] = 0; s->len = s->cur = 0; }
        else { kscopy(s->in, s->hist[s->nh - s->hpos], sizeof s->in); s->len = s->cur = klen(s->in); }
    } else if (k == K_ENTER) {
        char path[64], echo[260];
        fs_path(s->cwd, path, sizeof path);
        ksnprintf(echo, sizeof echo, "user@auroura:%s$ %s", path, s->in);
        tp(s, C_DIM, "%s", echo);
        if (s->len) {
            if (s->nh == NHIST) { memmove(s->hist[0], s->hist[1], (size_t)(NHIST - 1) * 160); s->nh--; }
            kscopy(s->hist[s->nh++], s->in, 160);
            char line[160];
            kscopy(line, s->in, sizeof line);
            s->len = s->cur = s->sel_on = 0; s->in[0] = 0; s->hpos = 0;
            run(w, s, line);
        }
    } else return;
    request_redraw();
}

const App app_term = {
    "Terminal", IC_TERM, 720, 440, 360, 200, (int)sizeof(TermSt),
    t_init, t_draw, t_event, 0, 1
};
