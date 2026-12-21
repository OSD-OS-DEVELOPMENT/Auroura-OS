/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Lumi: a tiny on-device assistant.
 *
 * Honest description: this is a rule-based intent engine, not a neural model.
 * It runs entirely locally, keeps nothing after shutdown, and can drive the OS
 * (open apps, change theme, create notes, find files, do maths).
 */
#include "aurora.h"

/* ------------------------------------------------------------ calculator */
typedef struct { const char *p; int err; } Pz;

static void skipsp(Pz *z) { while (*z->p == ' ') z->p++; }
static s32 p_expr(Pz *z);

static s32 p_atom(Pz *z)
{
    skipsp(z);
    if (*z->p == '(') {
        z->p++;
        s32 v = p_expr(z);
        skipsp(z);
        if (*z->p == ')') z->p++; else z->err = 1;
        return v;
    }
    if (*z->p == '-') { z->p++; return -p_atom(z); }
    if (*z->p == '+') { z->p++; return p_atom(z); }
    if (!kisdigit(*z->p) && *z->p != '.') { z->err = 1; return 0; }
    s32 ip = 0;
    int nd = 0;
    while (kisdigit(*z->p)) { ip = ip * 10 + (*z->p++ - '0'); if (++nd > 6) { z->err = 1; return 0; } }
    s32 fp = 0, scale = 100;
    if (*z->p == '.') {
        z->p++;
        while (kisdigit(*z->p)) { if (scale) { fp += (*z->p - '0') * scale; scale /= 10; } z->p++; }
    }
    return ip * 1000 + fp;
}

static s32 p_term(Pz *z)
{
    s32 v = p_atom(z);
    for (;;) {
        skipsp(z);
        if (*z->p == '*') { z->p++; v = muldiv(v, p_atom(z), 1000); }
        else if (*z->p == '/') {
            z->p++;
            s32 d = p_atom(z);
            if (!d) { z->err = 1; return 0; }
            v = muldiv(v, 1000, d);
        } else return v;
    }
}

static s32 p_expr(Pz *z)
{
    s32 v = p_term(z);
    for (;;) {
        skipsp(z);
        if (*z->p == '+') { z->p++; v += p_term(z); }
        else if (*z->p == '-') { z->p++; v -= p_term(z); }
        else return v;
    }
}

int eval_math(const char *s, char *out, int cap)
{
    Pz z = { s, 0 };
    s32 v = p_expr(&z);
    skipsp(&z);
    while (*z.p == '?' || *z.p == '=' || *z.p == '.' || *z.p == ' ') z.p++;
    if (z.err || *z.p) return 0;
    int neg = v < 0;
    u32 a = neg ? (u32)(-v) : (u32)v;
    int ip = (int)(a / 1000), fp = (int)(a % 1000);
    if (!fp) ksnprintf(out, cap, "%s%d", neg ? "-" : "", ip);
    else {
        char f[8];
        ksnprintf(f, sizeof f, "%03d", fp);
        int l = 3;
        while (l > 1 && f[l - 1] == '0') l--;
        f[l] = 0;
        ksnprintf(out, cap, "%s%d.%s", neg ? "-" : "", ip, f);
    }
    return 1;
}

/* --------------------------------------------------------------- engine */
static int has(const char *s, const char *sub) { return kstrcasestr(s, sub) != 0; }

static int hasw(const char *s, const char *w)
{
    int n = klen(w);
    for (const char *p = s; (p = kstrcasestr(p, w)); p++) {
        int before = p == s || !kisalpha(p[-1]);
        int after = !kisalpha(p[n]);
        if (before && after) return 1;
    }
    return 0;
}

static void first_name(char *out, int cap)
{
    int i = 0;
    while (CFG.user[i] && CFG.user[i] != ' ' && i < cap - 1) { out[i] = CFG.user[i]; i++; }
    out[i] = 0;
}

static const struct { const char *kw; int app; } APPKW[] = {
    { "file", APP_FILES }, { "explorer", APP_FILES }, { "note", APP_NOTES }, { "editor", APP_NOTES },
    { "terminal", APP_TERM }, { "shell", APP_TERM }, { "console", APP_TERM }, { "setting", APP_SETTINGS },
    { "preference", APP_SETTINGS }, { "lumi", APP_LUMI }, { "store", APP_STORE }, { "astro", APP_STORE },
    { "calculator", APP_CALC }, { "paint", APP_PAINT }, { "draw", APP_PAINT }, { "monitor", APP_MONITOR },
    { "task manager", APP_MONITOR }, { "clock", APP_CLOCK }, { "stopwatch", APP_CLOCK }, { "calendar", APP_CALENDAR }, { "2048", APP_2048 }, { "minesweeper", APP_MINES }, { "mines", APP_MINES }, { "tic tac toe", APP_TTT }, { "tictactoe", APP_TTT }, { "pomodoro", APP_POMO }, { "focus", APP_POMO }, { "converter", APP_CONV }, { "unit converter", APP_CONV }, { "todo", APP_TASKS }, { "tasks", APP_TASKS }, { "snake", APP_SNAKE }, { "game", APP_SNAKE }
};

static void replace_math_words(const char *in, char *out, int cap)
{
    static const struct { const char *w, *s; } R[] = {
        { " multiplied by ", " * " }, { " divided by ", " / " }, { " plus ", " + " },
        { " minus ", " - " }, { " times ", " * " }, { " over ", " / " }
    };
    int o = 0;
    for (const char *p = in; *p && o < cap - 1;) {
        int done = 0;
        for (int r = 0; r < 6 && !done; r++) {
            int l = klen(R[r].w);
            int match = 1;
            for (int i = 0; i < l; i++) if (klower(p[i]) != R[r].w[i]) { match = 0; break; }
            if (match) {
                for (const char *q = R[r].s; *q && o < cap - 1; q++) out[o++] = *q;
                p += l; done = 1;
            }
        }
        if (!done) out[o++] = *p++;
    }
    out[o] = 0;
}

