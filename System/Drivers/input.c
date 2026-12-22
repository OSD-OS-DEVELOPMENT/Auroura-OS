/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - PS/2 keyboard and mouse (IRQ driven) */
#include "aurora.h"
#include "arch.h"

#define QN 256
static Event q[QN];
static volatile int qh, qt;
static int scr_w = 1024, scr_h = 768;

void input_push(int type, int a, int b, int c);
static void push(int type, int a, int b, int c) { input_push(type, a, b, c); }
void input_push(int type, int a, int b, int c)
{
    int n = (qt + 1) % QN;
    if (n == qh) return;                 /* queue full: drop */
    q[qt] = (Event){ type, a, b, c };
    qt = n;
}

static int led_state;                                   /* LED exchange: 0 idle, 1 waiting for the ACK of 0xED, 2 waiting for the ACK of the mask */
static int led_again;
static u32 led_t0;
static void i8042_service(void);

int hal_poll(Event *e)
{
    __asm__ volatile("cli");
    i8042_service();                        /* polling fallback for IRQs that never arrive */
    if (led_state && hal_ms() - led_t0 > 300) { led_state = 0; led_again = 0; }      /* the keyboard never answered: give up */
    int ok = qh != qt;
    if (ok) { *e = q[qh]; qh = (qh + 1) % QN; }
    __asm__ volatile("sti");
    return ok;
}

/* ------------------------------------------------------------- keyboard */
static const char LOWER[58] = "\0\x1b" "1234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char UPPER[58] = "\0\x1b" "!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";

static int shift, ctrl, alt, win, caps, ext, numlk = 1, scrlk;

static void kbd_wait(void) { for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return; }

/* Lock LEDs: command 0xED, wait for the keyboard's ACK (0xFA), send the mask, wait for the second ACK. Sending the
 * mask straight after the command (as 0.5 did) makes real keyboards, and BIOS USB-to-PS/2 emulation, mistake it
 * for something else, and the LED stays stuck. 0xFE = "resend". A keyboard that never answers is given up on. */
static u8 led_mask;

static u8 led_bits(void) { return (u8)((scrlk ? 1 : 0) | (numlk ? 2 : 0) | (caps ? 4 : 0)); }

static void kbd_leds(void)
{
    if (led_state) { led_again = 1; return; }            /* one exchange at a time; repeat afterwards with the newest state */
    led_mask = led_bits();
    led_state = 1; led_t0 = hal_ms();
    kbd_wait(); outb(0x60, 0xED);
}

static void led_ack(u8 sc)                               /* called for 0xFA / 0xFE from the keyboard port */
{
    if (!led_state) return;
    if (sc == 0xFE) { kbd_wait(); outb(0x60, led_state == 1 ? 0xED : led_mask); return; }
    if (led_state == 1) { led_state = 2; kbd_wait(); outb(0x60, led_mask); return; }
    led_state = 0;
    if (led_again || led_mask != led_bits()) { led_again = 0; kbd_leds(); }
}

static int mods(void) { return (shift ? MOD_SHIFT : 0) | (ctrl ? MOD_CTRL : 0) | (alt ? MOD_ALT : 0) | (win ? MOD_WIN : 0); }

static void kbd_byte(u8 sc)
{
    if (sc == 0xFA || sc == 0xFE) { led_ack(sc); return; }       /* ACK / resend: answers to the LED command */
    if (sc == 0xE0) { ext = 1; return; }
    if (sc == 0xE1) return;
    int rel = sc & 0x80;
    sc &= 0x7F;
    int e = ext;
    ext = 0;
    switch (sc) {
    case 0x2A: case 0x36: if (!e) shift = !rel; return;
    case 0x1D: ctrl = !rel; return;
    case 0x38: alt = !rel; return;
    case 0x3A: if (!rel && !e) { caps ^= 1; kbd_leds(); } return;
    case 0x45: if (!rel && !e) { numlk ^= 1; kbd_leds(); } return;
    case 0x46: if (!rel && !e) { scrlk ^= 1; kbd_leds(); } return;
    case 0x5B: case 0x5C:
        if (e) { win = !rel; if (!rel) push(EV_KEY, K_WIN, mods(), 0); return; }
        break;
    }
    if (rel) return;
    int k = 0;
    switch (sc) {
    case 0x48: k = K_UP; break;
    case 0x50: k = K_DOWN; break;
    case 0x4B: k = K_LEFT; break;
    case 0x4D: k = K_RIGHT; break;
    case 0x47: k = K_HOME; break;
    case 0x4F: k = K_END; break;
    case 0x49: k = K_PGUP; break;
    case 0x51: k = K_PGDN; break;
    case 0x52: k = K_INS; break;
    case 0x53: k = K_DELETE; break;
    case 0x57: k = K_F11; break;
    case 0x58: k = K_F12; break;
    default:
        if (sc >= 0x3B && sc <= 0x44) k = K_F1 + (sc - 0x3B);
        else if (e && sc == 0x1C) k = '\n';
        else if (e && sc == 0x35) k = '/';
        else if (sc < 58 && !e) {
            int up = shift;
            char lo = LOWER[sc];
            if (caps && kisalpha(lo)) up = !up;
            if (ctrl || alt || win) up = 0;
            k = (u8)(up ? UPPER[sc] : lo);
        }
    }
    if (k) push(EV_KEY, k, mods(), 0);
}

