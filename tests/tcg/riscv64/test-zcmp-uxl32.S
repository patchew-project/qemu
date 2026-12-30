/*
 * Test Zcmp cm.push / cm.pop / cm.popretz in U-mode with UXL = 32.
 *
 * With an effective XLEN of 32 on a 64-bit target, the stack pointer
 * used by cm.push and cm.pop must still be read from sp. Before the fix,
 * translating these instructions hit "temp_load: code should not be
 * reached" (gitlab issue 3979).
 *
 * The code below is assembled for RV64, but runs with XLEN = 32, so the
 * stack adjustment of each instruction follows the RV32 rules: 16 bytes
 * for {ra, s0-s1} with an spimm of 0. The constants need only lui, so
 * that no RV64-only instruction such as addiw is emitted for U-mode.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

	.option	norelax
	.option	norvc

/*
 * Emitted with .half so that the test does not depend on assembler
 * support for Zcmp. Encoded for RV64, as the assembler sees it.
 */
#define CM_PUSH_RA_S0_S1_M32	.half 0xb862	/* cm.push {ra, s0-s1}, -32 */
#define CM_POP_RA_S0_S1_32	.half 0xba62	/* cm.pop {ra, s0-s1}, 32 */
#define CM_POPRETZ_RA_S0_S1_32	.half 0xbc62	/* cm.popretz {ra, s0-s1}, 32 */

#define MSTATUS_MPP	(3 << 11)
#define MSTATUS_UXL	(3 << 32)
#define UXL_32		(1 << 32)

	.text
	.global	_start
_start:
	lla	t0, mtrap
	csrw	mtvec, t0

	/* Let U-mode access all of memory. */
	li	t0, -1
	csrw	pmpaddr0, t0
	li	t0, 0x1f		/* NAPOT, RWX */
	csrw	pmpcfg0, t0

	/* MPP = U, UXL = 32, in a single write. */
	csrr	t1, mstatus
	li	t0, MSTATUS_MPP | MSTATUS_UXL
	not	t0, t0
	and	t1, t1, t0
	li	t0, UXL_32
	or	t1, t1, t0
	csrw	mstatus, t1
	csrr	t1, mstatus
	li	t0, MSTATUS_UXL
	and	t1, t1, t0
	li	t0, UXL_32
	bne	t1, t0, fail		/* UXL = 32 not supported */

	lla	t0, user
	csrw	mepc, t0
	lla	sp, stack_top
	mret

	/* U-mode, XLEN = 32. a0 = 0 on success. */
user:
	li	a0, 1
	mv	s2, sp
	li	ra, 0x0a0a0000
	li	s0, 0x10101000
	li	s1, 0x11111000
	CM_PUSH_RA_S0_S1_M32
	addi	t0, s2, -16
	bne	sp, t0, 1f
	lw	t0, 12(sp)
	li	t1, 0x11111000
	bne	t0, t1, 1f
	lw	t0, 8(sp)
	li	t1, 0x10101000
	bne	t0, t1, 1f
	lw	t0, 4(sp)
	li	t1, 0x0a0a0000
	bne	t0, t1, 1f

	li	ra, 0
	li	s0, 0
	li	s1, 0
	CM_POP_RA_S0_S1_32
	bne	sp, s2, 1f
	li	t0, 0x0a0a0000
	bne	ra, t0, 1f
	li	t0, 0x10101000
	bne	s0, t0, 1f
	li	t0, 0x11111000
	bne	s1, t0, 1f

	/* cm.popretz returns to the popped ra with a0 = 0. */
	lla	ra, 2f
	CM_PUSH_RA_S0_S1_M32
	lla	ra, 1f
	CM_POPRETZ_RA_S0_S1_32
1:
	ecall				/* a0 != 0: fail */
2:
	bne	sp, s2, 1b
	ecall				/* a0 = 0: pass */

	/* Any trap other than the ecall from U-mode is a fail. */
	.balign	4
mtrap:
	csrr	t0, mcause
	li	t1, 8			/* ecall from U-mode */
	beq	t0, t1, _exit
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
	.balign	16
	.space	256
stack_top:
