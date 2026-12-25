/* SPDX-License-Identifier: GPL-2.0-only */
#include "ksvc.h"
	.section .text.entry, "ax"
	b ks_init
	b ks_trap
	b ks_vector
	b ks_tick
	b ks_in
	b ks_out
	b ks_cfg_rd
	b ks_cfg_wr
	b ks_find
	b ks_iophys
	b ks_reset
	b ks_mcheck
	.org 0x80
	.globl ks_info
ks_info: .space 0x380

/* phys_copy(to, from, bytes): both physical, with address translation for data off: the caller's buffers can be anywhere. */
	.text
	.globl phys_copy
phys_copy:
	mr.	%r0, %r5
	beqlr
	mfmsr	%r9
	rlwinm	%r10, %r9, 0, 17, 15		/* EE */
	rlwinm	%r10, %r10, 0, 28, 26		/* DR */
	or	%r11, %r3, %r4
	or	%r11, %r11, %r5
	andi.	%r11, %r11, 3
	sync
	mtmsr	%r10
	isync
	bne	2f
	srwi	%r0, %r5, 2
	mtctr	%r0
	addi	%r3, %r3, -4
	addi	%r4, %r4, -4
1:	lwzu	%r0, 4(%r4)
	stwu	%r0, 4(%r3)
	bdnz	1b
	b	3f
2:	mtctr	%r5
	addi	%r3, %r3, -1
	addi	%r4, %r4, -1
4:	lbzu	%r0, 1(%r4)
	stbu	%r0, 1(%r3)
	bdnz	4b
3:	sync
	mtmsr	%r9
	isync
	blr

/* phys_sync(pa, bytes): memory and the instruction cache get what the data cache holds. */
	.globl phys_sync
phys_sync:
	mfmsr	%r9
	rlwinm	%r10, %r9, 0, 17, 15
	rlwinm	%r10, %r10, 0, 28, 26
	add	%r4, %r4, %r3
	rlwinm	%r3, %r3, 0, 0, 26
	sync
	mtmsr	%r10
	isync
1:	cmplw	%r3, %r4
	bge	2f
	dcbst	0, %r3
	sync
	icbi	0, %r3
	addi	%r3, %r3, 32
	b	1b
2:	sync
	mtmsr	%r9
	isync
	blr

	.section .text.exc, "ax"
/* the kernel's exception(type, code, count) goes through here: report it, then its first four instructions, then the rest */
	.globl exc_entry
exc_entry:
	mflr	%r0
	stwu	%r1, -32(%r1)
	stw	%r0, 36(%r1)
	stw	%r3, 8(%r1)
	stw	%r4, 12(%r1)
	stw	%r5, 16(%r1)
	.weak	diag_exception			/* DIAG builds only */
	bl	diag_exception
	lwz	%r3, 8(%r1)
	lwz	%r4, 12(%r1)
	lwz	%r5, 16(%r1)
	lwz	%r0, 36(%r1)
	addi	%r1, %r1, 32
	mtlr	%r0
	lis	%r12, 0xF011
	ori	%r12, %r12, 0x3860
	mtctr	%r12
	stwu	%r1, -96(%r1)
	stw	%r0, 100(%r1)
	stw	%r21, 76(%r1)
	bctr
