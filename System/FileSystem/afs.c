/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - AurouraFS v1 and the installer's disk steps.
 *
 * Disk layout (512-byte sectors):
 *   0            MBR: stage 1 boot code + partition table (one active partition, type 0xDA)
 *   1-4          stage 2
 *   8-1031       kernel image (stage 1 loads 1024 sectors)
 *   2048         superblock: magic, layout, settings (Config)
 *   2050-2081    node table: 256 x 64 bytes
 *   2112 + 16*i  data slot for node i (8 KiB each)
 * Fixed slots keep v1 simple and robust: no allocator, no fragmentation. */
#include "aurora.h"

void afs_repair_begin(InstallState *s, int disk);
#define SB_LBA     2048
#define ACCT_LBA   2049
#define TABLE_LBA  2050
#define TABLE_SECT 32
#define DATA_LBA   2112
#define SLOT_SECT  16
#define KERNEL_LBA 8
#define KERNEL_MAX 1024

typedef struct { char name[28]; u8 used, dir; s16 parent; u32 size; u16 mtime, flags; u32 raw_lba, raw_len; u8 pad[16]; } DNode;
_Static_assert(sizeof(DNode) == 64, "DNode must be 64 bytes (table is 32 sectors)");
typedef struct { char magic[4]; u32 n; Account a[MAX_ACCT]; } AcctBlock;
_Static_assert(sizeof(AcctBlock) <= 512, "account block must fit one sector");
typedef struct {
    char magic[8];
    u32 version, nodes, table_lba, data_lba, slot_sect, total_sectors, generation;
    Config cfg;
} Super;
_Static_assert(sizeof(Super) <= 512, "the superblock (with the settings) must fit one sector");
_Static_assert(sizeof(Super) <= 512, "superblock must fit one sector");

int afs_installed, afs_disk = -1;
static Config last_cfg;
static DNode *tab;              /* shared by mount and flush; heap-allocated to keep the kernel BSS small */
static u8 *slotbuf, *kbuf;
static int bufs(void)
{
    if (!tab) tab = kalloc(sizeof(DNode) * FS_MAX);
    if (!slotbuf) slotbuf = kalloc(SLOT_SECT * 512);
    if (!kbuf) kbuf = kalloc(64 * 512);
    return tab && slotbuf && kbuf;
}

static int sb_read(int d, Super *sb)
{
    u8 sec[512];
    if (hal_disk_read(d, SB_LBA, 1, sec) < 0) return 0;
    memcpy(sb, sec, sizeof *sb);
    return memcmp(sb->magic, "AURORAFS", 8) == 0 && sb->version == 1 && sb->nodes == FS_MAX;
}

int afs_mount(void)
{
    if (!bufs()) return 0;
    for (int d = 0; d < hal_disk_count(); d++) {
        Super sb;
        u8 mbr[512];
        if (hal_disk_read(d, 0, 1, mbr) < 0 || mbr[510] != 0x55 || mbr[511] != 0xAA) continue;
        if (!sb_read(d, &sb)) continue;
        if (hal_disk_read(d, TABLE_LBA, TABLE_SECT, tab) < 0) continue;
        CFG = sb.cfg;
        {
            u8 as[512];
            AcctBlock ab;
            acct_reset();
            if (hal_disk_read(d, ACCT_LBA, 1, as) == 0) {
                memcpy(&ab, as, sizeof ab);
                if (memcmp(ab.magic, "ACCT", 4) == 0) { memcpy(ACCT, ab.a, sizeof ACCT); for (int i = 0; i < MAX_ACCT; i++) ACCT[i].pad[0] = 0; }
            }
        }
        for (int i = 0; i < FS_MAX; i++) {
            FsNode *n = &fs_nodes[i];
            char *keep = n->data;
            memset(n, 0, sizeof *n);
            n->data = keep;
            if (!tab[i].used) continue;
            memcpy(n->name, tab[i].name, 28);
            n->name[27] = 0;
            n->used = 1; n->dir = tab[i].dir; n->parent = tab[i].parent;
            n->size = (int)tab[i].size; n->mtime = tab[i].mtime; n->flags = tab[i].flags;
            n->raw_lba = tab[i].raw_lba; n->raw_len = tab[i].raw_len;
            if (!n->dir && !(n->flags & FSF_NODATA)) {
                if (!n->data) n->data = kalloc(FS_CAP);
                if (!n->data) { n->used = 0; continue; }
                int sect = (n->size + 511) / 512;
                if (sect > SLOT_SECT) sect = SLOT_SECT;
                if (sect > 0) hal_disk_read(d, DATA_LBA + (u32)i * SLOT_SECT, sect, n->data);
                if (n->size > FS_CAP - 1) n->size = FS_CAP - 1;
                n->data[n->size] = 0;
            }
        }
        fs_nodes[0].used = 1; fs_nodes[0].dir = 1;
        if (!acct_count()) acct_add(CFG.user, CFG.passhash, 1);       /* disk from before accounts existed */
        fs_dirty = 0;
        last_cfg = CFG;
        afs_installed = 1; afs_disk = d;
        return 1;
    }
    return 0;
}