static int try_math(const char *in, char *out, int cap)
{
    char m[200];
    replace_math_words(in, m, sizeof m);
    int op = 0;
    for (const char *p = m; *p; p++) if (*p == '+' || *p == '*' || *p == '/' || *p == '(' || (*p == '-' && p > m && kisdigit(p[-1] == ' ' ? p[-2] : p[-1]))) op = 1;
    if (!op) return 0;
    const char *p = m;
    while (*p && !(kisdigit(*p) || *p == '(' || *p == '.' || (*p == '-' && (kisdigit(p[1]) || p[1] == '(')))) p++;
    if (!*p) return 0;
    char r[48];
    if (!eval_math(p, r, sizeof r)) return 0;
    char expr[100];
    int n = 0;
    for (; p[n] && n < 90; n++) expr[n] = p[n];
    while (n > 0 && (expr[n - 1] == '?' || expr[n - 1] == '=' || expr[n - 1] == ' ' || expr[n - 1] == '.')) n--;
    expr[n] = 0;
    ksnprintf(out, cap, "%s = %s", expr, r);
    return 1;
}

static int find_files(const char *q, int *res, int max)
{
    int n = 0;
    for (int i = 1; i < FS_MAX && n < max; i++)
        if (fs_nodes[i].used && has(fs_nodes[i].name, q)) res[n++] = i;
    return n;
}

static const char *JOKES[] = {
    "Why did the kernel go to therapy? Too many unresolved interrupts.",
    "I would tell you a UDP joke, but you might not get it.",
    "There are 10 kinds of people: those who know binary and those who don't.",
    "A segfault walks into a bar. Nobody remembers what happened next."
};

static void clock_text(char *out, int cap)
{
    DateTime dt;
    os_local_time(&dt);
    os_fmt_time(out, cap, &dt, 0);
}


/* ------------------------------------------------- context, fuzzy matching, units, timers */
static int ctx_node = -1;           /* last file Lumi found or opened ("open it") */
static int ctx_app = -1;            /* last app Lumi opened */
char lumi_sug[3][32];               /* follow-up suggestion chips for the UI */

static void sug(const char *a, const char *b, const char *c)
{
    kscopy(lumi_sug[0], a, 32); kscopy(lumi_sug[1], b, 32); kscopy(lumi_sug[2], c, 32);
}

static int lev(const char *a, int al, const char *b, int bl)
{
    if (al > 20 || bl > 20) return 99;
    int d[21][21];
    for (int i = 0; i <= al; i++) d[i][0] = i;
    for (int j = 0; j <= bl; j++) d[0][j] = j;
    for (int i = 1; i <= al; i++)
        for (int j = 1; j <= bl; j++) {
            int c = d[i - 1][j - 1] + (a[i - 1] != b[j - 1]);
            if (d[i - 1][j] + 1 < c) c = d[i - 1][j] + 1;
            if (d[i][j - 1] + 1 < c) c = d[i][j - 1] + 1;
            d[i][j] = c;
        }
    return d[al][bl];
}

/* true if some word of q equals kw or is a typo away: 1 edit for 5-6 letter words, 2 for 7+ */
static int fuzzy(const char *q, const char *kw)
{
    int kl = klen(kw);
    const char *p = q;
    while (*p) {
        while (*p == ' ') p++;
        const char *w = p;
        while (*p && *p != ' ') p++;
        int l = (int)(p - w);
        if (!l) break;
        if (l == kl && memcmp(w, kw, (size_t)l) == 0) return 1;
        if (kl >= 5 && lev(w, l, kw, kl) <= (kl >= 7 ? 2 : 1)) return 1;
    }
    return 0;
}

static void fmtfix(char *out, int cap, s32 v)
{
    int neg = v < 0;
    u32 a = neg ? (u32)(-v) : (u32)v;
    int ip = (int)(a / 1000), fp = (int)(a % 1000);
    if (!fp) ksnprintf(out, cap, "%s%d", neg ? "-" : "", ip);
    else {
        char f[8];
        ksnprintf(f, sizeof f, "%03d", fp);
        int l = 3;
        while (l > 1 && f[l - 1] == '0') l--;
        f[l] = 0;
        ksnprintf(out, cap, "%s%d.%s", neg ? "-" : "", ip, f);
    }
}

static const char *getnum(const char *p, s32 *v)
{
    while (*p && !(kisdigit(*p) || (*p == '-' && kisdigit(p[1])))) p++;
    if (!*p) return 0;
    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    s32 ip = 0, fp = 0, sc = 100;
    while (kisdigit(*p)) ip = ip * 10 + (*p++ - '0');
    if (*p == '.' && kisdigit(p[1])) { p++; while (kisdigit(*p)) { if (sc) { fp += (*p - '0') * sc; sc /= 10; } p++; } }
    *v = (ip * 1000 + fp) * (neg ? -1 : 1);
    return p;
}

static const char *gettok(const char *p, char *out, int cap)
{
    while (*p == ' ') p++;
    int n = 0;
    while (*p && *p != ' ' && n < cap - 1) out[n++] = *p++;
    out[n] = 0;
    return p;
}

