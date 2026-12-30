/*
 * Test misaligned Zalasr load-acquire / store-release with Zama16b.
 *
 * The misaligned atomicity granule PMA applies to the Zalasr
 * instructions: if all accessed bytes lie within the same granule, the
 * access does not raise an exception for reasons of address alignment.
 * Zama16b makes the granule 16 bytes.
 *
 * This source is assembled twice:
 *   - test-zalasr-zama16b     : run with zama16b=true. A misaligned
 *                               access within a 16-byte granule must
 *                               complete; one that crosses a granule
 *                               boundary must trap.
 *   - test-zalasr-zama16b-off : built with -DZAMA16B_DISABLED and run
 *                               with zama16b=false. Every misaligned
 *                               access must trap.
 *
 * A trapping access may raise either an address-misaligned or an
 * access-fault exception, so the trap handler accepts both.
 *
 * The instructions are emitted with .word so that the test does not
 * depend on assembler support for Zalasr.
 *
 * Register conventions (the trap handler only clobbers t0-t4):
 *   s1 = expected misaligned mcause for the next access
 *   s2 = expected mtval
 *   s3 = trap counter
 *   s4 = base of the load buffer
 *   s5 = trap counter before the access
 *   s6 = base of the store buffer
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

	.option	norelax
	.option	norvc

#define CAUSE_LOAD_MISALIGNED	0x4
#define CAUSE_STORE_MISALIGNED	0x6

#define A2	12
#define S4	20
#define S6	22
#define T6	31

/* l{b,h,w,d}.aq rd, (rs1) */
#define LAQ(w, rd, rs1)	.word (0x6 << 27) | (1 << 26) | ((rs1) << 15) | \
				((w) << 12) | ((rd) << 7) | 0x2f
/* s{b,h,w,d}.rl rs2, (rs1) */
#define SRL(w, rs2, rs1) .word (0x7 << 27) | (1 << 25) | ((rs2) << 20) | \
				((rs1) << 15) | ((w) << 12) | 0x2f

#define LH_AQ(rs1)	LAQ(1, A2, rs1)
#define LW_AQ(rs1)	LAQ(2, A2, rs1)
#define LD_AQ(rs1)	LAQ(3, A2, rs1)
#define SH_RL(rs1)	SRL(1, T6, rs1)
#define SW_RL(rs1)	SRL(2, T6, rs1)
#define SD_RL(rs1)	SRL(3, T6, rs1)

	/* Point s4 (or s6) at buf + off and set up the expectation. */
	.macro	EXPECT cause, base, off
	li	s1, \cause
	addi	\base, \base, \off
	mv	s2, \base
	mv	s5, s3
	.endm

	.macro	RESTORE base, off
	addi	\base, \base, -\off
	.endm

	/* The access must trap exactly once. */
	.macro	CHECK_TRAP
	addi	s5, s5, 1
	bne	s3, s5, fail
	.endm

	/* The access stays within a 16-byte granule. */
	.macro	CHECK_WITHIN
#ifdef ZAMA16B_DISABLED
	CHECK_TRAP
#else
	bne	s3, s5, fail
#endif
	.endm

	.macro	CHECK_VALUE value
#ifndef ZAMA16B_DISABLED
	li	t0, \value
	bne	a2, t0, fail
#endif
	.endm

	.macro	CHECK_STORED off, value
#ifndef ZAMA16B_DISABLED
	ld	t0, \off(s6)
	li	t1, \value
	bne	t0, t1, fail
#endif
	sd	zero, 0(s6)
	sd	zero, 8(s6)
	sd	zero, 16(s6)
	.endm

	.text
	.global	_start
