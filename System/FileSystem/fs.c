/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - RAM filesystem (flat node table with parent links) */
#include "aurora.h"

FsNode fs_nodes[FS_MAX];

int fs_dirty;
int fs_adm_event;
int fs_last_err, fs_trusted, fs_system, fs_doom, fs_dev_create, fs_repairing;

/* Reserved names. Only DEV/CREATEFILE can make them; nothing but Startup Repair can remove them. */
int fs_cursed_name(const char *n) { return kstrieq(n, "CON") || kstrieq(n, "NUL") || kstrieq(n, "OSDATA") || kstrieq(n, "SYSTEMCOMP"); }
static int has_ext(const char *n, const char *ext)
{
    int l = klen(n), e = klen(ext);
    return l > e && kstrieq(n + l - e, ext);
}

int fs_icon_kind(int idx)                               /* file type -> icon */
{
    const FsNode *n = &fs_nodes[idx];
    if (n->dir) return IC_FOLDER;
    static const struct { const char *ext; int ic; } T[] = {
        { ".png", IC_FILE_IMG }, { ".bmp", IC_FILE_IMG }, { ".jpg", IC_FILE_IMG }, { ".jpeg", IC_FILE_IMG }, { ".gif", IC_FILE_IMG }, { ".ppm", IC_FILE_IMG },
        { ".c", IC_FILE_CODE }, { ".h", IC_FILE_CODE }, { ".py", IC_FILE_CODE }, { ".js", IC_FILE_CODE }, { ".sh", IC_FILE_CODE }, { ".S", IC_FILE_CODE },
        { ".adm", IC_FILE_CFG }, { ".cfg", IC_FILE_CFG }, { ".ini", IC_FILE_CFG }, { ".conf", IC_FILE_CFG }, { ".vmx", IC_FILE_CFG },
        { ".csv", IC_FILE_DATA }, { ".json", IC_FILE_DATA }, { ".xml", IC_FILE_DATA },
        { ".html", IC_FILE_WEB }, { ".htm", IC_FILE_WEB },
    };
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) if (has_ext(n->name, T[i].ext)) return T[i].ic;
    return IC_FILE;
}

int fs_is_cursed(int idx) { return idx > 0 && idx < FS_MAX && fs_nodes[idx].used && fs_cursed_name(fs_nodes[idx].name); }

static int subtree_cursed(int idx)
{
    if (fs_is_cursed(idx)) return 1;
    if (fs_nodes[idx].dir)
        for (int i = 1; i < FS_MAX; i++) if (fs_nodes[i].used && fs_nodes[i].parent == idx && subtree_cursed(i)) return 1;
    return 0;
}

int fs_cursed_count(void)
{
    int n = 0;
    for (int i = 1; i < FS_MAX; i++) n += fs_is_cursed(i);
    return n;
}

int fs_critical(int idx)
{
    if (idx <= 0) return 1;
    int top = idx;
    for (int n = 0; fs_nodes[top].parent > 0 && n < 16; n++) top = fs_nodes[top].parent;
    return kstrieq(fs_nodes[top].name, "System") || kstrieq(fs_nodes[top].name, "Boot");
}

int fs_prot(int idx)
{
    if (idx <= 0) return 1;
    int c[16], n = 0;
    while (idx > 0 && n < 16) { c[n++] = idx; idx = fs_nodes[idx].parent; }
    if (!kstrieq(fs_nodes[c[n - 1]].name, "Users")) return 1;       /* Boot, System, Program Files, ... */
    if (n == 1) return 1;                                            /* /Users itself */
    const char *u = fs_nodes[c[n - 2]].name;
    if (kstrieq(u, "Public") || kstrieq(u, CFG.profile)) return 0;   /* Public and my own profile */
    return 2;                                                        /* somebody else's profile */
}

int fs_can_read(int idx) { return fs_prot(idx) != 2 || acct_is_admin(); }
int fs_can_write(int idx) { return fs_critical(idx) ? fs_system : (fs_prot(idx) == 0 || NOW < elev_until); }

static int deny(int idx)
{
    if (fs_trusted || fs_can_write(idx)) return 0;
    fs_last_err = fs_critical(idx) ? FSE_CRITICAL : FSE_ACCESS;
    return 1;
}

static void stamp(FsNode *n)
{
    n->dirty = 1;
    fs_dirty = 1;
    DateTime dt;
    os_local_time(&dt);
    n->mtime = (u16)(dt.hour * 60 + dt.min);
}