/* kind: 0 length (m), 1 mass (kg), 2 volume (l), 3 temperature (id in f) */
static const struct { const char *n; int kind; s32 f; } UN[] = {
    { "km", 0, 1000000000 }, { "kilometer", 0, 1000000000 }, { "kilometers", 0, 1000000000 }, { "kilometre", 0, 1000000000 }, { "kilometres", 0, 1000000000 },
    { "m", 0, 1000000 }, { "meter", 0, 1000000 }, { "meters", 0, 1000000 }, { "metre", 0, 1000000 }, { "metres", 0, 1000000 },
    { "cm", 0, 10000 }, { "mi", 0, 1609344000 }, { "mile", 0, 1609344000 }, { "miles", 0, 1609344000 },
    { "ft", 0, 304800 }, { "feet", 0, 304800 }, { "foot", 0, 304800 }, { "inch", 0, 25400 }, { "inches", 0, 25400 }, { "yd", 0, 914400 },
    { "kg", 1, 1000000 }, { "kilogram", 1, 1000000 }, { "kilograms", 1, 1000000 }, { "g", 1, 1000 }, { "gram", 1, 1000 }, { "grams", 1, 1000 },
    { "lb", 1, 453592 }, { "lbs", 1, 453592 }, { "pound", 1, 453592 }, { "pounds", 1, 453592 }, { "oz", 1, 28350 },
    { "l", 2, 1000000 }, { "liter", 2, 1000000 }, { "liters", 2, 1000000 }, { "litre", 2, 1000000 }, { "litres", 2, 1000000 }, { "ml", 2, 1000 },
    { "gal", 2, 3785410 }, { "gallon", 2, 3785410 }, { "gallons", 2, 3785410 },
    { "c", 3, 0 }, { "celsius", 3, 0 }, { "f", 3, 1 }, { "fahrenheit", 3, 1 }, { "k", 3, 2 }, { "kelvin", 3, 2 },
};
#define NUN (int)(sizeof UN / sizeof UN[0])

static int unit_of(const char *t)
{
    for (int i = 0; i < NUN; i++) if (kstreq(t, UN[i].n)) return i;
    return -1;
}

static int try_convert(const char *q, char *out, int cap)
{
    s32 v;
    const char *p = getnum(q, &v);
    if (!p) return 0;
    char a[20], b[20];
    p = gettok(p, a, sizeof a);
    int u1 = unit_of(a);
    if (u1 < 0) return 0;
    p = gettok(p, b, sizeof b);
    if (kstreq(b, "to") || kstreq(b, "in") || kstreq(b, "into") || kstreq(b, "as")) p = gettok(p, b, sizeof b);
    int u2 = unit_of(b);
    if (u2 < 0 || UN[u1].kind != UN[u2].kind) return 0;
    s32 r;
    if (UN[u1].kind == 3) {
        s32 c = UN[u1].f == 0 ? v : UN[u1].f == 1 ? muldiv(v - 32000, 5, 9) : v - 273150;
        r = UN[u2].f == 0 ? c : UN[u2].f == 1 ? muldiv(c, 9, 5) + 32000 : c + 273150;
    } else r = muldiv(v, UN[u1].f, UN[u2].f);
    char x[24], y[24];
    fmtfix(x, sizeof x, v); fmtfix(y, sizeof y, r);
    ksnprintf(out, cap, "%s %s = %s %s", x, a, y, b);
    return 1;
}

static int try_percent(const char *q, char *out, int cap)
{
    s32 p1, p2;
    const char *p = getnum(q, &p1);
    if (!p) return 0;
    while (*p == ' ') p++;
    if (*p == '%') p++;
    else if (kstartswith(p, "percent")) p += 7;
    else if (kstartswith(p, "per cent")) p += 8;
    else return 0;
    while (*p == ' ') p++;
    if (!kstartswith(p, "of")) return 0;
    if (!getnum(p + 2, &p2)) return 0;
    char r[24];
    fmtfix(r, sizeof r, muldiv(p1, p2, 100000));
    ksnprintf(out, cap, "%d%% of that is %s", (int)(p1 / 1000), r);
    return 1;
}

typedef struct { u32 due; char text[48]; int used; } LTimer;
static LTimer ltimers[4];

void lumi_global_tick(void)
{
    for (int i = 0; i < 4; i++)
        if (ltimers[i].used && NOW >= ltimers[i].due) {
            ltimers[i].used = 0;
            notify("Lumi: timer done", ltimers[i].text[0] ? ltimers[i].text : "Your timer has finished");
        }
}

static int try_timer(const char *q, char *out, int cap)
{
    if (!(has(q, "timer") || has(q, "remind") || has(q, "alarm"))) return 0;
    s32 v;
    const char *p = getnum(q, &v);
    if (!p) return 0;
    char u[16];
    gettok(p, u, sizeof u);
    u32 mult = 60000;
    const char *unit = "minute";
    if (kstartswith(u, "sec")) { mult = 1000; unit = "second"; }
    else if (kstartswith(u, "hour") || kstartswith(u, "hr")) { mult = 3600000; unit = "hour"; }
    int slot = -1;
    for (int i = 0; i < 4; i++) if (!ltimers[i].used) { slot = i; break; }
    if (slot < 0) { kscopy(out, "I already have four timers running. Let one finish first.", cap); return 1; }
    u32 ms = (u32)(v / 1000) * mult;
    ltimers[slot].used = 1;
    ltimers[slot].due = NOW + ms;
    ltimers[slot].text[0] = 0;
    const char *to = kstrcasestr(q, " to ");
    if (to && has(q, "remind")) kscopy(ltimers[slot].text, to + 4, sizeof ltimers[slot].text);
    char n[16];
    fmtfix(n, sizeof n, v);
    ksnprintf(out, cap, "Done. I'll notify you in %s %s%s.", n, unit, v == 1000 ? "" : "s");
    sug("Set another timer", "What time is it?", "Open Clock");
    return 1;
}

