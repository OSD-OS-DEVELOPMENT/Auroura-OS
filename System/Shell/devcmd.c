/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - hidden developer commands ("DEV/..."), SYSTEM account only.
 * They are not listed by 'help'. Syntax: DEV/COMMAND/ARG, and for files DEV/COMMAND/{NAME}//{LOCATION}.
 * Locations are paths from the root, e.g.  DEV/CREATEFILE/NOTE//Users/Alex/Documents  */
#include "aurora.h"

typedef void (*Out)(void *, int, const char *);
enum { O_TXT, O_ACC, O_DIM, O_ERR, O_OK };          /* same order as the terminal colours */

static Out out_f;
static void *out_c;
static void say(int col, const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    out_f(out_c, col, b);
}

static void strip(char *s)
{
    int o = 0;
    for (int i = 0; s[i]; i++) if (s[i] != '{' && s[i] != '}') s[o++] = s[i];
    s[o] = 0;
}

/* "NAME//LOCATION" -> name, loc */
static int two(const char *rest, char *name, char *loc)
{
    int i = 0;
    while (rest[i] && !(rest[i] == '/' && rest[i + 1] == '/')) i++;
    if (!rest[i] || i == 0 || i > 27) return 0;
    memcpy(name, rest, (size_t)i);
    name[i] = 0;
    kscopy(loc, rest + i + 2, 100);
    strip(name); strip(loc);
    return name[0] && loc[0];
}

static int loc_node(const char *loc)
{
    char p[120];
    ksnprintf(p, sizeof p, "/%s", loc[0] == '/' ? loc + 1 : loc);
    int n = fs_resolve(0, p);
    return n >= 0 && fs_nodes[n].dir ? n : -1;
}

static int acct_by_name(const char *n)
{
    for (int i = 0; i < MAX_ACCT; i++) if (ACCT[i].used && kstrieq(ACCT[i].name, n)) return i;
    return -1;
}

static int fix_all(void)
{
    int fixed = 0;
    say(O_ACC, "[1/5] checking for reserved files");
    int bad = fs_cursed_count();
    if (bad) say(O_ERR, "      %d reserved file(s) found. Only Startup Repair can remove them (restart).", bad);
    else say(O_OK, "      none");
    say(O_ACC, "[2/5] restoring missing system files");
    int n = fs_restore();
    fixed += n;
    say(O_OK, "      %d item(s) restored", n);
    say(O_ACC, "[3/5] checking critical files");
    char why[120];
    int ok = fs_integrity(why, sizeof why);
    say(ok ? O_OK : O_ERR, "      %s", ok ? "all critical files present" : why);
    say(O_ACC, "[4/5] clearing sign-in lockout and crash state");
    os_clear_lockout();
    fs_doom = 0;
    say(O_ACC, "[5/5] writing changes to disk");
    afs_flush();
    if (ok) say(O_OK, "Done. %d problem(s) fixed. Auroura should start normally.", fixed);
    else say(O_ERR, "Not everything could be fixed from inside Auroura. Boot the setup disc and choose Repair.");
    return ok;
}