static int write_table_and_sb(int d, u32 total, u32 gen)
{
    if (!bufs()) return -1;
    for (int i = 0; i < FS_MAX; i++) {
        const FsNode *n = &fs_nodes[i];
        memset(&tab[i], 0, sizeof tab[i]);
        if (!n->used) continue;
        memcpy(tab[i].name, n->name, 28);
        tab[i].used = 1; tab[i].dir = n->dir; tab[i].parent = n->parent;
        tab[i].size = (u32)n->size; tab[i].mtime = n->mtime; tab[i].flags = n->flags;
        tab[i].raw_lba = n->raw_lba; tab[i].raw_len = n->raw_len;
    }
    if (hal_disk_write(d, TABLE_LBA, TABLE_SECT, tab) < 0) return -1;
    u8 sec[512];
    Super sb;
    memset(&sb, 0, sizeof sb);
    memcpy(sb.magic, "AURORAFS", 8);
    sb.version = 1; sb.nodes = FS_MAX; sb.table_lba = TABLE_LBA; sb.data_lba = DATA_LBA;
    sb.slot_sect = SLOT_SECT; sb.total_sectors = total; sb.generation = gen; sb.cfg = CFG;
    memset(sec, 0, 512);
    memcpy(sec, &sb, sizeof sb);
    if (hal_disk_write(d, SB_LBA, 1, sec) < 0) return -1;
    AcctBlock ab;
    memset(&ab, 0, sizeof ab);
    memcpy(ab.magic, "ACCT", 4);
    ab.n = (u32)acct_count();
    memcpy(ab.a, ACCT, sizeof ACCT);
    memset(sec, 0, 512);
    memcpy(sec, &ab, sizeof ab);
    return hal_disk_write(d, ACCT_LBA, 1, sec);
}

static void wipe_slot(int d, int i);
static int write_slot(int d, int i)
{
    if (!bufs()) return -1;
    u8 *buf = slotbuf;
    const FsNode *n = &fs_nodes[i];
    if (!n->used || n->dir || (n->flags & FSF_NODATA) || !n->data) return 0;
    memset(buf, 0, SLOT_SECT * 512);
    memcpy(buf, n->data, (size_t)n->size);
    int sect = (n->size + 511) / 512;
    if (!sect) return 0;
    return hal_disk_write(d, DATA_LBA + (u32)i * SLOT_SECT, sect, buf);
}

void afs_flush(void)
{
    if (!afs_installed) return;
    static Account last_acct[MAX_ACCT];
    int cfg_changed = memcmp(&CFG, &last_cfg, sizeof CFG) != 0 || memcmp(ACCT, last_acct, sizeof ACCT) != 0;
    if (!fs_dirty && !cfg_changed) return;
    for (int i = 0; i < FS_MAX; i++)
        if (fs_nodes[i].dirty) { if (fs_nodes[i].used) write_slot(afs_disk, i); else wipe_slot(afs_disk, i); fs_nodes[i].dirty = 0; }
    write_table_and_sb(afs_disk, hal_disk(afs_disk)->sectors, 1);
    last_cfg = CFG;
    memcpy(last_acct, ACCT, sizeof ACCT);
    fs_dirty = 0;
}

/* ------------------------------------------------------------- installer */
static int sub, subn, repair_mode;

void afs_destroy_boot(void)
{
    if (!afs_installed) return;
    u8 zero[512 * 8];
    memset(zero, 0, sizeof zero);
    for (u32 l = 8; l < 8 + 1024; l += 8) hal_disk_write(afs_disk, l, 8, zero);   /* the kernel is really gone */
    klog("boot area wiped");
}

/* ---- the update region: one large file (a downloaded ISO) ---- */
static u8 *ubuf;
static u32 ubuf_cap;

u8 *upd_buf(u32 cap)
{
    if (cap > UPD_MAX) return 0;
    if (cap < (8u << 20)) cap = 8u << 20;                      /* one shared staging buffer for downloads and images */
    if (!ubuf || ubuf_cap < cap) { ubuf = kalloc(cap + 4096); ubuf_cap = ubuf ? cap : 0; }   /* the bump allocator never frees: reuse when it fits */
    return ubuf;
}

