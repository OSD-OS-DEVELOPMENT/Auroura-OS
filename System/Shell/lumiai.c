/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Lumi AI: ask an AI model when the on-device assistant does not understand.
 *
 * Opt-in (Settings > Lumi AI). Auroura has no TLS, so it speaks plain HTTP to a relay you run
 * (System/Tools/ai-relay.py) which holds the API key and talks to the provider (Gemini, OpenAI-style, Anthropic).
 * Request:  GET /ask?q=<question>&h=<previous answer>      Reply: plain text.
 * Only the question (200 chars) and a short piece of the previous answer leave this computer, nothing else. */
#include "aurora.h"

static int busy;
static char buf[660];
static int blen, last_space = 1;
static u32 t0;

static void sink(void *c, const u8 *d, int n)
{
    (void)c;
    for (int i = 0; i < n && blen < 640; i++) {
        u8 ch = d[i];
        if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
        if (ch < 32 || ch > 126) ch = '?';
        if (ch == ' ' && last_space) continue;                    /* collapse runs of whitespace */
        last_space = ch == ' ';
        buf[blen++] = (char)ch;
    }
    buf[blen] = 0;
}

static int urlenc(char *out, int cap, const char *in, int maxin)
{
    static const char X[] = "0123456789ABCDEF";
    int o = 0;
    for (int i = 0; in[i] && i < maxin && o < cap - 4; i++) {
        u8 c = (u8)in[i];
        if (kisdigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.') out[o++] = (char)c;
        else if (c == ' ') out[o++] = '+';
        else { out[o++] = '%'; out[o++] = X[c >> 4]; out[o++] = X[c & 15]; }
    }
    out[o] = 0;
    return o;
}

int ai_ready(void) { return CFG.ai_on && CFG.ai_host[0] && net_info()->present && net_info()->up && !http_busy() && !busy; }

int ai_start(const char *q, const char *ctx)
{
    char host[48], path[900];
    const char *r = CFG.ai_host;
    int i = 0;
    while (r[i] && r[i] != ':' && i < 47) { host[i] = r[i]; i++; }
    host[i] = 0;
    u16 port = r[i] == ':' ? (u16)katoi(r + i + 1) : 80;
    if (!host[0] || http_busy()) return -1;
    int o = ksnprintf(path, sizeof path, "/ask?q=");
    o += urlenc(path + o, (int)sizeof path - o, q, 200);
    o += ksnprintf(path + o, (int)sizeof path - o, "&h=");
    urlenc(path + o, (int)sizeof path - o, ctx ? ctx : "", 150);
    blen = 0; buf[0] = 0; last_space = 1;
    if (http_start(host, port, path, "Accept: text/plain\r\n", sink, 0) < 0) return -1;
    busy = 1; t0 = NOW;
    return 0;
}

void ai_cancel(void) { if (busy) { http_abort(); busy = 0; } }

int ai_poll(char *out, int cap)
{
    if (!busy) { kscopy(out, "no request is running", cap); return -1; }
    int r = http_poll();
    if (r == 0) {
        if (NOW - t0 > 45000) { http_abort(); busy = 0; kscopy(out, "the AI took too long to answer (timed out).", cap); return -1; }
        return 0;
    }
    busy = 0;
    int st = http_info()->status;
    if (r < 0) {
        kscopy(out, r == -3 ? "could not connect to the relay. Check its address in Settings > Lumi AI." : r == -4 ? "the relay stopped responding (timed out)." : "the connection was reset.", cap);
        return -1;
    }
    if (st == 200 && blen > 0) { kscopy(out, buf, cap); return 1; }
    if (st == 404) kscopy(out, "the relay does not support /ask (is it ai-relay.py?).", cap);
    else if (st == 429) kscopy(out, "the AI service is rate limiting requests. Try again in a minute.", cap);
    else if (st == 401 || st == 403) kscopy(out, "the AI service refused the API key (check the relay).", cap);
    else if (st >= 500 || (st == 200 && !blen)) ksnprintf(out, cap, "the AI service had a problem (HTTP %d)%s%s", st, blen ? ": " : ".", blen ? buf : "");
    else ksnprintf(out, cap, "unexpected reply from the relay (HTTP %d).", st);
    return -1;
}
