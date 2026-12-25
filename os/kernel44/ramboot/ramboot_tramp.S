/* SPDX-License-Identifier: GPL-2.0 */
/*
 * byos_ramboot trampoline. Position independent; copied to a page of its own and entered
 * there with interrupts off and a0 = struct bykx_params * (kseg0).
 *
 * It only touches: its parameter page, its stack page, the source pages, the destination
 * and the running kernel's text and static data (which the destination never overlaps).
 * Everything the old kernel allocated dynamically may be overwritten by the copy.
 *
 *  1. copy the image, page by page, to its load address (kseg0);
 *  2. write the D-cache back, then the second-level cache where the SoC has one (the X1600
 *     has 128 KiB of it and the vendor kernel flushes it by hand for every DMA transfer),
 *     and empty the I-cache, all with the running kernel's own routines. They are leaf
 *     functions: nothing is stored between the first flush and the jump, so no level is
 *     left holding a line that RAM does not have;
 *  3. read the image back through kseg1 (uncached: what is really in RAM) and compare its
 *     checksum; a mismatch never jumps: the watchdog resets into the kernel in flash;
 *  4. jump to the entry point with a0..a3 as the boot loader passes them.
 */
#include <asm/asm.h>
#include <asm/regdef.h>
#include <asm/mipsregs.h>
#include "ramboot.h"

	.text
	.set	noreorder
	.set	noat
	.align	5
	.globl	bykx_tramp
	.globl	bykx_tramp_end
	.ent	bykx_tramp
bykx_tramp:
	move	s0, a0

	mfc0	t0, CP0_STATUS		/* kernel mode, interrupts off, no EXL/ERL */
	addiu	t1, zero, -32		/* ~0x1f */
	and	t0, t0, t1
	mtc0	t0, CP0_STATUS
	ehb

	lw	sp, BYKX_STACK(s0)
	lw	gp, BYKX_FAKE_TI(s0)

	/* 1. copy */
	lw	s1, BYKX_TABLE(s0)
	lw	s2, BYKX_NPAGES(s0)
	lw	s3, BYKX_DST(s0)
1:	beqz	s2, 3f
	 nop
	lw	t0, 0(s1)
	addiu	s1, s1, 4
	ori	t1, zero, 1024		/* words in a 4 KiB page */
2:	lw	t2, 0(t0)
	addiu	t0, t0, 4
	addiu	t1, t1, -1
	sw	t2, 0(s3)
	bnez	t1, 2b
	 addiu	s3, s3, 4
	b	1b
	 addiu	s2, s2, -1
3:
	/* 2. caches */
	lw	t9, BYKX_BLAST_D(s0)
	jalr	t9
	 nop
	lw	t9, BYKX_BLAST_S(s0)
	beqz	t9, 5f
	 nop
	jalr	t9
	 nop
5:	lw	t9, BYKX_BLAST_I(s0)
	jalr	t9
	 nop
	sync

	/* 3. what RAM holds, read uncached */
	lw	t0, BYKX_DST(s0)
	lui	t1, 0x2000
	or	t0, t0, t1		/* kseg0 -> kseg1 */
	lw	t1, BYKX_NWORDS(s0)
	move	t3, zero
4:	lw	t2, 0(t0)
	srl	t4, t3, 31
	sll	t3, t3, 1
	or	t3, t3, t4
	addu	t3, t3, t2
	addiu	t1, t1, -1
	bnez	t1, 4b
	 addiu	t0, t0, 4
	lw	t4, BYKX_SUM(s0)
	bne	t3, t4, 9f
	 nop

	/* 4. go */
	lw	a0, BYKX_A0(s0)
	lw	a1, BYKX_A1(s0)
	lw	a2, BYKX_A2(s0)
	lw	a3, BYKX_A3(s0)
	lw	t9, BYKX_ENTRY(s0)
	jr	t9
	 nop

	/* the copy in RAM is not the image: X1600 TCU watchdog, ~125 ms, then wait for it */
9:	lui	t0, 0xb000
	ori	t0, t0, 0x2000		/* kseg1 0x10002000 */
	sw	zero, 0x04(t0)		/* TCER = 0 */
	lui	t1, 0x0100
	sw	t1, 0x28(t0)		/* flag clear, bit 24 */
	sw	t1, 0x34(t0)		/* mask set, bit 24 */
	lui	t1, 0x0001
	sw	t1, 0x3c(t0)		/* stop clear, bit 16: WDT clock runs */
	ori	t1, zero, 4
	sw	t1, 0x00(t0)		/* TDR = 4 ticks at 32 Hz */
	ori	t1, zero, 0x042a	/* RTC clock / 1024, CLRZ */
	sw	t1, 0x0c(t0)
	ori	t1, zero, 1
	sw	t1, 0x04(t0)		/* TCER = 1 */
10:	b	10b
	 nop
bykx_tramp_end:
	.end	bykx_tramp
