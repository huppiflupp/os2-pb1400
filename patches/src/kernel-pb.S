/* SPDX-License-Identifier: GPL-2.0-only */
/* kernel-pb.S -- the Microkernel's stubs for the PowerBook 1400. Everything they do is in the kernel service (ksvc/), which
 * the shim puts into the last megabyte of RAM; the stubs live in the text cave powermac-os2 found (grow-segment). */
#include "../../ksvc/ksvc.h"
#define LI32(r, v) lis r, (v)@h; ori r, r, (v)@l

/* _start, address translation off: BAT1 (code and data) to the hidden megabyte, whose address the shim left at $4004C. */
	.section .patch._start+0x138, "ax"
	b	bat1_setup
/* BAT2, PReP's ISA window until now: the PowerBook's I/O at $FD000000. The old window faults and is emulated. */
	.section .patch._start+0x144, "ax"
	lis	15, 0x5080
	lis	16, 0xfd00
	.section .patch._start+0x298, "ax"
	nop
	.section .patch._start+0x2a8, "ax"
	nop

	.section .patch.0xF016DA80, "ax"
bat1_setup:
	mtdbatu	1, 13
	isync
	lis	13, 4
	lwz	13, 0x4c(13)
	ori	13, 13, 0x12
	mtibatl	1, 13
	mtdbatl	1, 13
	lis	13, KS_VIRT@h
	ori	13, 13, 0x1e
	mtibatu	1, 13
	mtdbatu	1, 13
	isync
	lis	13, 0
	b	_start+0x13c

.macro tramp name, n
\name:	LI32(12, KS_BASE + 4 * \n)
	mtctr	12
	bctr
.endm
	tramp	t_init, KS_INIT
	tramp	t_trap, KS_TRAP
	tramp	t_vector, KS_VECTOR
	tramp	t_tick, KS_TICK
	tramp	t_in, KS_IN
	tramp	t_out, KS_OUT
	tramp	t_cfgrd, KS_CFGRD
	tramp	t_cfgwr, KS_CFGWR
	tramp	t_find, KS_FIND
	tramp	t_iophys, KS_IOPHYS
	tramp	t_reset, KS_RESET
	tramp	t_mcheck, KS_MCHECK
tick_hook:
	mflr	0
	stwu	1, -16(1)
	stw	0, 20(1)
	bl	t_tick
	lwz	0, 20(1)
	addi	1, 1, 16
	mtlr	0
	li	11, 1
	blr
/* ds_slih+$38, for its `lwz 12, 252(28)`: r30 the saved state, r29 DSISR, r27 DAR. */
ds_hook:
	mflr	0
	stwu	1, -16(1)
	stw	0, 20(1)
	mr	3, 30
	mr	4, 29
	mr	5, 27
	bl	t_trap
	lwz	0, 20(1)
	addi	1, 1, 16
	cmpwi	3, 0
	beq	1f
	b	ds_slih+0xcc
1:	mtlr	0
	lwz	12, 252(28)
	blr
/* pmap_enter+$D0, for its `srwi 12, 22, 12` (r22 the physical address, r29 the PP bits): no access to emulated windows. */
pp_hook:
	srwi	12, 22, 26
	cmpwi	12, 0x22			/* TRAP_BASE >> 26 */
	bne	1f
	li	29, 0
1:	srwi	12, 22, 12
	blr
cfg_modify:			/* (address, mask, value), 16 bits */
	mflr	0
	stwu	1, -32(1)
	stw	0, 36(1)
	stw	3, 8(1)
	stw	4, 12(1)
	stw	5, 16(1)
	li	4, 2
	bl	t_cfgrd
	lwz	4, 12(1)
	lwz	5, 16(1)
	andc	3, 3, 4
	and	5, 5, 4
	or	5, 5, 3
	lwz	3, 8(1)
	li	4, 2
	bl	t_cfgwr
	lwz	0, 36(1)
	addi	1, 1, 32
	mtlr	0
	blr

	.section .patch.kmem_init+0x1c, "ax"	/* the kernel's own map ends below the service */
	lis	12, KS_VIRT@h
	.section .patch.ds_slih+0x38, "ax"
	bl	ds_hook
	.section .patch.pmap_enter+0xd0, "ax"
	bl	pp_hook
	.section .patch.mc_slih+0x28, "ax"
	mr	3, 29
	bl	t_mcheck
	cmpwi	3, 0
	bne	mc_slih+0x5c
	.section .patch.interrupt+0x28, "ax"
	bl	t_vector
	mr.	7, 3
	blt	interrupt+0x70
	.section .patch.picinit+0x10c, "ax"
	bl	t_init
	b	picinit+0x310
	.section .patch.hardclock+0x28, "ax"
	bl	tick_hook
	.section .patch.io_get_io_memory+0x34, "ax"
	b	t_iophys
	.section .patch.pcreset, "ax"
	b	t_reset

.macro port name, size, to
	.section .patch.\name, "ax"
	.ifc	\to, t_out
	mr	5, 4
	.endif
	li	4, \size
	b	\to
.endm
	port	inb, 1, t_in
	port	inw, 2, t_in
	port	inl, 4, t_in
	port	outb, 1, t_out
	port	outw, 2, t_out
	port	outl, 4, t_out
	port	pci_readb_unlocked, 1, t_cfgrd
	port	pci_reads_unlocked, 2, t_cfgrd
	port	pci_readl_unlocked, 4, t_cfgrd
.macro cfgw name, size
	.section .patch.\name, "ax"
	mr	5, 4
	li	4, \size
	b	t_cfgwr
.endm
	cfgw	pci_writeb_unlocked, 1
	cfgw	pci_writes_unlocked, 2
	cfgw	pci_writel_unlocked, 4
	.section .patch.pci_modifys_unlocked, "ax"
	b	cfg_modify
	.section .patch.pci_find_config_entry, "ax"
	b	t_find

/* IBM's L2 cache controller: not here. */
.macro nothing name
	.section .patch.\name, "ax"
	li	3, 0
	blr
.endm
	nothing	enable_l2_cache
	nothing	disable_l2_cache
	nothing	flush_l2_cache
	nothing	mot_enable_l2_cache
	nothing	l2_cache_size
	nothing	l2_cache_dpe
/* no bus masters, no PReP DMA offset */
	.section .patch.dmabegin+0x540, "ax"
	mr	12, 12
	.section .patch.dmabegin+0x5b4, "ax"
	mr	12, 12
