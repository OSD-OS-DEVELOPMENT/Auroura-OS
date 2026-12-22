/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - small freestanding runtime (no libc, no libgcc) */
#include "aurora.h"

#ifndef HOST
void *memset(void *d, int c, size_t n)
{
    void *r = d;
    u32 v = (u32)(c & 255) * 0x01010101u;
    size_t w = n >> 2;
    __asm__ volatile("cld; rep stosl" : "+D"(d), "+c"(w) : "a"(v) : "memory");
    n &= 3;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(v) : "memory");
    return r;
}

void *memcpy(void *d, const void *s, size_t n)
{
    void *r = d;
    size_t w = n >> 2;
    __asm__ volatile("cld; rep movsl" : "+D"(d), "+S"(s), "+c"(w) :: "memory");
    n &= 3;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) :: "memory");
    return r;
}

void *memmove(void *d, const void *s, size_t n)
{
    u8 *dd = d;
    const u8 *ss = s;
    if (dd <= ss || dd >= ss + n) return memcpy(d, s, n);
    while (n--) dd[n] = ss[n];
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const u8 *x = a, *y = b;
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}
#endif

int klen(const char *s) { int n = 0; while (s[n]) n++; return n; }
int kisalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int kisdigit(int c) { return c >= '0' && c <= '9'; }
int klower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

void kscopy(char *d, const char *s, int cap)
{
    int i = 0;
    if (cap <= 0) return;
    while (s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = 0;
}

int kstreq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

int kstrieq(const char *a, const char *b)
{
    while (*a && klower(*a) == klower(*b)) { a++; b++; }
    return klower(*a) == klower(*b);
}

int kstartswith(const char *s, const char *p)
{
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

const char *kstrcasestr(const char *h, const char *n)
{
    int nl = klen(n);
    if (!nl) return h;
    for (; *h; h++) {
        int i = 0;
        while (i < nl && h[i] && klower(h[i]) == klower(n[i])) i++;
        if (i == nl) return h;
    }
    return 0;
}

int katoi(const char *s)
{
    int neg = 0, v = 0;
    while (*s == ' ') s++;
    if (*s == '-') { neg = 1; s++; }
    while (kisdigit(*s)) v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

/* ------------------------------------------------------------ snprintf */
int kvsnprintf(char *out, int cap, const char *fmt, va_list ap)
{
    int n = 0;
#define PUT(ch) do { if (n < cap - 1) out[n] = (ch); n++; } while (0)
    for (; *fmt; fmt++) {
        if (*fmt != '%') { PUT(*fmt); continue; }
        fmt++;
        int left = 0, zero = 0, width = 0;
        for (;; fmt++) {
            if (*fmt == '-') left = 1;
            else if (*fmt == '0') zero = 1;
            else break;
        }
        while (kisdigit(*fmt)) width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l') fmt++;
        char tmp[16];
        const char *s = tmp;
        int len = 0;
        switch (*fmt) {
        case 'd': case 'i': case 'u': case 'x': case 'X': {
            u32 v;
            int neg = 0;
            if (*fmt == 'd' || *fmt == 'i') {
                s32 sv = va_arg(ap, s32);
                if (sv < 0) { neg = 1; v = (u32)(-(sv + 1)) + 1u; } else v = (u32)sv;
            } else v = va_arg(ap, u32);
            u32 base = (*fmt == 'x' || *fmt == 'X') ? 16 : 10;
            char rev[12];
            int rl = 0;
            do {
                u32 dgt = v % base;
                rev[rl++] = (char)(dgt < 10 ? '0' + dgt : (*fmt == 'X' ? 'A' : 'a') + dgt - 10);
                v /= base;
            } while (v);
            if (neg) tmp[len++] = '-';
            while (rl) tmp[len++] = rev[--rl];
            tmp[len] = 0;
            break;
        }
        case 'c': tmp[0] = (char)va_arg(ap, int); tmp[1] = 0; len = 1; break;
        case 's': s = va_arg(ap, const char *); if (!s) s = "(null)"; len = klen(s); break;
        case '%': tmp[0] = '%'; tmp[1] = 0; len = 1; break;
        default:  tmp[0] = *fmt; tmp[1] = 0; len = 1; break;
        }
        int pad = width > len ? width - len : 0;
        if (!left) while (pad-- > 0) PUT(zero && *fmt != 's' ? '0' : ' ');
        for (int i = 0; i < len; i++) PUT(s[i]);
        if (left) while (pad-- > 0) PUT(' ');
        if (!*fmt) break;
    }
    if (cap > 0) out[n < cap ? n : cap - 1] = 0;
    return n;
#undef PUT
}

int ksnprintf(char *out, int cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = kvsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}

/* ---------------------------------------------------------------- heap */
static u8 *heap_base, *heap_top, *heap_end;

void kheap_init(void *base, size_t size)
{
    heap_base = heap_top = base;
    heap_end = heap_base + size;
}

void *kalloc(size_t n)
{
    n = (n + 15) & ~(size_t)15;
    if (heap_top + n > heap_end) return 0;
    void *p = heap_top;
    heap_top += n;
    memset(p, 0, n);
    return p;
}

size_t kheap_used(void) { return (size_t)(heap_top - heap_base); }
size_t kheap_size(void) { return (size_t)(heap_end - heap_base); }

/* ---------------------------------------------------------------- math */
#ifdef HOST
s32 muldiv(s32 a, s32 b, s32 c) { return (s32)(((long long)a * b) / c); }
#else
s32 muldiv(s32 a, s32 b, s32 c)
{
    s32 q;
    __asm__("imull %2\n\tidivl %3" : "=a"(q) : "0"(a), "r"(b), "r"(c) : "edx", "cc");
    return q;
}
#endif

static u32 rng = 0x2545F491u;
u32 krand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

u32 khash(const char *s)
{
    u32 h = 2166136261u;
    while (*s) { h ^= (u8)*s++; h *= 16777619u; }
    return h ? h : 1;          /* 0 is reserved for "no password" */
}

/* ------------------------------------------------------------ kernel log */
static char klog_ring[6144];
static int klog_n;

void klog(const char *fmt, ...)
{
    char line[160];
    int o = ksnprintf(line, sizeof line, "[%5d.%03d] ", (int)(hal_ms() / 1000), (int)(hal_ms() % 1000));
    va_list ap;
    va_start(ap, fmt);
    o += kvsnprintf(line + o, (int)sizeof line - o - 2, fmt, ap);
    va_end(ap);
    if (o > (int)sizeof line - 3) o = (int)sizeof line - 3;
    line[o++] = '\n'; line[o] = 0;
    if (klog_n + o >= (int)sizeof klog_ring) {            /* drop the oldest half */
        int half = klog_n / 2;
        memmove(klog_ring, klog_ring + half, (size_t)(klog_n - half));
        klog_n -= half;
    }
    memcpy(klog_ring + klog_n, line, (size_t)o + 1);
    klog_n += o;
    hal_serial_puts(line);
}

const char *klog_buf(void) { klog_ring[klog_n] = 0; return klog_ring; }