static int find_app(const char *q)
{
    for (int a = 0; a < APP_COUNT; a++) {
        char lc[24];
        int l = 0;
        for (; APPS[a]->name[l] && l < 23; l++) lc[l] = (char)klower((u8)APPS[a]->name[l]);
        lc[l] = 0;
        if (has(q, lc) || fuzzy(q, lc)) return a;
    }
    return -1;
}

static const char *HELP =
    "I can: open apps and folders - install or remove apps (I'll ask permission) - set timers and reminders - "
    "do maths, percentages and unit conversions - find, read and create files - switch theme, accent, wallpaper - "
    "tell you about your account, storage and system. Ask me anything.";

static int unmatched;                                    /* set when the on-device engine did not understand */

int lumi_respond(const char *input, char *out, int cap)
{
    unmatched = 0;
    char q[200];
    int n = 0;
    for (; input[n] && n < 199; n++) q[n] = (char)klower((u8)input[n]);
    q[n] = 0;
    while (n > 0 && (q[n - 1] == ' ' || q[n - 1] == '?' || q[n - 1] == '!' || q[n - 1] == '.')) q[--n] = 0;
    char nm[24];
    first_name(nm, sizeof nm);

    if (!n) { kscopy(out, "I'm listening. Try \"open notes\" or \"2+2*8\".", cap); return 1; }
    sug("What can you do?", "Open Astro Store", "Set a timer for 5 minutes");
    if (try_math(q, out, cap)) { sug("15% of 80", "10 km in miles", "Open Calculator"); return 1; }
    if (try_percent(q, out, cap)) return 1;
    if (try_convert(q, out, cap)) { sug("72 f to c", "5 kg in lb", "Open Calculator"); return 1; }
    if (try_timer(q, out, cap)) return 1;

    /* who / what am I */
    if (has(q, "who am i") || has(q, "my account") || has(q, "am i admin") || has(q, "my role")) {
        ksnprintf(out, cap, "You are %s, signed in as %s. %s", CFG.user, acct_is_admin() ? "an administrator" : "a standard user",
                  acct_is_admin() ? "Changes to the system will still ask for your consent (UAC)." : "System changes need an administrator's password.");
        sug("List users", "Storage info", "Open Settings");
        return 1;
    }
    if (has(q, "list users") || has(q, "all users") || has(q, "who can sign in") || hasw(q, "accounts") || hasw(q, "users")) {
        int o = ksnprintf(out, cap, "Accounts:");
        for (int i = 0; i < MAX_ACCT; i++) if (ACCT[i].used && o < cap - 40) o += ksnprintf(out + o, cap - o, " %s (%s)%s", ACCT[i].name, ACCT[i].admin ? "admin" : "standard", i == cur_acct ? " <- you" : ",");
        sug("Who am I?", "Open Settings", "Storage info");
        return 1;
    }
    if (has(q, "storage") || has(q, "disk") || has(q, "free space") || hasw(q, "drive")) {
        if (afs_installed) ksnprintf(out, cap, "Auroura is installed on drive %d (%s, %d MB). Files and settings are saved there.", afs_disk, hal_disk(afs_disk)->model, (int)(hal_disk(afs_disk)->sectors / 2048));
        else kscopy(out, "This is a live session: nothing is saved. Open Settings > System > Install Auroura to install it on a disk.", cap);
        sug("How much memory?", "Who am I?", "Open Settings");
        return 1;
    }

    /* install / remove apps through the Store (this triggers UAC) */
    if (hasw(q, "install") || hasw(q, "uninstall") || hasw(q, "remove") || hasw(q, "download") || (hasw(q, "get") && find_app(q) >= 6)) {
        int a = find_app(q);
        int rem = hasw(q, "uninstall") || hasw(q, "remove");
        if (a < 0 || a == APP_STORE) { kscopy(out, "Which app? Try \"install paint\" or open the Astro Store to browse.", cap); sug("Open Astro Store", "Install Paint", "Install Snake"); return 1; }
        if (a <= APP_STORE) { ksnprintf(out, cap, "%s is part of Auroura and can't be removed.", APPS[a]->name); return 1; }
        if (!rem && os_app_installed(a)) { ksnprintf(out, cap, "%s is already installed.", APPS[a]->name); sug("Open it", "Open Astro Store", "What can you do?"); ctx_app = a; return 1; }
        if (rem && !os_app_installed(a)) { ksnprintf(out, cap, "%s isn't installed.", APPS[a]->name); return 1; }
        store_request(a, !rem);
        ksnprintf(out, cap, "I've asked for permission to %s %s. Approve the User Account Control prompt to continue.", rem ? "remove" : "install", APPS[a]->name);
        ctx_app = a;
        sug("Open it", "Open Astro Store", "Who am I?");
        return 1;
    }

    /* read a file, create a folder */
    if (hasw(q, "read") || has(q, "what's in") || has(q, "whats in") || has(q, "contents of")) {
        const char *t = q + n;
        while (t > q && t[-1] != ' ') t--;
        int res[3];
        if (*t && find_files(t, res, 3) > 0 && !fs_nodes[res[0]].dir) {
            ctx_node = res[0];
            char snip[150];
            kscopy(snip, fs_nodes[res[0]].data ? fs_nodes[res[0]].data : "", sizeof snip);
            for (char *c = snip; *c; c++) if (*c == '\n') *c = ' ';
            ksnprintf(out, cap, "%s: %s%s", fs_nodes[res[0]].name, snip, fs_nodes[res[0]].size > 149 ? "..." : "");
            sug("Open it", "Find welcome", "What can you do?");
            return 1;
        }
    }
    if ((has(q, "create folder") || has(q, "make folder") || has(q, "new folder")) && has(q, "folder")) {
        const char *nm = kstrcasestr(input, "folder");
        nm += 6;
        while (*nm == ' ' || (kstartswith(nm, "named ") && (nm += 6)) || (kstartswith(nm, "called ") && (nm += 7))) { if (*nm == ' ') nm++; }
        if (!*nm) { kscopy(out, "What should the folder be called?", cap); return 1; }
        char name[28];
        kscopy(name, nm, sizeof name);
        int d = fs_mkdir(fs_user_dir(""), name);
        if (d > 0) { ksnprintf(out, cap, "Created the folder \"%s\" in your home folder.", name); ctx_node = d; sug("Open it", "Open Files", "What can you do?"); }
        else kscopy(out, "I couldn't create that folder (name already used?).", cap);
        return 1;
    }
    /* follow-ups: "open it" */
    if ((hasw(q, "open") || hasw(q, "show")) && (hasw(q, "it") || hasw(q, "that") || hasw(q, "again"))) {
        if (ctx_node > 0 && fs_nodes[ctx_node].used) { if (fs_nodes[ctx_node].dir) files_open_dir(ctx_node); else notes_open_node(ctx_node); ksnprintf(out, cap, "Opening %s.", fs_nodes[ctx_node].name); return 1; }
        if (ctx_app >= 0) { os_open_app(ctx_app); ksnprintf(out, cap, "Opening %s.", APPS[ctx_app]->name); return 1; }
        kscopy(out, "Open what? I don't have anything in mind yet.", cap);
        return 1;
    }

    /* open / launch */
    int verb = hasw(q, "opn") || hasw(q, "opne") || hasw(q, "oepn") || hasw(q, "opem") || hasw(q, "open") || hasw(q, "launch") || hasw(q, "start") || hasw(q, "run") || hasw(q, "show") || hasw(q, "go");
    if (verb) {
        static const struct { const char *kw, *sub, *abs; } folders[] = {
            { "documents", "Documents", 0 }, { "downloads", "Downloads", 0 }, { "pictures", "Pictures", 0 }, { "desktop", "Desktop", 0 },
            { "program files", 0, "/Program Files" }, { "windowsapps", 0, "/WindowsApps" }, { "programdata", 0, "/ProgramData" },
            { "virtualmachines", 0, "/VirtualMachines" }, { "boot", 0, "/Boot" }, { "system", 0, "/System" }, { "users", 0, "/Users" }
        };
        for (unsigned i = 0; i < sizeof folders / sizeof folders[0]; i++)
            if (has(q, folders[i].kw)) {
                int d = folders[i].sub ? fs_user_dir(folders[i].sub) : fs_resolve(0, folders[i].abs);
                if (d >= 0) { files_open_dir(d); ksnprintf(out, cap, "Opening %s in Files.", folders[i].kw); return 1; }
            }
        for (unsigned i = 0; i < sizeof APPKW / sizeof APPKW[0]; i++)
            if (has(q, APPKW[i].kw) || fuzzy(q, APPKW[i].kw)) {
                ctx_app = APPKW[i].app;
                if (APPKW[i].app == APP_LUMI) { kscopy(out, "I'm already here :)", cap); return 1; }
                os_open_app(APPKW[i].app);
                ksnprintf(out, cap, "Opening %s.", APPS[APPKW[i].app]->name);
                return 1;
            }
        int res[4];
        const char *t = q + n;
        while (t > q && t[-1] != ' ') t--;
        if (*t && find_files(t, res, 4) > 0) {
            ctx_node = res[0];
            if (fs_nodes[res[0]].dir) files_open_dir(res[0]); else notes_open_node(res[0]);
            ksnprintf(out, cap, "Opening %s.", fs_nodes[res[0]].name);
            return 1;
        }
    }

    /* look and feel */
    if (has(q, "light") && (has(q, "mode") || has(q, "theme") || has(q, "switch") || has(q, "make") || has(q, "use") || kstreq(q, "light"))) {      /* needs an intent word: "speed of light" is not a command */
        CFG.dark = 0; theme_apply(); request_redraw();
        kscopy(out, "Switched to light mode.", cap); return 1;
    }
    if (has(q, "dark") && (has(q, "mode") || has(q, "theme") || has(q, "switch") || has(q, "make") || has(q, "use") || kstreq(q, "dark"))) {      /* needs an intent word: "speed of light" is not a command */
        CFG.dark = 1; theme_apply(); request_redraw();
        kscopy(out, "Dark mode on. Easy on the eyes.", cap); return 1;
    }
    for (int i = 0; i < ACCENT_COUNT; i++) {
        char lc[12];
        int l = 0;
        for (; ACCENT_NAMES[i][l] && l < 11; l++) lc[l] = (char)klower((u8)ACCENT_NAMES[i][l]);
        lc[l] = 0;
        if (hasw(q, lc) && (has(q, "accent") || has(q, "colo") || has(q, "make") || has(q, "switch"))) {
            CFG.accent = i; theme_apply(); request_redraw();
            ksnprintf(out, cap, "Accent colour set to %s.", ACCENT_NAMES[i]);
            return 1;
        }
    }
    if (has(q, "wallpaper") || has(q, "background")) {
        for (int i = 0; i < WALL_COUNT; i++) {
            char lc[12];
            int l = 0;
            for (; wall_name(i)[l] && l < 11; l++) lc[l] = (char)klower((u8)wall_name(i)[l]);
            lc[l] = 0;
            if (has(q, lc)) { wall_set(i); ksnprintf(out, cap, "Wallpaper changed to %s.", wall_name(i)); return 1; }
        }
        wall_set(CFG.wall + 1);
        ksnprintf(out, cap, "Here's %s.", wall_name(CFG.wall));
        return 1;
    }

    /* power */
    if (hasw(q, "lock")) { kscopy(out, "Locking. See you in a moment.", cap); os_lock(); return 1; }
    if (has(q, "shut down") || has(q, "shutdown") || has(q, "power off") || has(q, "turn off")) { kscopy(out, "Shutting down. Bye!", cap); os_power(0); return 1; }
    if (has(q, "restart") || has(q, "reboot")) { kscopy(out, "Restarting now.", cap); os_power(1); return 1; }

    /* notes */
    if (kstartswith(q, "note ") || kstartswith(q, "remember ") || has(q, "create a note") || has(q, "write a note") || has(q, "take a note")) {
        const char *body = input;
        const char *c = input;
        while (*c && *c != ':') c++;
        if (*c == ':') body = c + 1;
        else if (kstartswith(q, "note ")) body = input + 5;
        else if (kstartswith(q, "remember ")) body = input + 9;
        else body = "";
        while (*body == ' ') body++;
        int docs = fs_user_dir("Documents");
        char name[28];
        fs_unique(docs, "Lumi note", ".txt", name, sizeof name);
        int f = fs_create(docs, name);
        if (f > 0) {
            fs_write(f, body, klen(body));
            ksnprintf(out, cap, "Saved to Documents/%s.", name);
        } else kscopy(out, "I couldn't create the note.", cap);
        return 1;
    }

    /* find files */
    if (has(q, "find ") || has(q, "search ") || has(q, "where is") || has(q, "where's") || has(q, "look for")) {
        const char *t = q + n;
        while (t > q && t[-1] != ' ') t--;
        int res[5], c = find_files(t, res, 5);
        if (!c) ksnprintf(out, cap, "I couldn't find anything named \"%s\".", t);
        else {
            int o = ksnprintf(out, cap, "Found %d:", c);
            for (int i = 0; i < c && o < cap - 40; i++) {
                char p[64];
                fs_path(res[i], p, sizeof p);
                o += ksnprintf(out + o, cap - o, " %s", p);
            }
        }
        return 1;
    }

    /* status */
    if (has(q, "cpu") || has(q, "memory") || has(q, "ram") || has(q, "performance") || has(q, "status") || hasw(q, "slow") || has(q, "resource") || has(q, "how fast")) {
        ksnprintf(out, cap, "CPU is %d%% busy and the kernel heap uses %d KB. Idle time is spent in hlt, so Auroura sips power.",
                  hal_cpu_pct(), (int)(kheap_used() / 1024));
        return 1;
    }
    if (has(q, "uptime") || has(q, "how long")) {
        int u = os_uptime_s();
        ksnprintf(out, cap, "Auroura has been up for %d min %d s.", u / 60, u % 60);
        return 1;
    }
    if (hasw(q, "time") || has(q, "clock") || has(q, "what's the time")) {
        char t[24];
        clock_text(t, sizeof t);
        ksnprintf(out, cap, "It's %s.", t);
        return 1;
    }
    if (hasw(q, "date") || hasw(q, "today") || hasw(q, "day")) {
        DateTime dt;
        os_local_time(&dt);
        static const char *dn[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
        static const char *mn[] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
        ksnprintf(out, cap, "Today is %s, %d %s %d.", dn[dt.wday % 7], dt.day, mn[(dt.month + 11) % 12], dt.year);
        return 1;
    }

    /* personality */
    if (has(q, "privacy") || has(q, "telemetry") || has(q, "tracking") || has(q, "spy") || hasw(q, "ads") || has(q, "data")) {
        kscopy(out, "Auroura collects nothing: no telemetry, no ads. I run on-device and forget everything at shutdown. Only if you turn on Lumi AI does a question I cannot answer myself go to the relay you chose.", cap);
        return 1;
    }
    if (has(q, "joke") || has(q, "funny")) { kscopy(out, JOKES[krand() % 4], cap); return 1; }
    if (hasw(q, "hello") || hasw(q, "hi") || hasw(q, "hey") || has(q, "good morning") || has(q, "good evening")) {
        { DateTime dt; os_local_time(&dt); ksnprintf(out, cap, "%s, %s! What shall we do?", dt.hour < 12 ? "Good morning" : dt.hour < 18 ? "Good afternoon" : "Good evening", nm); }
        return 1;
    }
    if (has(q, "thank")) { kscopy(out, "Anytime.", cap); return 1; }
    if (has(q, "who are you") || has(q, "your name") || has(q, "what are you")) {
        kscopy(out, "I'm Lumi, Auroura's assistant. I handle maths, files, apps and settings on this computer, and with Lumi AI turned on I can ask an AI model for everything else.", cap);
        return 1;
    }
    if (has(q, "who made") || has(q, "about auroura") || has(q, "what is auroura")) {
        kscopy(out, "Auroura is a from-scratch x86 OS: custom bootloader, C kernel, window manager and apps, built to be fast, private and tidy.", cap);
        return 1;
    }
    if (hasw(q, "help") || has(q, "what can you")) {
        kscopy(out, HELP, cap);
        return 1;
    }
    unmatched = 1;
    ksnprintf(out, cap, "I'm a small on-device assistant, so I didn't get that. Try \"open files\", \"light mode\", \"find welcome\" or \"12*(3+4)\". (Turn on Lumi AI in Settings to ask me anything.)");
    return 1;
}

/* ------------------------------------------------------------------ app */
typedef struct { u8 user; char t[640]; } Msg;
typedef struct {
    Msg m[40];
    int n, scroll;
    TI ti;
    char pend[200];
    int has_pend, ai;                                      /* ai: the pending reply comes from the AI relay */
    u32 due;
    char sug[3][32];
    int nsug;
} LumiSt;

#define INH 60
#define HDR 56

static void push(LumiSt *s, int user, const char *t)
{
    if (s->n == 40) { memmove(&s->m[0], &s->m[1], 39 * sizeof(Msg)); s->n--; }
    s->m[s->n].user = (u8)user;
    kscopy(s->m[s->n].t, t, sizeof s->m[0].t);
    s->n++;
    s->scroll = 0;
}

static void send(LumiSt *s, const char *t)
{
    if (!t[0] || s->has_pend) return;
    push(s, 1, t);
    kscopy(s->pend, t, sizeof s->pend);
    s->has_pend = 1;
    s->due = NOW + 350 + (krand() % 250);
    request_redraw();
}

void lumi_ask(const char *q)
{
    Window *w = wm_find_app(APP_LUMI);
    if (w) wm_focus(w); else w = wm_open(APP_LUMI);
    if (w) send(w->st, q);
}

static void l_init(Window *w)
{
    LumiSt *s = w->st;
    ti_init(&s->ti, 90);
}

static int l_tick(Window *w)
{
    LumiSt *s = w->st;
    if (!s->has_pend) return 0;
    if (s->ai) {                                              /* waiting for the AI relay */
        char o[640], m[700];
        int r = ai_poll(o, sizeof o);
        if (r == 0) return 1;
        s->ai = 0; s->has_pend = 0;
        if (r == 1) push(s, 0, o);
        else { ksnprintf(m, sizeof m, "I couldn't reach my AI: %s", o); push(s, 0, m); }
        for (int i = 0; i < 3; i++) kscopy(s->sug[i], lumi_sug[i], 32);
        s->nsug = 3;
        return 1;
    }
    if (NOW >= s->due) {
        char out[640];
        const char *qq = s->pend;
        int want_ai = 0;
        if (ai_ready() && (kstartswith(qq, "ask ") || kstartswith(qq, "Ask "))) { want_ai = 1; qq += 4; }       /* "ask ..." always goes to the AI */
        lumi_respond(s->pend, out, sizeof out);
        if (ai_ready() && (want_ai || unmatched)) {
            const char *prev = s->n >= 2 && !s->m[s->n - 1].user ? s->m[s->n - 1].t : "";
            if (ai_start(want_ai ? qq : s->pend, prev) == 0) { s->ai = 1; return 1; }
        }
        s->has_pend = 0;
        push(s, 0, out);
        for (int i = 0; i < 3; i++) kscopy(s->sug[i], lumi_sug[i], 32);
        s->nsug = 3;
    }
    return 1;
}

static int wrap(const char *t, int maxw, int *st, int *ln, int maxl)
{
    int n = 0, i = 0, len = klen(t);
    while (i < len && n < maxl) {
        int j = i, last = -1;
        while (j < len) {
            if (t[j] == ' ') last = j;
            if (text_wn(&F_UI, t + i, j - i + 1) > maxw) break;
            j++;
        }
        if (j >= len) { st[n] = i; ln[n++] = len - i; break; }
        int cut = last > i ? last : j;
        if (cut == i) cut = i + 1;
        st[n] = i; ln[n++] = cut - i;
        i = cut;
        while (i < len && t[i] == ' ') i++;
    }
    return n;
}

static const char *CHIPS[4] = { "What time is it?", "Open Notes", "Switch to light mode", "12*(3+4)" };

static void chip_pos(int idx, int x, int cw, int y, int *cx, int *cy, int *w)
{
    int row = idx / 2, col = idx % 2;
    int cwid = 210;
    int total = 2 * cwid + 12;
    *cx = x + (cw - total) / 2 + col * (cwid + 12);
    *cy = y + row * 44;
    *w = cwid;
}

static void l_draw(Window *w, int x, int y, int cw, int ch)
{
    LumiSt *s = w->st;
    fill_rect(x, y, cw, ch, TH.window);
    /* header */
    fill_rect(x, y, cw, HDR, TH.window);
    hline(x, y + HDR - 1, cw, TH.border, 255);
    draw_icon(&ICONS32[IC_LUMI], x + 16, y + 12);
    draw_text(&F_UIB, x + 58, y + 11, TH.text, "Lumi");
    if (CFG.ai_on && CFG.ai_host[0]) draw_text(&F_UIS, x + 58, y + 30, ai_ready() ? TH.accent : TH.dim, ai_ready() ? "On-device + AI online" : "On-device  -  AI relay set, not connected");
    else draw_text(&F_UIS, x + 58, y + 30, TH.ok, "On-device  -  offline  -  private");

    int chips = s->nsug && !s->has_pend && s->n;
    int ay = y + HDR, ah = ch - HDR - INH - (chips ? 44 : 0);
    clip_push(x, ay, cw, ah);
    if (!s->n && !s->has_pend) {
        char nm[24], t[64];
        first_name(nm, sizeof nm);
        ksnprintf(t, sizeof t, "Hi %s, I'm Lumi.", nm);
        draw_icon(&IC_LOGO_BIG, x + cw / 2 - 48, ay + 24);
        draw_text_c(&F_UIL, x + cw / 2, ay + 132, TH.text, t);
        draw_text_c(&F_UI, x + cw / 2, ay + 164, TH.dim, "I run entirely on this machine. Ask me to do things:");
        for (int i = 0; i < 4; i++) {
            int cx, cy, cwid;
            chip_pos(i, x, cw, ay + 200, &cx, &cy, &cwid);
            int hot = ui_hot(cx, cy, cwid, 34);
            rrect_bordered(cx, cy, cwid, 34, 17, hot ? TH.hover : TH.card, TH.border);
            draw_text_c(&F_UI, cx + cwid / 2, cy + (34 - F_UI.line_h) / 2, TH.text, CHIPS[i]);
        }
    } else {
        int maxw = cw * 3 / 4 - 40;
        int lh = F_UI.line_h + 3;
        int total = 12;
        int st[12], ln[12];
        for (int i = 0; i < s->n; i++) total += wrap(s->m[i].t, maxw, st, ln, 12) * lh + 16 + 12;
        if (s->has_pend) total += lh + 16 + 12;
        int maxs = total - ah > 0 ? total - ah : 0;
        if (s->scroll > maxs) s->scroll = maxs;
        int cy = ay + ah - total + s->scroll;
        if (total > ah) cy = ay - (total - ah) + s->scroll;
        cy += 12;
        for (int i = 0; i < s->n; i++) {
            int l = wrap(s->m[i].t, maxw, st, ln, 12);
            int bw = 0;
            for (int k = 0; k < l; k++) { int tw = text_wn(&F_UI, s->m[i].t + st[k], ln[k]); if (tw > bw) bw = tw; }
            bw += 28;
            int bh = l * lh + 16;
            int bx = s->m[i].user ? x + cw - 18 - bw : x + 18;
            if (s->m[i].user) fill_rrect(bx, cy, bw, bh, 14, TH.accent, 255);
            else fill_rrect(bx, cy, bw, bh, 14, TH.card, 255);
            for (int k = 0; k < l; k++)
                draw_text_n(&F_UI, bx + 14, cy + 8 + k * lh, s->m[i].user ? TH.on_accent : TH.text, s->m[i].t + st[k], ln[k]);
            cy += bh + 12;
        }
        if (s->has_pend) {
            fill_rrect(x + 18, cy, 64, lh + 16, 14, TH.card, 255);
            int ph = (int)((NOW / 200) % 3);
            for (int d = 0; d < 3; d++)
                fill_circle(x + 18 + 20 + d * 12, cy + (lh + 16) / 2, d == ph ? 4 : 3, d == ph ? TH.text : TH.faint, 255);
        }
    }
    clip_pop();

    int iy = y + ch - INH;
    if (chips) {
        int sx = x + 14;
        for (int i = 0; i < 3; i++) {
            int tw = text_w(&F_UIS, s->sug[i]) + 24;
            if (sx + tw > x + cw - 10) break;
            int hot = ui_hot(sx, iy - 38, tw, 30);
            rrect_bordered(sx, iy - 38, tw, 30, 15, hot ? TH.hover : TH.card, TH.border);
            draw_text_c(&F_UIS, sx + tw / 2, iy - 38 + (30 - F_UIS.line_h) / 2, TH.text, s->sug[i]);
            sx += tw + 8;
        }
    }
    /* input */
    hline(x, iy, cw, TH.border, 255);
    ti_draw(&s->ti, x + 14, iy + 12, cw - 14 - 14 - 48, 36, 1, "Ask Lumi anything...");
    int bx = x + cw - 14 - 40;
    int hot = ui_hot(bx, iy + 12, 40, 36);
    fill_rrect(bx, iy + 12, 40, 36, 8, hot ? TH.accent_hi : TH.accent, 255);
    draw_mask(GL_SEND, bx + 12, iy + 22, TH.on_accent);
}

static void do_send(LumiSt *s)
{
    if (s->ti.len) { send(s, s->ti.b); ti_set(&s->ti, ""); }
}

static void l_event(Window *w, const Event *e, int x, int y, int cw, int ch)
{
    LumiSt *s = w->st;
    if (e->type == EV_WHEEL) { s->scroll -= e->c * 40; if (s->scroll < 0) s->scroll = 0; request_redraw(); return; }
    if (e->type == EV_KEY) {
        int r = ti_key(&s->ti, e);
        if (r == 2) do_send(s);
        if (r) request_redraw();
        return;
    }
    if (e->type != EV_DOWN || e->c != 1) return;
    int iy = y + ch - INH;
    int bx = x + cw - 14 - 40;
    if (s->nsug && !s->has_pend && s->n && e->b >= iy - 38 && e->b < iy - 8) {
        int sx = x + 14;
        for (int i = 0; i < 3; i++) {
            int tw = text_w(&F_UIS, s->sug[i]) + 24;
            if (sx + tw > x + cw - 10) break;
            if (e->a >= sx && e->a < sx + tw) { send(s, s->sug[i]); s->nsug = 0; break; }
            sx += tw + 8;
        }
        request_redraw();
        return;
    }
    if (e->b >= iy + 12 && e->b < iy + 48) {
        if (e->a >= bx) do_send(s);
        else ti_click(&s->ti, x + 14, cw - 14 - 14 - 48, e->a);
    } else if (!s->n && !s->has_pend) {
        for (int i = 0; i < 4; i++) {
            int cx, cy, cwid;
            chip_pos(i, x, cw, y + HDR + 200, &cx, &cy, &cwid);
            if (e->a >= cx && e->a < cx + cwid && e->b >= cy && e->b < cy + 34) send(s, CHIPS[i]);
        }
    }
    request_redraw();
}

const App app_lumi = {
    "Lumi", IC_LUMI, 440, 580, 340, 360, (int)sizeof(LumiSt),
    l_init, l_draw, l_event, l_tick, 1
};

const char *lumi_last_reply(void)                           /* test hook: the last message in the top Lumi window */
{
    Window *w = wm_find_app(APP_LUMI);
    if (!w) return "";
    LumiSt *s = w->st;
    return s->n ? s->m[s->n - 1].t : "";
}