_start:
	lla	t0, trap
	csrw	mtvec, t0

	li	s3, 0
	lla	s4, buf
	lla	s6, sbuf

	/* ---- Loads within a granule ---- */
	EXPECT	CAUSE_LOAD_MISALIGNED, s4, 1
	LH_AQ(S4)
	CHECK_WITHIN
	CHECK_VALUE 0x0201
	RESTORE	s4, 1

	EXPECT	CAUSE_LOAD_MISALIGNED, s4, 1
	LW_AQ(S4)
	CHECK_WITHIN
	CHECK_VALUE 0x04030201
	RESTORE	s4, 1

	EXPECT	CAUSE_LOAD_MISALIGNED, s4, 10
	LW_AQ(S4)
	CHECK_WITHIN
	CHECK_VALUE 0x0d0c0b0a
	RESTORE	s4, 10

	EXPECT	CAUSE_LOAD_MISALIGNED, s4, 4
	LD_AQ(S4)
	CHECK_WITHIN
	CHECK_VALUE 0x0b0a090807060504
	RESTORE	s4, 4

	EXPECT	CAUSE_LOAD_MISALIGNED, s4, 17
	LD_AQ(S4)
	CHECK_WITHIN
	CHECK_VALUE 0x1817161514131211
	RESTORE	s4, 17

	/* ---- Loads crossing a granule boundary ---- */
	EXPECT	CAUSE_LOAD_MISALIGNED, s4, 15
	LH_AQ(S4)
	CHECK_TRAP
	RESTORE	s4, 15

	EXPECT	CAUSE_LOAD_MISALIGNED, s4, 13
	LW_AQ(S4)
	CHECK_TRAP
	RESTORE	s4, 13

	EXPECT	CAUSE_LOAD_MISALIGNED, s4, 9
	LD_AQ(S4)
	CHECK_TRAP
	RESTORE	s4, 9

	/* ---- Stores within a granule ---- */
	li	t6, 0x1122334455667788

	EXPECT	CAUSE_STORE_MISALIGNED, s6, 3
	SH_RL(S6)
	CHECK_WITHIN
	RESTORE	s6, 3
	CHECK_STORED 0, 0x0000007788000000

	EXPECT	CAUSE_STORE_MISALIGNED, s6, 5
	SW_RL(S6)
	CHECK_WITHIN
	RESTORE	s6, 5
	CHECK_STORED 8, 0x0000000000000055

	EXPECT	CAUSE_STORE_MISALIGNED, s6, 4
	SD_RL(S6)
	CHECK_WITHIN
	RESTORE	s6, 4
	CHECK_STORED 8, 0x0000000011223344

	/* ---- Stores crossing a granule boundary ---- */
	EXPECT	CAUSE_STORE_MISALIGNED, s6, 15
	SH_RL(S6)
	CHECK_TRAP
	RESTORE	s6, 15
	CHECK_STORED 8, 0

	EXPECT	CAUSE_STORE_MISALIGNED, s6, 14
	SW_RL(S6)
	CHECK_TRAP
	RESTORE	s6, 14
	CHECK_STORED 8, 0

	EXPECT	CAUSE_STORE_MISALIGNED, s6, 12
	SD_RL(S6)
	CHECK_TRAP
	RESTORE	s6, 12
	CHECK_STORED 8, 0

	/* An aligned access never traps. */
	mv	s5, s3
	addi	s4, s4, 8
	LD_AQ(S4)
	addi	s4, s4, -8
	bne	s3, s5, fail
	li	t0, 0x0f0e0d0c0b0a0908
	bne	a2, t0, fail

	li	a0, 0
	j	_exit

	/*
	 * Check mcause (misaligned, or the matching access fault) and
	 * mtval, count the trap and skip the 4-byte instruction.
	 */
	.balign	4
trap:
	csrr	t0, mcause
	beq	t0, s1, 1f
	addi	t1, s1, 1
	bne	t0, t1, fail
1:
	csrr	t1, mtval
	bne	t1, s2, fail
	addi	s3, s3, 1
	csrr	t0, mepc
	addi	t0, t0, 4
	csrw	mepc, t0
	mret

fail:
	li	a0, 1
_exit:
	lla	a1, semiargs
	li	t0, 0x20026		/* ADP_Stopped_ApplicationExit */
	sd	t0, 0(a1)
	sd	a0, 8(a1)
	li	a0, 0x20		/* TARGET_SYS_EXIT_EXTENDED */
	.balign	16
	slli	zero, zero, 0x1f
	ebreak
	srai	zero, zero, 0x7
	j	.

	.data
	.balign	16
semiargs:
	.space	16
	.balign	64
buf:
	.byte	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07
	.byte	0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
	.byte	0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17
	.byte	0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f
	.balign	64
sbuf:
	.space	32