static u32 blob_secs(u32 len) { return (len + 511) / 512 ? (len + 511) / 512 : 1; }

u32 blob_alloc(u32 len)                                         /* first-fit among the large files already on disk */
{
    u32 ns = blob_secs(len), cand = UPD_LBA, end = UPD_LBA + UPD_MAX / 512;
    for (int again = 1; again;) {
        again = 0;
        for (int i = 1; i < FS_MAX; i++) {
            const FsNode *b = &fs_nodes[i];
            if (!b->used || !(b->flags & FSF_BLOB)) continue;
            u32 bs = b->raw_lba, be = bs + blob_secs(b->raw_len);
            if (cand < be && bs < cand + ns) { cand = be; again = 1; }
        }
    }
    return cand + ns <= end ? cand : 0;
}

int blob_commit(int node, u32 len)
{
    if (!ubuf || node <= 0) return 0;
    FsNode *n = &fs_nodes[node];
    if (!afs_installed) {                                       /* live session: keep the bytes in RAM */
        n->data = kalloc(len + 1);
        if (!n->data) return -1;
        memcpy(n->data, ubuf, len);
        return 0;
    }
    u32 lba = n->raw_lba, sectors = blob_secs(len), full = len / 512;
    if (lba + sectors > hal_disk(afs_disk)->sectors) return -1;
    for (u32 i = 0; i < full; i += 64) {
        int c = full - i > 64 ? 64 : (int)(full - i);
        if (hal_disk_write(afs_disk, lba + i, c, ubuf + i * 512) < 0) return -1;
    }
    if (len % 512) {
        u8 tail[512];
        memset(tail, 0, 512);
        memcpy(tail, ubuf + full * 512, len % 512);
        if (hal_disk_write(afs_disk, lba + full, 1, tail) < 0) return -1;
    }
    return 0;
}

int blob_read(int node, u32 off, u8 *dst, int n)
{
    if (node <= 0 || !(fs_nodes[node].flags & FSF_BLOB)) return -1;
    const FsNode *b = &fs_nodes[node];
    if (off >= b->raw_len) return 0;
    if (off + (u32)n > b->raw_len) n = (int)(b->raw_len - off);
    if (!afs_installed) { if (!b->data) return -1; memcpy(dst, b->data + off, (size_t)n); return n; }
    int done = 0;
    u8 sec[512];
    while (done < n) {
        u32 pos = off + (u32)done;
        if (hal_disk_read(afs_disk, b->raw_lba + pos / 512, 1, sec) < 0) return -1;
        int take = 512 - (int)(pos % 512);
        if (take > n - done) take = n - done;
        memcpy(dst + done, sec + pos % 512, (size_t)take);
        done += take;
    }
    return done;
}

void afs_blob_wipe(int node)                                   /* deleting a large file really wipes its first 128 KB */
{
    FsNode *b = &fs_nodes[node];
    if (!afs_installed) { if (b->data) memset(b->data, 0, b->raw_len < 131072 ? b->raw_len : 131072); return; }
    u8 zero[512 * 8];
    memset(zero, 0, sizeof zero);
    u32 ns = blob_secs(b->raw_len);
    for (u32 l = 0; l < ns && l < 256; l += 8) hal_disk_write(afs_disk, b->raw_lba + l, 8, zero);
}

static void wipe_slot(int d, int i)
{
    static u8 z[SLOT_SECT * 512];
    hal_disk_write(d, DATA_LBA + (u32)i * SLOT_SECT, SLOT_SECT, z);
}
static const struct { const char *msg; int weight; } STEPS[] = {
    { "Preparing the disk", 4 }, { "Installing the bootloader  (Boot)", 26 },
    { "Creating system folders  (System, Program Files, WindowsApps, ProgramData, Users, VirtualMachines)", 6 },
    { "Copying files", 50 }, { "Writing the file table and settings", 4 }, { "Verifying the installation", 10 }
};
#define NSTEPS 6

void afs_install_begin(InstallState *s, int disk)
{
    memset(s, 0, sizeof *s);
    s->disk = disk; s->steps = NSTEPS;
    repair_mode = 0;
    sub = 0; subn = 1;
    kscopy(s->msg, STEPS[0].msg, sizeof s->msg);
}

void afs_update_begin(InstallState *s, int disk)
{
    afs_repair_begin(s, disk);
    repair_mode = 2;
    kscopy(s->msg, "Updating the boot area", sizeof s->msg);
}

void afs_repair_begin(InstallState *s, int disk)
{
    afs_install_begin(s, disk);
    repair_mode = s->repair = 1;
    kscopy(s->msg, "Checking the boot area", sizeof s->msg);
}

static void fail(InstallState *s, const char *m) { s->err = 1; kscopy(s->msg, m, sizeof s->msg); }

static void next_step(InstallState *s)
{
    s->step++;
    sub = 0; subn = 1;
    if (s->step >= NSTEPS) { s->done = 1; s->pct = 100; kscopy(s->msg, "Installation complete", sizeof s->msg); return; }
    kscopy(s->msg, STEPS[s->step].msg, sizeof s->msg);
}

void afs_install_step(InstallState *s)
{
    if (s->done || s->err) return;
    int d = s->disk;
    u32 total = hal_disk(d)->sectors;
    int klen = 0;
    const u8 *kern = sys_kernel(&klen);
    int ksect = (klen + 511) / 512;
    switch (s->step) {
    case 0: {
        u8 mbr[512];
        memcpy(mbr, sys_stage1(), 512);
        u8 old[512];
        if (repair_mode && hal_disk_read(d, 0, 1, old) == 0 && old[510] == 0x55) memcpy(mbr + 446, old + 446, 64);   /* keep the partition table */
        else memset(mbr + 446, 0, 64);
        u8 *pe = mbr + 446;
        pe[0] = 0x80; pe[1] = 0xFE; pe[2] = 0xFF; pe[3] = 0xFF; pe[4] = 0xDA;
        pe[5] = 0xFE; pe[6] = 0xFF; pe[7] = 0xFF;
        u32 start = 2048, len = total - 2048;
        if (!repair_mode) { memcpy(pe + 8, &start, 4); memcpy(pe + 12, &len, 4); }
        mbr[510] = 0x55; mbr[511] = 0xAA;
        u8 zero[512 * 8];
        memset(zero, 0, sizeof zero);
        if (hal_disk_write(d, 0, 1, mbr) < 0) return fail(s, "Could not write the boot sector");
        if (!repair_mode) for (u32 l = SB_LBA; l < DATA_LBA; l += 8)           /* clear any old superblock and table */
            if (hal_disk_write(d, l, 8, zero) < 0) return fail(s, "Could not clear the partition");
        break;
    }
    case 1:
        if (sub == 0) {
            subn = 1 + (ksect + 63) / 64;
            if (hal_disk_write(d, 1, 4, sys_stage2()) < 0) return fail(s, "Could not write stage 2");
        } else {
            int off = (sub - 1) * 64, n = ksect - off > 64 ? 64 : ksect - off;
            if (!bufs()) return fail(s, "Out of memory");
            u8 *buf = kbuf;
            memset(buf, 0, 64 * 512);
            int bytes = klen - off * 512 > n * 512 ? n * 512 : klen - off * 512;
            if (bytes > 0) memcpy(buf, kern + off * 512, (size_t)bytes);
            if (hal_disk_write(d, KERNEL_LBA + (u32)off, n, buf) < 0) return fail(s, "Could not write the kernel");
        }
        break;
    case 2:
        if (repair_mode) break;
        fs_init(CFG.profile);
        break;
    case 3:
        if (repair_mode) break;
        subn = FS_MAX / 16;
        for (int i = sub * 16; i < sub * 16 + 16; i++)
            if (write_slot(d, i) < 0) return fail(s, "Could not write files");
        break;
    case 4:
        if (repair_mode) { fs_repair(); if (repair_mode == 2) fs_refresh_version(); fs_dirty = 1; afs_flush(); break; }
        if (write_table_and_sb(d, total, 1) < 0) return fail(s, "Could not write the file table");
        break;
    case 5: {
        Super sb;
        u8 mbr[512], k0[512];
        if (hal_disk_read(d, 0, 1, mbr) < 0 || mbr[510] != 0x55 || mbr[511] != 0xAA) return fail(s, "Verification failed: boot sector");
        if (!sb_read(d, &sb)) return fail(s, "Verification failed: file system");
        if (hal_disk_read(d, KERNEL_LBA, 1, k0) < 0 || memcmp(k0, kern, klen < 512 ? (size_t)klen : 512) != 0)
            return fail(s, "Verification failed: kernel");
        break;
    }
    }
    sub++;
    int base = 0;
    for (int i = 0; i < s->step; i++) base += STEPS[i].weight;
    s->pct = base + STEPS[s->step].weight * (sub > subn ? subn : sub) / subn;
    if (sub >= subn) {
        if (s->step == NSTEPS - 1) {
            afs_installed = 1; afs_disk = d; last_cfg = CFG; fs_dirty = 0;
            for (int i = 0; i < FS_MAX; i++) fs_nodes[i].dirty = 0;
        }
        next_step(s);
    }
}
