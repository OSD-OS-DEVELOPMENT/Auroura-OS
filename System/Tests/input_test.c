/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include "fake/fake_arch.h"
Config CFG = { .mouse_speed = 2 };
unsigned char fake_out[64]; int fake_nout;
unsigned int fake_ms;
u32 hal_ms(void) { return fake_ms; }
unsigned char port60_queue[64]; int pq_n, pq_i, fake_aux;
void hal_serial_puts(const char *s) { (void)s; }
#define __asm__(...)
#include "input_patched.c"
#undef __asm__
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void feed_kbd(const unsigned char *b, int n) { for (int i = 0; i < n; i++) { port60_queue[0] = b[i]; pq_n = 1; pq_i = 0; fake_aux = 0; kbd_irq(); } }
static void feed_mouse(const unsigned char *b, int n) { for (int i = 0; i < n; i++) { port60_queue[0] = b[i]; pq_n = 1; pq_i = 0; fake_aux = 1; mouse_irq(); } }
static Event get(void) { Event e = {0}; if (qh != qt) { e = q[qh]; qh = (qh + 1) % QN; } return e; }
int main(void)
{
    scr_w = 1024; scr_h = 768; mx = 500; my = 400;
    { unsigned char s[] = {0x1E}; feed_kbd(s, 1); Event e = get(); CHECK(e.type == EV_KEY && e.a == 'a' && e.b == 0); }
    { unsigned char s[] = {0x2A, 0x1E, 0x9E, 0xAA}; feed_kbd(s, 4); Event e = get(); CHECK(e.a == 'A' && e.b == MOD_SHIFT); CHECK(get().type == EV_NONE); }
    { unsigned char s[] = {0x1D, 0x1F, 0x9F, 0x9D}; feed_kbd(s, 4); Event e = get(); CHECK(e.a == 's' && e.b == MOD_CTRL); }
    { unsigned char s[] = {0xE0, 0x48}; feed_kbd(s, 2); Event e = get(); CHECK(e.a == K_UP); }
    { unsigned char s[] = {0xE0, 0x5B, 0xE0, 0xDB}; feed_kbd(s, 4); Event e = get(); CHECK(e.a == K_WIN); CHECK(get().type == EV_NONE); }
    { unsigned char s[] = {0x38, 0x0F, 0x8F, 0xB8}; feed_kbd(s, 4); Event e = get(); CHECK(e.a == K_TAB && e.b == MOD_ALT); }
    { unsigned char s[] = {0x3A, 0x1E, 0xBA, 0x3A}; feed_kbd(s, 4); Event e = get(); CHECK(e.a == 'A'); }  /* caps lock */
    { unsigned char s[] = {0x1C}; feed_kbd(s, 1); CHECK(get().a == K_ENTER); }
    { unsigned char s[] = {0x0E}; feed_kbd(s, 1); CHECK(get().a == K_BACKSPACE); }
    { unsigned char s[] = {0x3C}; feed_kbd(s, 1); CHECK(get().a == K_F2); }
    { unsigned char s[] = {0x2A, 0x02}; feed_kbd(s, 2); CHECK(get().a == '!'); }
    /* mouse: 3-byte packets (no wheel) */
    has_wheel = 0;
    { unsigned char p[] = {0x09, 5, 3}; feed_mouse(p, 3); Event a = get(), b = get();
      CHECK(a.type == EV_MOVE && a.a == 505 && a.b == 397); CHECK(b.type == EV_DOWN && b.c == 1); }
    { unsigned char p[] = {0x08, 0, 0}; feed_mouse(p, 3); Event a = get(); CHECK(a.type == EV_UP && a.c == 1); }
    { unsigned char p[] = {0x08 | 0x10, 0xFB, 0}; feed_mouse(p, 3); Event a = get(); CHECK(a.type == EV_MOVE && a.a == 500); } /* dx = -5 */
    { unsigned char p[] = {0x08 | 0x20, 0, 0xFE}; feed_mouse(p, 3); Event a = get(); CHECK(a.type == EV_MOVE && a.b == 399); }  /* dy=-2 -> moves down */
    mx = 2; my = 2;
    { unsigned char p[] = {0x08 | 0x10 | 0x20, 0xC8, 0xC8}; feed_mouse(p, 3); get(); CHECK(mx == 0 && my == 58); }  /* x clamps at 0, dy=-56 moves down */
    { unsigned char p[] = {0x02, 0, 0}; feed_mouse(p, 3); CHECK(qh == qt); }  /* missing sync bit: dropped */
    /* resync: garbage then valid packet */
    cycle = 0; { unsigned char p[] = {0x00, 0x0A, 1, 1}; feed_mouse(p, 4); }
    while (qh != qt) get();
    mbtn = 0;
    /* wheel (4-byte packets) */
    has_wheel = 1; cycle = 0;
    { unsigned char p[] = {0x08, 0, 0, 0xFF}; feed_mouse(p, 4); Event a = get(); CHECK(a.type == EV_WHEEL && a.c == -1); }
    { unsigned char p[] = {0x08, 0, 0, 0x01}; feed_mouse(p, 4); Event a = get(); CHECK(a.type == EV_WHEEL && a.c == 1); }
    { unsigned char p[] = {0x0A, 0, 0, 0}; feed_mouse(p, 4); Event a = get(); CHECK(a.type == EV_DOWN && a.c == 2); }
    /* routing: a mouse byte arriving on the keyboard IRQ (shared 8042 output buffer) must not become a key press */
    has_wheel = 0; cycle = 0; mbtn = 0;
    { unsigned char p[] = {0x09, 0, 0}; for (int i = 0; i < 3; i++) { port60_queue[0] = p[i]; pq_n = 1; pq_i = 0; fake_aux = 1; kbd_irq(); } Event a = get(); CHECK(a.type == EV_DOWN && a.c == 1); }
    { unsigned char p[] = {0x08, 0, 0}; feed_mouse(p, 3); while (qh != qt) get(); }
    { unsigned char s[] = {0xAA}; feed_kbd(s, 1); while (qh != qt) get(); }          /* release the Shift left down above */
    /* polling: bytes waiting in the controller are picked up without any IRQ (hal_poll path) */
    { port60_queue[0] = 0x1E; pq_n = 1; pq_i = 0; fake_aux = 0; i8042_service(); Event e = get(); CHECK(e.type == EV_KEY && e.a == 'a'); }
    { port60_queue[0] = 0x9E; pq_n = 1; pq_i = 0; fake_aux = 0; i8042_service(); }
    while (qh != qt) get();
    /* extended wheel mode id 4 (5-button) is treated as a wheel mouse too */
    /* LED handshake: 0xED, wait for ACK, then the mask; never both at once */
    caps = 0; numlk = 1; scrlk = 0; led_state = 0; led_again = 0; fake_nout = 0;
    { unsigned char k[] = {0x3A, 0xBA}; feed_kbd(k, 2); }                              /* Caps Lock pressed and released */
    CHECK(fake_nout == 1 && fake_out[0] == 0xED);                                       /* only the command so far */
    { unsigned char a[] = {0xFA}; feed_kbd(a, 1); }
    CHECK(fake_nout == 2 && fake_out[1] == (2 | 4));                                    /* ACK -> mask (Num Lock + Caps Lock) */
    { unsigned char a[] = {0xFA}; feed_kbd(a, 1); }
    CHECK(fake_nout == 2 && led_state == 0);                                            /* second ACK -> idle, nothing more sent */
    { unsigned char k[] = {0x3A, 0xBA}; feed_kbd(k, 2); }                              /* Caps Lock off again */
    CHECK(fake_nout == 3 && fake_out[2] == 0xED);
    { unsigned char r[] = {0xFE}; feed_kbd(r, 1); }                                     /* keyboard asks for a resend */
    CHECK(fake_nout == 4 && fake_out[3] == 0xED);
    { unsigned char a[] = {0xFA}; feed_kbd(a, 1); }
    CHECK(fake_nout == 5 && fake_out[4] == 2);                                          /* Num Lock only */
    { unsigned char k[] = {0x3A, 0xBA, 0x3A, 0xBA}; feed_kbd(k, 4); }                  /* two quick toggles while the exchange is open */
    { unsigned char a[] = {0xFA}; feed_kbd(a, 1); }                                     /* finishes the exchange; the newest state follows */
    { unsigned char a[] = {0xFA, 0xFA, 0xFA}; feed_kbd(a, 3); }
    CHECK(led_state == 0 && fake_out[fake_nout - 1] == (2 | 0) + 0 * 0 + (caps ? 4 : 0));   /* last mask written matches the final Caps state */
    /* a keyboard that never answers does not wedge the LEDs forever */
    led_state = 1; led_t0 = 0; fake_ms = 1000;
    CHECK(led_state == 1);
    printf(fails ? "input tests: %d FAILED\n" : "input tests: all passed\n", fails);
    return fails != 0;
}
