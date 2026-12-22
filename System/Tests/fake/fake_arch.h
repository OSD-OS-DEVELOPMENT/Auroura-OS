/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "aurora.h"
extern unsigned char port60_queue[64]; extern int pq_n, pq_i, fake_aux;
extern unsigned char fake_out[64]; extern int fake_nout;
static inline void outb(u16 p, u8 v) { if (p == 0x60 && fake_nout < 64) fake_out[fake_nout++] = v; }
static inline void outw(u16 p, u16 v) { (void)p; (void)v; }
static inline u8 inb(u16 p) { if (p == 0x64) return (u8)((pq_i < pq_n ? 1 : 0) | (fake_aux ? 0x20 : 0)); return p == 0x60 ? port60_queue[pq_i++] : 0; }
void kbd_irq(void); void mouse_irq(void); void input_init(int, int);
