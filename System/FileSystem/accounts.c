/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - user accounts: Administrator and Standard */
#include "aurora.h"

Account ACCT[MAX_ACCT];
int cur_acct = -1;

int acct_count(void) { int n = 0; for (int i = 0; i < MAX_ACCT; i++) n += ACCT[i].used; return n; }
int acct_admins(void) { int n = 0; for (int i = 0; i < MAX_ACCT; i++) n += ACCT[i].used && ACCT[i].admin; return n; }
void acct_reset(void) { memset(ACCT, 0, sizeof ACCT); cur_acct = -1; }
int acct_is_admin(void) { return cur_acct >= 0 && ACCT[cur_acct].admin; }

static int profile_taken(const char *p)
{
    for (int i = 0; i < MAX_ACCT; i++) if (ACCT[i].used && kstrieq(ACCT[i].profile, p)) return 1;
    return 0;
}

int acct_add(const char *name, u32 hash, int admin)
{
    int slot = -1;
    for (int i = 0; i < MAX_ACCT; i++) if (!ACCT[i].used) { slot = i; break; }
    if (slot < 0 || !name[0]) return -1;
    for (int i = 0; i < MAX_ACCT; i++) if (ACCT[i].used && kstrieq(ACCT[i].name, name)) return -1;
    char base[26];
    int o = 0;
    for (const char *u = name; *u && o < 20; u++)
        if (kisalpha(*u) || kisdigit(*u) || *u == '_' || *u == '-') base[o++] = *u;
    base[o] = 0;
    if (!o) kscopy(base, "User", sizeof base);
    char prof[26];
    kscopy(prof, base, sizeof prof);
    for (int n = 2; profile_taken(prof) && n < 50; n++) ksnprintf(prof, sizeof prof, "%s%d", base, n);
    memset(&ACCT[slot], 0, sizeof ACCT[slot]);
    kscopy(ACCT[slot].name, name, sizeof ACCT[slot].name);
    kscopy(ACCT[slot].profile, prof, sizeof ACCT[slot].profile);
    ACCT[slot].admin = (u8)(admin != 0);
    ACCT[slot].passhash = hash;
    ACCT[slot].used = 1;
    fs_make_profile(prof);                       /* creates /Users/<profile> unless it already exists */
    klog("account added: %s (%s)", name, admin ? "administrator" : "standard");
    return slot;
}

int acct_remove(int i)
{
    if (i < 0 || i >= MAX_ACCT || !ACCT[i].used || i == cur_acct) return -1;
    if (ACCT[i].admin && acct_admins() <= 1) return -1;
    klog("account removed: %s", ACCT[i].name);
    ACCT[i].used = 0;                            /* the profile folder is kept, like Windows */
    return 0;
}

void acct_sign_in(int i)
{
    if (i < 0 || i >= MAX_ACCT || !ACCT[i].used) return;
    cur_acct = i;
    kscopy(CFG.user, ACCT[i].name, sizeof CFG.user);
    kscopy(CFG.profile, ACCT[i].profile, sizeof CFG.profile);
    CFG.passhash = ACCT[i].passhash;
    elev_until = 0;
    klog("signed in: %s", ACCT[i].name);
}