static int alloc_node(int dir, const char *name, int is_dir)
{
    if (dir < 0 || dir >= FS_MAX || !fs_nodes[dir].used || !fs_nodes[dir].dir) return -1;
    if (deny(dir)) return -1;
    if (fs_cursed_name(name) && !fs_dev_create && !fs_trusted) { fs_last_err = FSE_BADNAME; return -1; }
    if (!name[0] || klen(name) >= 28 || fs_find(dir, name) >= 0) return -1;
    for (int i = 1; i < FS_MAX; i++) {
        if (fs_nodes[i].used) continue;
        FsNode *n = &fs_nodes[i];
        char *keep = n->data;
        memset(n, 0, sizeof *n);
        n->data = keep;                    /* recycle the file buffer */
        n->used = 1;
        n->dir = (u8)is_dir;
        n->parent = (s16)dir;
        kscopy(n->name, name, 28);
        if (!is_dir) {
            if (!n->data) n->data = kalloc(FS_CAP);
            if (!n->data) { n->used = 0; return -1; }
            n->data[0] = 0;
        }
        stamp(n);
        return i;
    }
    return -1;
}

int fs_find(int dir, const char *name)
{
    for (int i = 1; i < FS_MAX; i++)
        if (fs_nodes[i].used && fs_nodes[i].parent == dir && kstrieq(fs_nodes[i].name, name)) return i;
    return -1;
}

int fs_resolve(int cwd, const char *path)
{
    int cur = path[0] == '/' ? 0 : cwd;
    char part[28];
    while (*path) {
        while (*path == '/') path++;
        if (!*path) break;
        int n = 0;
        while (*path && *path != '/') { if (n < 27) part[n++] = *path; path++; }
        part[n] = 0;
        if (kstreq(part, ".")) continue;
        if (kstreq(part, "..")) { if (cur) cur = fs_nodes[cur].parent; continue; }
        if (!fs_nodes[cur].dir) return -1;
        cur = fs_find(cur, part);
        if (cur < 0) return -1;
    }
    return cur;
}

int fs_mkdir(int dir, const char *name) { return alloc_node(dir, name, 1); }
int fs_create(int dir, const char *name)
{
    int r = alloc_node(dir, name, 0);
    if (r >= 0 && !fs_trusted && has_ext(name, ".adm")) fs_adm_event = r;      /* the shell shows the Device Management notice */
    return r;
}

int fs_write(int idx, const char *data, int len)
{
    if (idx <= 0 || idx >= FS_MAX || !fs_nodes[idx].used || fs_nodes[idx].dir || (fs_nodes[idx].flags & FSF_RAW)) return -1;
    if (deny(idx)) return -1;
    FsNode *n = &fs_nodes[idx];
    if (len > FS_CAP - 1) len = FS_CAP - 1;
    memmove(n->data, data, (size_t)len);
    n->data[len] = 0;
    n->size = len;
    stamp(n);
    return len;
}

int fs_append(int idx, const char *data, int len)
{
    if (idx <= 0 || idx >= FS_MAX || !fs_nodes[idx].used || fs_nodes[idx].dir) return -1;
    if (deny(idx)) return -1;
    FsNode *n = &fs_nodes[idx];
    if (n->size + len > FS_CAP - 1) len = FS_CAP - 1 - n->size;
    if (len < 0) len = 0;
    memcpy(n->data + n->size, data, (size_t)len);
    n->size += len;
    n->data[n->size] = 0;
    stamp(n);
    return len;
}

int fs_remove(int idx)
{
    if (idx <= 0 || idx >= FS_MAX || !fs_nodes[idx].used) return -1;
    if (!fs_repairing && subtree_cursed(idx)) { fs_last_err = FSE_CURSED; return -1; }
    if (deny(idx)) return -1;
    fs_dirty = 1;
    if (!fs_trusted && fs_critical(idx)) {              /* only the SYSTEM account gets here, and it really deletes */
        fs_doom = 1;
        klog("CRITICAL: system item removed: %s", fs_nodes[idx].name);
        if (fs_nodes[idx].flags & FSF_RAW) afs_destroy_boot();
    }
    if (fs_nodes[idx].flags & FSF_BLOB) afs_blob_wipe(idx);
    fs_nodes[idx].dirty = 1;
    if (fs_nodes[idx].dir)
        for (int i = 1; i < FS_MAX; i++)
            if (fs_nodes[i].used && fs_nodes[i].parent == idx) fs_remove(i);
    fs_nodes[idx].used = 0;
    return 0;
}

