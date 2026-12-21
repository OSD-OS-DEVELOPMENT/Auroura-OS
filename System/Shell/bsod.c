/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Auroura OS - Windows-style error screens: the blue "stop" screen and Automatic Repair. */
#include "aurora.h"

static void sad_face(int x, int y)
{
    fill_circle(x + 18, y + 20, 11, 0xFFFFFF, 255);
    fill_circle(x + 78, y + 20, 11, 0xFFFFFF, 255);
    for (int t = -26; t <= 26; t++)                       /* frown */
        fill_circle(x + 48 + t * 2, y + 112 - (676 - t * t) / 14, 5, 0xFFFFFF, 255);
}

/* a decorative, deterministic "QR" block derived from the stop code */
static void qr_block(int x, int y, const char *code)
{
    u32 h = khash(code);
    fill_rect(x, y, 112, 112, 0xFFFFFF);
    for (int j = 0; j < 14; j++)
        for (int i = 0; i < 14; i++) {
            h = h * 1103515245u + 12345u;
            int corner = (i < 4 && j < 4) || (i > 9 && j < 4) || (i < 4 && j > 9);
            if (corner ? ((i % 3 == 0 || j % 3 == 0 || i == 1 || j == 1 || i == 12 || j == 12) ? 1 : (i % 3 == 1 && j % 3 == 1)) : ((h >> 20) & 1))
                fill_rect(x + 4 + i * 7, y + 4 + j * 7, 7, 7, 0x0078D7);
        }
}

void bsod_draw(const char *code, u32 hexcode, const char *detail, int pct, const char *foot)
{
    clip_reset();
    fill_rect(0, 0, SW, SH, 0x0A64B4);
    int x = SW / 2 - 330 < 40 ? 40 : SW / 2 - 330, y = SH / 2 - 190 < 20 ? 20 : SH / 2 - 190;
    sad_face(x, y);
    draw_text(&F_UIL, x, y + 150, 0xFFFFFF, "Your PC ran into a problem and needs to restart.");
    draw_text(&F_UI, x, y + 186, 0xFFFFFF, "We're just collecting some error info, and then we'll restart for you.");
    char t[96];
    ksnprintf(t, sizeof t, "%d%% complete", pct);
    draw_text(&F_UIL, x, y + 232, 0xFFFFFF, t);
    qr_block(x, y + 290, code);
    draw_text(&F_UI, x + 132, y + 292, 0xFFFFFF, "For more information about this issue, search for the stop code");
    draw_text(&F_UI, x + 132, y + 314, 0xFFFFFF, "in the Auroura recovery notes (Boot/Recovery/README.md).");
    ksnprintf(t, sizeof t, "Stop code: %s", code);
    draw_text(&F_UIB, x + 132, y + 352, 0xFFFFFF, t);
    ksnprintf(t, sizeof t, "What failed: %s   (0x%08x)", detail, hexcode);
    draw_text(&F_UI, x + 132, y + 376, 0xE6F0FF, t);
    if (foot) draw_text(&F_UI, x, y + 430, 0xE6F0FF, foot);
}

/* Automatic Repair: shown at start-up when system files are damaged or missing */
void recovery_draw(const char *reason, int busy, const char *result)
{
    clip_reset();
    fill_rect(0, 0, SW, SH, 0x0E2A47);
    int cx = SW / 2;
    draw_icon(&ICONS32[IC_LOGO], cx - 16, SH / 2 - 190);
    draw_text_c(&F_UIL, cx, SH / 2 - 140, 0xFFFFFF, "Automatic Repair");
    draw_text_c(&F_UI, cx, SH / 2 - 100, 0xD5E4F7, "Auroura did not start correctly.");
    fill_rrect(cx - 280, SH / 2 - 62, 560, 54, 8, 0x1B3F63, 255);
    draw_text_fit(&F_UI, cx - 266, SH / 2 - 48, 532, 0xFFFFFF, reason);
    if (result && result[0]) draw_text_c(&F_UIB, cx, SH / 2 + 4, 0x8BE9A8, result);
    if (busy) draw_text_c(&F_UI, cx, SH / 2 + 4, 0xFFFFFF, "Repairing system files...");
}
