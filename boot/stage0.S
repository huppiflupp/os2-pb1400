/* SPDX-License-Identifier: GPL-2.0-only */
/* stage0.S -- entered like a BootX kernel (big-endian, MMU off, %r3 = 'BooX', %r4 = boot_infos): empties the caches
 * Mac OS left, loads the BATs, puts the little-endian shim at $50000 with every doubleword byte-reversed (that is how the
 * 603e's little-endian mode reads it) and enters it in little-endian mode with %r3 = RAM size. Cache part: winnt-pb1400. */
#define LI32(r, v) lis r, (v)@h; ori r, r, (v)@l
#define SHIM_BASE 0x00050000
	.section .text.start, "ax"
	.globl _start
_start:
	mfmsr	%r9
	rlwinm	%r9, %r9, 0, 17, 15		/* EE off */
	mtmsr	%r9
	isync
	lwz	%r5, 0x11c(%r4)			/* RAM: the memory map's entries (address, size) that join up from 0 */
	li	%r20, 0
	cmplwi	%r5, 26
	bgt	8f
	mtctr	%r5
	cmpwi	%r5, 0
	beq	8f
	addi	%r5, %r4, 0x4c
7:	lwz	%r6, 0(%r5)
	lwz	%r7, 4(%r5)
	addi	%r5, %r5, 8
	cmplw	%r6, %r20
	bne	8f
	add	%r20, %r20, %r7
	bdnz	7b
8:
	mr	%r21, %r3
	lis	%r5, 0x0080			/* push modified lines out by reading 64 KB */
	li	%r6, 2048
	mtctr	%r6
0:	lwz	%r7, 0(%r5)
	addi	%r5, %r5, 32
	bdnz	0b
	sync
	mfspr	%r7, 1008
	ori	%r7, %r7, 0xc000		/* ICE, DCE */
	ori	%r8, %r7, 0x0c00		/* ICFI, DCFI */
	isync
	mtspr	1008, %r8
	isync
	sync
	mtspr	1008, %r7
	isync
	li	%r6, 32
	mtctr	%r6
	li	%r5, 0
0:	tlbie	%r5
	addi	%r5, %r5, 0x1000
	bdnz	0b
	tlbsync
	sync
	isync
	/* exceptions: stop, whichever byte order the CPU is in */
	li	%r6, 0x20
	mtctr	%r6
	li	%r5, 0
	lis	%r6, 0x4800
2:	stw	%r6, 0(%r5)
	stw	%r6, 4(%r5)
	dcbst	0, %r5
	sync
	icbi	0, %r5
	addi	%r5, %r5, 0x100
	bdnz	2b
	li	%r0, 0
	.irp	n, 528,530,532,534,536,538,540,542
	mtspr	\n, %r0
	.endr
	isync
	li	%r3, 0x12			/* RAM: 256 MB, WIMG 0010, read/write */
	mtspr	529, %r3
	mtspr	537, %r3
	li	%r3, 0x1fff
	mtspr	528, %r3
	mtspr	536, %r3
	LI32(%r3, 0x6000002a)			/* $80000000 -> VRAM $60000000, inhibited and guarded */
	mtspr	539, %r3
	LI32(%r3, 0x80001fff)
	mtspr	538, %r3
	LI32(%r3, 0x5000002a)			/* $F0000000 -> I/O $50000000 */
	mtspr	543, %r3
	LI32(%r3, 0xf0001fff)
	mtspr	542, %r3
	isync
	sync
	LI32(%r23, payload)
	LI32(%r24, payload_end)
	LI32(%r8, SHIM_BASE)
	sub	%r9, %r24, %r23
	srwi	%r9, %r9, 3
	mtctr	%r9
3:	lwbrx	%r11, 0, %r23
	addi	%r12, %r23, 4
	lwbrx	%r12, 0, %r12
	stw	%r12, 0(%r8)
	stw	%r11, 4(%r8)
	addi	%r23, %r23, 8
	addi	%r8, %r8, 8
	bdnz	3b
	LI32(%r5, SHIM_BASE)
4:	dcbst	0, %r5
	sync
	icbi	0, %r5
	addi	%r5, %r5, 32
	cmplw	%r5, %r8
	blt	4b
	sync
	isync
	mfmsr	%r3				/* ILE first: rfi loads only the low half of the MSR */
	oris	%r3, %r3, 1
	mtmsr	%r3
	isync
	LI32(%r3, SHIM_BASE)
	mtsrr0	%r3
	li	%r3, 0x1031			/* ME | IR | DR | LE */
	mtsrr1	%r3
	mr	%r3, %r20
	LI32(%r4, 0x4c453031)
	rfi
	nop
	nop
	.balign	32
payload:
	.incbin	PAYLOAD
	.balign	8
payload_end:
