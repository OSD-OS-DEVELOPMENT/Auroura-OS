#pragma once
#include "aurora.h"
extern unsigned char port60_queue[64]; extern int pq_n, pq_i;
static inline void outb(u16 p, u8 v) { (void)p; (void)v; }
static inline void outw(u16 p, u16 v) { (void)p; (void)v; }
static inline u8 inb(u16 p) { return p == 0x60 ? port60_queue[pq_i++] : 0; }
void kbd_irq(void); void mouse_irq(void); void input_init(int, int);
