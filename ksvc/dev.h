/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef DEV_H
#define DEV_H
typedef unsigned int u32; typedef unsigned short u16; typedef unsigned char u8;
#include "ksvc.h"
#include "drive.h"
extern struct ksinfo ks_info;
#define INFO (&ks_info)
#define TB_HZ 8333333u
#define IO8(o) (*(volatile u8 *)((KS_IO + (o)) ^ 7u))
static inline void eieio(void) { __asm__ volatile("eieio" ::: "memory"); }
static inline u32 tb(void) { u32 t; __asm__ volatile("mftb %0" : "=r"(t)); return t; }
static inline void delay_us(u32 us) { u32 t0 = tb(); while (tb() - t0 < us * 9 + 1) ; }
static inline u8 io_rd8(u32 o) { u8 v = IO8(o); eieio(); return v; }
static inline void io_wr8(u32 o, u8 v) { IO8(o) = v; eieio(); }
void phys_sync(u32 pa, u32 n);
extern u8 scc_dead;
#define pte_lookup ((u32 *(*)(u32, u32))0xF010BE94u)
#ifdef DIAG
extern u32 diag_traps, diag_disk;
void diag_putc(u32 c); void diag_init(void); int diag_drawn(u32 corner); void diag_tick(u32 *st);
void diag_fault(u32 *st, u32 dsisr, u32 dar); void diag_state(const char *s, u32 *st); void diag_hooks(void);
#endif
void kputs(const char *s);
void klog(const char *s, u32 v);
u32 disk_reg(u32 o, int store, u32 v);
u32 kbd_port(u32 port, int store, u32 v);
void kbd_tick(void);
void kbd_init(void);
int kbd_vector(void);
void kbd_mask(u32 pic_mask);
u32 pmu_clock(void);
void pmu_reset(void);
#endif
