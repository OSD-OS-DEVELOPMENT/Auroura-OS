/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - the system clipboard (text). Files and folders use the Files app's own copy/cut list. */
#include "aurora.h"

#define CLIP_MAX 16000
static char *clipbuf;                                  /* allocated on the first copy */
static int cliplen;

void clip_set(const char *s, int n)
{
    if (n < 0) n = 0;
    if (n > CLIP_MAX) n = CLIP_MAX;
    if (!clipbuf) clipbuf = kalloc(CLIP_MAX + 1);
    if (!clipbuf) return;
    memcpy(clipbuf, s, (size_t)n);
    clipbuf[n] = 0;
    cliplen = n;
}

const char *clip_text(int *n)
{
    if (n) *n = clipbuf ? cliplen : 0;
    return clipbuf ? clipbuf : "";
}
