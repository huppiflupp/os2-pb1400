/* SPDX-License-Identifier: GPL-2.0-only */
/* ksvc.h -- the kernel service: the PowerBook 1400's hardware behind IBM's Microkernel.
 *
 * The last megabyte of RAM is hidden from OS/2 (the residual data ends below it). It holds
 *   +0        the shadow frame buffer OS/2 draws into (800 x 600 x 8)
 *   +$78000   what was last copied to the screen
 *   +$EE000   the kernel service (ksvc.c), put there by the shim
 * The kernel reaches it through BAT1 at KS_VIRT and the PowerBook's I/O through BAT2 at PB_IO; the VRAM is on data BAT3.
 * Small stubs in the kernel's text cave (patches/src/kernel-pb.S) jump to the table of branches at KS_BASE. */
#define KS_VIRT   0xFC000000
#define KS_SENT   0x00078000
#define KS_CODE   0x000EE000
#define KS_BASE   (KS_VIRT + KS_CODE)
#define KS_IO     0xFD700000   /* physical $50F00000 */
#define KS_VRAM   0xFE000000   /* physical $60000000 */
#define KS_MAGIC  0x50423134
#define KS_INFO   (KS_CODE + 0x80)  /* struct ksinfo, filled in by the shim */
/* the table (KS_BASE + 4 * n) */
#define KS_INIT    0
#define KS_TRAP    1
#define KS_VECTOR  2
#define KS_TICK    3
#define KS_IN      4
#define KS_OUT     5
#define KS_CFGRD   6
#define KS_CFGWR   7
#define KS_FIND    8
#define KS_IOPHYS  9
#define KS_RESET  10
#define KS_MCHECK 11
/* physical addresses that stand for emulated windows; their pages are mapped without access */
#define TRAP_BASE 0x88000000
