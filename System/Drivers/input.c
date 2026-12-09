/* Aurora OS - PS/2 keyboard and mouse (IRQ driven) */
#include "aurora.h"
#include "arch.h"

#define QN 256
static Event q[QN];
static volatile int qh, qt;
static int scr_w = 1024, scr_h = 768;

static void push(int type, int a, int b, int c)
{
    int n = (qt + 1) % QN;
    if (n == qh) return;                 /* queue full: drop */
    q[qt] = (Event){ type, a, b, c };
    qt = n;
}

int hal_poll(Event *e)
{
    __asm__ volatile("cli");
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

/* tell the keyboard to light the Caps / Num / Scroll Lock LEDs (command 0xED) */
static void kbd_leds(void)
{
    kbd_wait(); outb(0x60, 0xED);
    kbd_wait(); outb(0x60, (u8)((scrlk ? 1 : 0) | (numlk ? 2 : 0) | (caps ? 4 : 0)));
}

static int mods(void) { return (shift ? MOD_SHIFT : 0) | (ctrl ? MOD_CTRL : 0) | (alt ? MOD_ALT : 0) | (win ? MOD_WIN : 0); }

void kbd_irq(void)
{
    u8 sc = inb(0x60);
    if (sc == 0xFA || sc == 0xFE) return;            /* ACK / resend from the keyboard (answers to the LED command) */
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

void mouse_irq(void)
{
    u8 b = inb(0x60);
    if (cycle == 0 && !(b & 8)) return;           /* out of sync: wait for a header byte */
    pkt[cycle++] = b;
    if (cycle < (has_wheel ? 4 : 3)) return;
    cycle = 0;
    if (pkt[0] & 0xC0) return;                    /* overflow: discard */
    int dx = pkt[1] - ((pkt[0] << 4) & 0x100);
    int dy = pkt[2] - ((pkt[0] << 3) & 0x100);
    int nx = mx + dx, ny = my - dy;
    nx = nx < 0 ? 0 : nx >= scr_w ? scr_w - 1 : nx;
    ny = ny < 0 ? 0 : ny >= scr_h ? scr_h - 1 : ny;
    if (nx != mx || ny != my) { mx = nx; my = ny; push(EV_MOVE, mx, my, 0); }
    int nb = pkt[0] & 7;
    for (int bit = 1; bit <= 4; bit <<= 1) {
        if ((nb & bit) && !(mbtn & bit)) push(EV_DOWN, mx, my, bit);
        if (!(nb & bit) && (mbtn & bit)) push(EV_UP, mx, my, bit);
    }
    mbtn = nb;
    if (has_wheel) {
        int z = pkt[3] & 15;
        if (z & 8) z -= 16;
        if (z) push(EV_WHEEL, mx, my, z);
    }
}

static void wait_w(void) { for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return; }
static void wait_r(void) { for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return; }
static void ctl(u8 c) { wait_w(); outb(0x64, c); }
static void mouse_w(u8 v) { ctl(0xD4); wait_w(); outb(0x60, v); }
static u8 mouse_r(void) { wait_r(); return inb(0x60); }
static void mouse_cmd(u8 c, u8 arg) { mouse_w(c); mouse_r(); mouse_w(arg); mouse_r(); }

void input_init(int w, int h)
{
    scr_w = w; scr_h = h;
    mx = w / 2; my = h / 2;
    while (inb(0x64) & 1) inb(0x60);              /* flush */
    ctl(0xA8);                                    /* enable aux port */
    ctl(0x20); wait_r();
    u8 cfg = inb(0x60);
    cfg |= 2;                                     /* IRQ12 on */
    cfg &= (u8)~0x20;                             /* aux clock on */
    ctl(0x60); wait_w(); outb(0x60, cfg);
    mouse_w(0xF6); mouse_r();                     /* defaults */
    mouse_cmd(0xF3, 200);                         /* IntelliMouse magic knock */
    mouse_cmd(0xF3, 100);
    mouse_cmd(0xF3, 80);
    mouse_w(0xF2); mouse_r();
    u8 id = mouse_r();
    has_wheel = id == 3;
    mouse_cmd(0xF3, 100);
    mouse_w(0xF4); mouse_r();                     /* start streaming */
    while (inb(0x64) & 1) inb(0x60);
    cycle = 0;
    kbd_leds();                                   /* Num Lock starts on, Caps Lock off */
}