int fs_rename(int idx, const char *name)
{
    if (idx <= 0 || !fs_nodes[idx].used || !name[0] || klen(name) >= 28) return -1;
    if (fs_is_cursed(idx) && !fs_repairing) { fs_last_err = FSE_CURSED; return -1; }
    if (fs_cursed_name(name) && !fs_dev_create && !fs_trusted) { fs_last_err = FSE_BADNAME; return -1; }
    if (deny(idx)) return -1;
    int other = fs_find(fs_nodes[idx].parent, name);
    if (other >= 0 && other != idx) return -1;
    kscopy(fs_nodes[idx].name, name, 28);
    fs_nodes[idx].dirty = 1; fs_dirty = 1;
    if (!fs_trusted && has_ext(name, ".adm")) fs_adm_event = idx;
    return 0;
}

void fs_path(int idx, char *out, int cap)
{
    int chain[16], n = 0;
    while (idx > 0 && n < 16) { chain[n++] = idx; idx = fs_nodes[idx].parent; }
    if (!n) { kscopy(out, "/", cap); return; }
    int pos = 0;
    out[0] = 0;
    while (n--) pos += ksnprintf(out + pos, cap - pos, "/%s", fs_nodes[chain[n]].name);
}

static int cmp_nodes(int a, int b)
{
    if (fs_nodes[a].dir != fs_nodes[b].dir) return fs_nodes[a].dir ? -1 : 1;
    const char *x = fs_nodes[a].name, *y = fs_nodes[b].name;
    while (*x && klower(*x) == klower(*y)) { x++; y++; }
    return klower(*x) - klower(*y);
}

int fs_children(int dir, int *out, int max)
{
    int n = 0;
    for (int i = 1; i < FS_MAX && n < max; i++)
        if (fs_nodes[i].used && fs_nodes[i].parent == dir) {
            int j = n++;
            while (j > 0 && cmp_nodes(out[j - 1], i) > 0) { out[j] = out[j - 1]; j--; }
            out[j] = i;
        }
    return n;
}

void fs_unique(int dir, const char *base, const char *ext, char *out, int cap)
{
    ksnprintf(out, cap, "%s%s", base, ext);
    for (int i = 2; fs_find(dir, out) >= 0 && i < 100; i++)
        ksnprintf(out, cap, "%s %d%s", base, i, ext);
}

int fs_move(int idx, int newdir)
{
    if (idx <= 0 || !fs_nodes[idx].used || newdir < 0 || !fs_nodes[newdir].used || !fs_nodes[newdir].dir) return -1;
    if (subtree_cursed(idx)) { fs_last_err = FSE_CURSED; return -1; }
    for (int p = newdir; p > 0; p = fs_nodes[p].parent) if (p == idx) return -1;            /* not into itself */
    if (fs_find(newdir, fs_nodes[idx].name) >= 0) return -1;
    if (deny(idx) || deny(newdir)) return -1;
    fs_nodes[idx].parent = (s16)newdir;
    fs_nodes[idx].dirty = 1;
    fs_dirty = 1;
    return 0;
}

static int copy_rec(int idx, int newdir, int depth)
{
    if (depth > 8 || !fs_nodes[idx].used || fs_is_cursed(idx) || (fs_nodes[idx].flags & FSF_NODATA)) return depth ? 0 : -1;   /* skip locked / raw items */
    char nm[28];
    fs_unique(newdir, fs_nodes[idx].name, "", nm, sizeof nm);
    if (!fs_nodes[idx].dir) {
        int f = fs_create(newdir, nm);
        if (f < 0) return -1;
        fs_write(f, fs_nodes[idx].data, fs_nodes[idx].size);
        return f;
    }
    int d = fs_mkdir(newdir, nm);
    if (d < 0) return -1;
    for (int i = 1; i < FS_MAX; i++) if (fs_nodes[i].used && fs_nodes[i].parent == idx && i != d) copy_rec(i, d, depth + 1);
    return d;
}

int fs_copy(int idx, int newdir)                         /* files and whole folders */
{
    if (idx <= 0 || !fs_nodes[idx].used || newdir < 0 || !fs_nodes[newdir].dir) return -1;
    for (int p = newdir; p > 0; p = fs_nodes[p].parent) if (p == idx) return -1;       /* not into itself */
    return copy_rec(idx, newdir, 0);
}