int dev_exec(const char *line, Out out, void *ctx)
{
    out_f = out; out_c = ctx;
    char l[160];
    kscopy(l, line, sizeof l);
    strip(l);
    if (!(l[0] && kstrieq("DEV/", "DEV/") && (klower(l[0]) == 'd') && klower(l[1]) == 'e' && klower(l[2]) == 'v' && l[3] == '/')) return 0;
    const char *cmd = l + 4;
    char up[40];
    int k = 0;
    while (cmd[k] && cmd[k] != '/' && k < 39) { up[k] = (char)klower(cmd[k]); k++; }
    up[k] = 0;
    const char *rest = cmd[k] == '/' ? cmd + k + 1 : cmd + k;
    char name[40], loc[100];

    if (kstreq(up, "list")) {
        say(O_ACC, "DEV commands (SYSTEM only, hidden from 'help'):");
        static const char *L[] = {
            "DEV/LIST", "DEV/CREATEFILE/{NAME}//{LOCATION}", "DEV/MKDIR/{NAME}//{LOCATION}", "DEV/DELETEFILE/{NAME}//{LOCATION}",
            "DEV/READFILE/{NAME}//{LOCATION}", "DEV/COMPUTERPROBFIX", "DEV/INTEGRITY", "DEV/BREAKBOOT", "DEV/CRASH/{STOPCODE}",
            "DEV/GRANTADMIN/{USER}", "DEV/REVOKEADMIN/{USER}", "DEV/RESETPASSWORD/{USER}", "DEV/UNLOCKSIGNIN", "DEV/FLUSH",
            "DEV/NETRESET", "DEV/UAC/ON  |  DEV/UAC/OFF", "DEV/RAMINFO", "DEV/REBOOT", "DEV/POWEROFF"
        };
        for (unsigned i = 0; i < sizeof L / sizeof L[0]; i++) say(O_TXT, "  %s", L[i]);
        say(O_DIM, "Note: files named CON, NUL, OSDATA or SYSTEMCOMP are reserved. Created here, they blue-screen Auroura after sign-in until Startup Repair removes them.");
    } else if (kstreq(up, "createfile") || kstreq(up, "mkdir") || kstreq(up, "deletefile") || kstreq(up, "readfile")) {
        if (!two(rest, name, loc)) { say(O_ERR, "usage: DEV/%s/{NAME}//{LOCATION}", up); return 1; }
        int dir = loc_node(loc);
        if (dir < 0) { say(O_ERR, "location not found: /%s", loc); return 1; }
        if (kstreq(up, "createfile")) {
            if (fs_find(dir, name) >= 0) { say(O_ERR, "%s already exists there", name); return 1; }
            fs_dev_create = 1;
            int f = fs_create(dir, name);
            fs_dev_create = 0;
            if (f < 0) { say(O_ERR, "could not create %s", name); return 1; }
            say(O_OK, "created %s in /%s", name, loc[0] == '/' ? loc + 1 : loc);
            if (fs_cursed_name(name)) {
                afs_flush();
                klog("reserved file %s created: blue screen after the next sign-in", name);
                say(O_ERR, "%s is a reserved name. After you restart and sign in, Auroura will blue-screen 10-15 s later.", name);
                say(O_ERR, "It cannot be deleted, moved or renamed. After a few boots Startup Repair removes it.");
            }
        } else if (kstreq(up, "mkdir")) {
            fs_dev_create = 1;
            int mk = fs_mkdir(dir, name);
            fs_dev_create = 0;
            if (mk < 0) say(O_ERR, "could not create folder %s", name); else say(O_OK, "created folder %s", name);
        } else {
            int f = fs_find(dir, name);
            if (f < 0) { say(O_ERR, "%s not found", name); return 1; }
            if (kstreq(up, "deletefile")) { if (fs_remove(f) == 0) say(O_OK, "deleted %s (gone for good)", name); else if (fs_last_err == FSE_CURSED) { fs_last_err = 0; say(O_ERR, "%s is locked: only Startup Repair can delete it", name); } else say(O_ERR, "could not delete %s", name); }
            else if (fs_nodes[f].dir) say(O_ERR, "%s is a folder", name);
            else if (fs_nodes[f].flags & FSF_RAW) say(O_DIM, "(binary kernel image, %d bytes)", fs_nodes[f].size);
            else say(O_TXT, "%s", fs_nodes[f].data);
        }
    } else if (kstreq(up, "computerprobfix")) {
        say(O_ACC, "Auroura problem fixer (SYSTEM)");
        fix_all();
    } else if (kstreq(up, "integrity")) {
        char why[120];
        if (fs_integrity(why, sizeof why)) say(O_OK, "integrity OK: critical files present, no conflicting files");
        else say(O_ERR, "%s", why);
    } else if (kstreq(up, "breakboot")) {
        int b = fs_resolve(0, "/Boot/boot.cfg");
        if (b > 0 && fs_remove(b) == 0) { afs_flush(); say(O_ERR, "removed /Boot/boot.cfg: next start goes to Startup Repair"); }
        else say(O_DIM, "boot.cfg is already gone");
    } else if (kstreq(up, "crash")) {
        char code[40];
        kscopy(code, rest[0] ? rest : "DEV_REQUESTED_CRASH", sizeof code);
        for (char *c = code; *c; c++) { if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32); if (*c == ' ') *c = '_'; }
        bugcheck(code, 0xDEAD0001u, "Requested with DEV/CRASH");
    } else if (kstreq(up, "grantadmin") || kstreq(up, "revokeadmin") || kstreq(up, "resetpassword")) {
        char who[30];
        kscopy(who, rest, sizeof who);
        int i = acct_by_name(who);
        if (i < 0) { say(O_ERR, "no such account: %s", who); return 1; }
        if (kstreq(up, "grantadmin")) { ACCT[i].admin = 1; say(O_OK, "%s is now an administrator", who); }
        else if (kstreq(up, "revokeadmin")) {
            if (ACCT[i].admin && acct_admins() <= 1) say(O_ERR, "cannot: %s is the last administrator", who);
            else { ACCT[i].admin = 0; say(O_OK, "%s is now a standard user", who); }
        } else { ACCT[i].passhash = 0; if (i == cur_acct) CFG.passhash = 0; say(O_OK, "password of %s removed", who); }
        afs_flush();
    } else if (kstreq(up, "unlocksignin")) { os_clear_lockout(); say(O_OK, "sign-in lockout cleared"); }
    else if (kstreq(up, "flush")) { afs_flush(); say(O_OK, afs_installed ? "written to disk" : "live session: nothing to write"); }
    else if (kstreq(up, "netreset")) { net_dhcp_renew(); say(O_OK, "requesting a new DHCP lease"); }
    else if (kstreq(up, "uac")) {
        if (kstrieq(rest, "on")) { CFG.uac = 1; say(O_OK, "UAC on"); }
        else if (kstrieq(rest, "off")) { CFG.uac = 0; say(O_ERR, "UAC off: administrators are no longer asked"); }
        else say(O_ERR, "usage: DEV/UAC/ON or DEV/UAC/OFF");
    } else if (kstreq(up, "raminfo")) {
        say(O_TXT, "RAM %d MB, heap %d KB used of %d KB, files %d/%d", hal_ram_mb(), (int)(kheap_used() / 1024), (int)(kheap_size() / 1024), fs_count(), FS_MAX);
    } else if (kstreq(up, "reboot")) { afs_flush(); os_power(1); }
    else if (kstreq(up, "poweroff")) { afs_flush(); os_power(0); }
    else say(O_ERR, "unknown DEV command (DEV/LIST shows them)");
    return 1;
}
