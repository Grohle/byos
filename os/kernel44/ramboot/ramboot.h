/* SPDX-License-Identifier: GPL-2.0 */
/*
 * byos_ramboot: parameter block shared by ramboot_main.c and ramboot_tramp.S.
 * Every field is one 32-bit word; the offsets below are checked against the C struct.
 */
#ifndef BYOS_RAMBOOT_H
#define BYOS_RAMBOOT_H

#define BYKX_TABLE	0	/* kseg0 pointer: array of source page addresses (kseg0) */
#define BYKX_NPAGES	4	/* number of source pages */
#define BYKX_DST	8	/* kseg0 load address of the image */
#define BYKX_NWORDS	12	/* npages * PAGE_SIZE / 4 */
#define BYKX_SUM	16	/* rotate-add checksum of the padded image */
#define BYKX_ENTRY	20	/* kseg0 entry point */
#define BYKX_A0		24	/* a0..a3 handed to the image, as the boot loader does */
#define BYKX_A1		28
#define BYKX_A2		32
#define BYKX_A3		36
#define BYKX_BLAST_D	40	/* the running kernel's r4k_blast_dcache() */
#define BYKX_BLAST_I	44	/* the running kernel's r4k_blast_icache() */
#define BYKX_STACK	48	/* top of the trampoline's stack page */
#define BYKX_FAKE_TI	52	/* zeroed page for $28 while the kernel's cache code runs */
#define BYKX_BLAST_S	56	/* the running kernel's blast_scacheNN(), 0 without an L2 cache */

#ifndef __ASSEMBLY__
struct bykx_params {
	u32 table, npages, dst, nwords, sum, entry;
	u32 a0, a1, a2, a3;
	u32 blast_d, blast_i, stack, fake_ti, blast_s;
};

extern const char bykx_tramp[], bykx_tramp_end[];
#endif

#endif