int fs_blob_create(int dir, const char *name, u32 len)
{
    u32 lba = blob_alloc(len);
    if (!lba) return -1;                                        /* the large-file area is full */
    int was = fs_trusted;
    fs_trusted = 1;
    int f = fs_create(dir, name);
    fs_trusted = was;
    if (f < 0) return -1;
    fs_nodes[f].flags = FSF_BLOB;
    fs_nodes[f].raw_lba = lba;
    fs_nodes[f].raw_len = len;
    fs_nodes[f].size = (int)len;
    fs_nodes[f].dirty = 1;
    fs_dirty = 1;
    return f;
}

void fs_refresh_version(void)
{
    int was = fs_trusted;
    fs_trusted = 1;
    for (int i = 0; i < TREE_N; i++)
        if (kstreq(TREE[i].path, "/System/version.txt") || kstreq(TREE[i].path, "/System/components.txt")) {
            int f = fs_resolve(0, TREE[i].path);
            if (f > 0 && !TREE[i].dir) fs_write(f, TREE[i].text, klen(TREE[i].text));
        }
    fs_trusted = was;
}

int fs_count(void)
{
    int n = 1;
    for (int i = 1; i < FS_MAX; i++) n += fs_nodes[i].used;
    return n;
}

void fs_kind(int idx, char *out, int cap)
{
    const FsNode *n = &fs_nodes[idx];
    if (n->dir) { kscopy(out, "Folder", cap); return; }
    if (fs_cursed_name(n->name)) { kscopy(out, "Unknown (system)", cap); return; }
    if (n->flags & FSF_RAW) { kscopy(out, "Kernel image", cap); return; }
    int l = klen(n->name);
    const char *e = n->name + l;
    while (e > n->name && *e != '.') e--;
    static const struct { const char *ext, *kind; } K[] = {
        { ".txt", "Text file" }, { ".md", "Markdown" }, { ".c", "C source" }, { ".h", "C header" }, { ".cfg", "Configuration" },
        { ".ini", "Configuration" }, { ".log", "Log file" }, { ".sh", "Shell script" }, { ".json", "JSON data" }, { ".csv", "Spreadsheet (CSV)" },
        { ".html", "Web page" }, { ".htm", "Web page" }, { ".vmx", "VM settings" }, { ".exe", "Application" }, { ".bat", "Batch file" }
    };
    if (*e == '.') for (unsigned i = 0; i < sizeof K / sizeof K[0]; i++) if (kstrieq(e, K[i].ext)) { kscopy(out, K[i].kind, cap); return; }
    kscopy(out, "File", cap);
}

static int mkpath(const char *path)
{
    int cur = 0;
    char part[28];
    while (*path) {
        while (*path == '/') path++;
        if (!*path) break;
        int n = 0;
        while (*path && *path != '/') { if (n < 27) part[n++] = *path; path++; }
        part[n] = 0;
        int nx = fs_find(cur, part);
        if (nx < 0) nx = fs_mkdir(cur, part);
        if (nx < 0) return -1;
        cur = nx;
    }
    return cur;
}

static void expand(const char *in, const char *user, char *out, int cap)
{
    int o = 0;
    while (*in && o < cap - 1) {
        if (kstartswith(in, "{USER}")) { for (const char *u = user; *u && o < cap - 1; u++) out[o++] = *u; in += 6; }
        else out[o++] = *in++;
    }
    out[o] = 0;
}

int fs_user_dir(const char *sub)
{
    char p[96];
    ksnprintf(p, sizeof p, "/Users/%s%s%s", CFG.profile, sub[0] ? "/" : "", sub);
    int n = fs_resolve(0, p);
    return n < 0 ? 0 : n;
}

static void make_kernel_node(void)
{
    int kd = mkpath("/System/Kernel");
    int kl = 0;
    sys_kernel(&kl);
    if (kd < 0 || fs_find(kd, "auroura.kernel") >= 0) return;
    int f = fs_create(kd, "auroura.kernel");
    if (f > 0) {
        fs_nodes[f].flags = FSF_RAW;
        fs_nodes[f].raw_lba = 8;
        fs_nodes[f].raw_len = (u32)kl;
        fs_nodes[f].size = kl;
    }
}

static const char *CRIT[] = { "/System/version.txt", "/System/components.txt", "/Boot/boot.cfg", "/System/Kernel/auroura.kernel" };