/* ---------------------------------------------------------------- mouse */
static int mx, my, mbtn, has_wheel, cycle;
static u8 pkt[4];

/* shared by PS/2 and HID pointers: relative move (down = +y), button mask, wheel (+ = scroll down) */
static int acc_x, acc_y;                                    /* sub-pixel remainders so slow speeds still move */

static void pointer_move(int dx, int dy_down, int buttons, int wheel);

void input_mouse_move(int dx, int dy_down, int buttons, int wheel)
{
    static const int NUM[5] = { 2, 3, 4, 6, 8 };               /* speed 0..4 = x0.5, x0.75, x1, x1.5, x2 (in quarters) */
    int sp = CFG.mouse_speed < 0 ? 0 : CFG.mouse_speed > 4 ? 4 : CFG.mouse_speed;
    acc_x += dx * NUM[sp]; acc_y += dy_down * NUM[sp];
    dx = acc_x / 4; dy_down = acc_y / 4;
    acc_x -= dx * 4; acc_y -= dy_down * 4;
    pointer_move(dx, dy_down, buttons, CFG.nat_scroll ? -wheel : wheel);
}

static void pointer_move(int dx, int dy_down, int buttons, int wheel)
{
    int nx = mx + dx, ny = my + dy_down;
    nx = nx < 0 ? 0 : nx >= scr_w ? scr_w - 1 : nx;
    ny = ny < 0 ? 0 : ny >= scr_h ? scr_h - 1 : ny;
    if (nx != mx || ny != my) { mx = nx; my = ny; push(EV_MOVE, mx, my, 0); }
    for (int bit = 1; bit <= 4; bit <<= 1) {
        if ((buttons & bit) && !(mbtn & bit)) push(EV_DOWN, mx, my, bit);
        if (!(buttons & bit) && (mbtn & bit)) push(EV_UP, mx, my, bit);
    }
    mbtn = buttons;
    if (wheel) push(EV_WHEEL, mx, my, wheel);
}

void input_mouse_abs(int nx, int ny, int buttons)
{
    nx = nx < 0 ? 0 : nx > 32767 ? 32767 : nx;
    ny = ny < 0 ? 0 : ny > 32767 ? 32767 : ny;
    int x = (int)((long)nx * (scr_w - 1) / 32767), y = (int)((long)ny * (scr_h - 1) / 32767);
    pointer_move(x - mx, y - my, buttons, 0);                 /* absolute devices are not accelerated */
}

static void mouse_byte(u8 b)
{
    if (cycle == 0 && !(b & 8)) return;           /* out of sync: wait for a header byte */
    pkt[cycle++] = b;
    if (cycle < (has_wheel ? 4 : 3)) return;
    cycle = 0;
    if (pkt[0] & 0xC0) return;                    /* overflow: discard */
    int dx = pkt[1] - ((pkt[0] << 4) & 0x100);
    int dy = pkt[2] - ((pkt[0] << 3) & 0x100);
    int z = 0;
    if (has_wheel) { z = pkt[3] & 15; if (z & 8) z -= 16; }
    input_mouse_move(dx, -dy, pkt[0] & 7, z);
}

/* The 8042 has one output buffer for both devices; status bit 5 says the byte came from the mouse port.
 * Both IRQ handlers drain it the same way, and hal_poll() calls it too, so input still works on laptops
 * whose IRQ1/IRQ12 are not delivered the way a PC expects. */
static void i8042_service(void)
{
    for (int guard = 0; guard < 64 && (inb(0x64) & 1); guard++) {
        u8 st = inb(0x64), b = inb(0x60);
        if (st & 0x20) mouse_byte(b); else kbd_byte(b);
    }
}

void kbd_irq(void) { i8042_service(); }
void mouse_irq(void) { i8042_service(); }

static void wait_w(void) { for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return; }
static int wait_r(void) { for (int i = 0; i < 150000; i++) if (inb(0x64) & 1) return 1; return 0; }
static void ctl(u8 c) { wait_w(); outb(0x64, c); }
static void mouse_w(u8 v) { ctl(0xD4); wait_w(); outb(0x60, v); }
static u8 mouse_r(void) { return wait_r() ? inb(0x60) : 0xFF; }
static void mouse_cmd(u8 c, u8 arg) { mouse_w(c); mouse_r(); mouse_w(arg); mouse_r(); }

static int kbd_cmd(u8 c)                                /* returns 1 if the keyboard ACKed */
{
    wait_w(); outb(0x60, c);
    for (int i = 0; i < 4; i++) {
        if (!wait_r()) return 0;
        u8 r = inb(0x60);
        if (r == 0xFA) return 1;
        if (r != 0xFE) continue;
        wait_w(); outb(0x60, c);                         /* resend requested */
    }
    return 0;
}

int input_have_mouse, mouse_id;

void input_init(int w, int h)
{
    scr_w = w; scr_h = h;
    mx = w / 2; my = h / 2;
    while (inb(0x64) & 1) inb(0x60);                    /* flush whatever the firmware left */
    ctl(0xAD); ctl(0xA7);                               /* keep both ports quiet while configuring */
    while (inb(0x64) & 1) inb(0x60);
    ctl(0x20);
    u8 cfg = wait_r() ? inb(0x60) : 0x45;
    cfg &= (u8)~(0x01 | 0x02 | 0x10 | 0x20);            /* IRQs off, both clocks on */
    cfg |= 0x40;                                        /* translation on: we decode scan code set 1 */
    ctl(0x60); wait_w(); outb(0x60, cfg);
    ctl(0xAA);                                          /* controller self-test (0x55); some firmware ignores it */
    if (wait_r()) inb(0x60);
    ctl(0x60); wait_w(); outb(0x60, cfg);               /* the self-test may reset the configuration byte */
    ctl(0xAE);                                          /* keyboard port on */
    kbd_cmd(0xF6);                                      /* keyboard defaults */
    kbd_cmd(0xF4);                                      /* start scanning */
    ctl(0xA8);                                          /* mouse port on */
    input_have_mouse = 0;
    mouse_w(0xFF);                                      /* reset: ACK, self-test 0xAA, id 0x00 (can take ~0.5 s) */
    if (wait_r() && inb(0x60) == 0xFA) {
        input_have_mouse = 1;
        if (wait_r()) inb(0x60);
        if (wait_r()) inb(0x60);
        mouse_w(0xF6); mouse_r();                       /* defaults */
        mouse_cmd(0xF3, 200);                           /* IntelliMouse magic knock */
        mouse_cmd(0xF3, 100);
        mouse_cmd(0xF3, 80);
        mouse_w(0xF2); mouse_r();
        u8 id = mouse_r();
        if (id == 3) {                                  /* wheel found: try the 5-button knock (200, 200, 80) for ID 4 */
            mouse_cmd(0xF3, 200); mouse_cmd(0xF3, 200); mouse_cmd(0xF3, 80);
            mouse_w(0xF2); mouse_r();
            u8 id2 = mouse_r();
            if (id2 == 4) id = 4;
        }
        mouse_id = id;
        has_wheel = id == 3 || id == 4;
        mouse_cmd(0xF3, 100);
        mouse_w(0xF4); mouse_r();                       /* start streaming */
    }
    while (inb(0x64) & 1) inb(0x60);
    cycle = 0;
    cfg |= 0x01 | (input_have_mouse ? 0x02 : 0);        /* now turn the IRQs on */
    ctl(0x60); wait_w(); outb(0x60, cfg);
    kbd_leds();                                         /* Num Lock starts on, Caps Lock off */
    klog("input: i8042 keyboard%s, mouse id 0x%02x%s", input_have_mouse ? " + mouse" : " only (no PS/2 mouse answered)", mouse_id, has_wheel ? (mouse_id == 4 ? ", wheel + 5 buttons (4-byte packets)" : ", wheel (4-byte packets)") : ", no wheel (the emulation did not accept the IntelliMouse sequence)");
}
