/* SPDX-License-Identifier: GPL-2.0-only */
/* pb.h -- the PowerBook 1400's I/O as the little-endian 603e reaches it.
 *
 * No bridge reverses byte lanes here: the 603e's little-endian mode only munges addresses, so a byte register at
 * physical P is a byte access at P ^ 7, a halfword at P ^ 6, a word at P ^ 4. BAT3 maps virtual $F0000000 to
 * physical $50000000 (the shim's and the kernel's I/O window) and BAT1 $80000000 to the VRAM at $60000000. */
#ifndef PB_H
#define PB_H
#include <stdint.h>
#define PB_IO   0xF0F00000u
#define PB_VRAM 0x80000000u
#define IO8(o)  (*(volatile uint8_t *)((PB_IO + (o)) ^ 7u))
#define IO16(o) (*(volatile uint16_t *)((PB_IO + (o)) ^ 6u))
#define SCC_CTL 0x4002u
#define SCC_DAT 0x4006u
#define TB_HZ   8333333u
static inline void pb_eieio(void) { __asm__ volatile("eieio" ::: "memory"); }
static inline uint32_t pb_tb(void) { uint32_t t; __asm__ volatile("mftb %0" : "=r"(t)); return t; }
static inline void pb_delay_us(uint32_t us) { uint32_t t0 = pb_tb(); while (pb_tb() - t0 < us * 9u + 1u) ; }
static inline uint8_t io_rd8(uint32_t o) { uint8_t v = IO8(o); pb_eieio(); return v; }
static inline void io_wr8(uint32_t o, uint8_t v) { IO8(o) = v; pb_eieio(); }
#ifndef SCC_WAIT // 1, a test: wait for every character, as before
#define SCC_WAIT 0
#endif
static inline void scc_put(uint8_t c) {
    static uint8_t dead;
    uint32_t t0 = pb_tb();
    if (dead) return;
#ifdef SCC_DEAD // a test: the transmitter never gets empty
    while (1) if (pb_tb() - t0 > TB_HZ / 100) { dead = !SCC_WAIT; return; }
#endif
    while (!(io_rd8(SCC_CTL) & 4)) if (pb_tb() - t0 > TB_HZ / 100) { dead = !SCC_WAIT; return; }
    io_wr8(SCC_DAT, c);
}
#endif