/* start-up integrity check: 1 = ok, else writes the reason */
int fs_integrity(char *why, int cap)
{
    for (unsigned i = 0; i < sizeof CRIT / sizeof CRIT[0]; i++)
        if (fs_resolve(0, CRIT[i]) < 0) { ksnprintf(why, cap, "A critical system file is missing: %s", CRIT[i]); return 0; }
    return 1;
}

/* Startup Repair: put back every missing system item from the built-in manifests */
static int repair_impl(int purge)
{
    int was = fs_trusted, restored = 0;
    fs_trusted = 1;
    if (purge) {                                        /* Startup Repair is the only thing allowed to delete reserved files */
        fs_repairing = 1;
        for (int i = 1; i < FS_MAX; i++) if (fs_is_cursed(i)) { fs_remove(i); restored++; }
        fs_repairing = 0;
    }
    for (int i = 0; i < TREE_N; i++) {
        if (!kstartswith(TREE[i].path, "/System") && !kstartswith(TREE[i].path, "/Boot")) continue;
        if (fs_resolve(0, TREE[i].path) >= 0) continue;
        char p[160];
        kscopy(p, TREE[i].path, sizeof p);
        if (TREE[i].dir) { mkpath(p); restored++; continue; }
        int k = klen(p);
        while (k > 0 && p[k - 1] != '/') k--;
        char dirpath[160];
        kscopy(dirpath, p, k > 1 ? k : 2);
        int d = mkpath(dirpath);
        int f = d >= 0 ? fs_create(d, p + k) : -1;
        if (f > 0) { fs_write(f, TREE[i].text, klen(TREE[i].text)); restored++; }
    }
    if (fs_resolve(0, "/System/Kernel/auroura.kernel") < 0) { make_kernel_node(); restored++; }
    fs_trusted = was;
    fs_doom = 0;
    klog("startup repair restored %d item(s)", restored);
    return restored;
}

int fs_repair(void) { return repair_impl(1); }      /* Startup Repair: also removes reserved files */
int fs_restore(void) { return repair_impl(0); }     /* DEV/COMPUTERPROBFIX: restores files only */

void fs_make_profile(const char *profile)
{
    int was = fs_trusted;
    fs_trusted = 1;
    for (int i = 0; i < TREE_N; i++) {
        if (!kstartswith(TREE[i].path, "/Users/{USER}")) continue;
        char p[160];
        expand(TREE[i].path, profile, p, sizeof p);
        if (TREE[i].dir) { mkpath(p); continue; }
        int k = klen(p);
        while (k > 0 && p[k - 1] != '/') k--;
        char dirpath[160];
        kscopy(dirpath, p, k > 1 ? k : 2);
        int d = mkpath(dirpath);
        if (d >= 0 && fs_find(d, p + k) < 0) { int f = fs_create(d, p + k); if (f > 0) fs_write(f, TREE[i].text, klen(TREE[i].text)); }
    }
    fs_trusted = was;
}

void fs_init(const char *user)
{
    fs_trusted = 1;
    char prof[28];
    int o = 0;
    for (const char *u = user; *u && o < 24; u++)
        if (kisalpha(*u) || kisdigit(*u) || *u == '_' || *u == '-') prof[o++] = *u;
    prof[o] = 0;
    if (!o) kscopy(prof, "User", sizeof prof);
    kscopy(CFG.profile, prof, sizeof CFG.profile);
    for (int i = 0; i < FS_MAX; i++) {          /* keep file buffers, clear the rest */
        char *keep = fs_nodes[i].data;
        memset(&fs_nodes[i], 0, sizeof fs_nodes[i]);
        fs_nodes[i].data = keep;
    }
    fs_nodes[0].used = 1;
    fs_nodes[0].dir = 1;
    kscopy(fs_nodes[0].name, "/", 28);
    for (int i = 0; i < TREE_N; i++) {
        char p[160];
        expand(TREE[i].path, prof, p, sizeof p);
        if (TREE[i].dir) { mkpath(p); continue; }
        int k = klen(p);
        while (k > 0 && p[k - 1] != '/') k--;
        char dirpath[160];
        kscopy(dirpath, p, k > 1 ? k : 2);
        int d = mkpath(dirpath);
        if (d < 0) continue;
        int f = fs_create(d, p + k);
        if (f > 0) fs_write(f, TREE[i].text, klen(TREE[i].text));
    }
    make_kernel_node();
    for (int i = 0; i < FS_MAX; i++) fs_nodes[i].dirty = 1;
    fs_dirty = 1;
    fs_trusted = 0;
}
