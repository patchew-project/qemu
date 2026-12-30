/*
 * Test that traps from VS-mode which write a guest virtual address to
 * mtval also set mstatus.GVA, and that the same traps from M-mode leave
 * it clear.
 *
 * Covered: misaligned jump target, misaligned sc.w, sc.w and cbo.clean
 * to an MMIO address. These faults are not raised through the TLB fill
 * or unaligned access hooks.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define MSTATUS_MPP		(3 << 11)
#define MSTATUS_MPV		(1 << 39)
#define MSTATUS_GVA		(1 << 38)
#define ENVCFG_CBCFE		(1 << 6)

#define CAUSE_INST_ADDR_MIS	0
#define CAUSE_STORE_ADDR_MIS	6
#define CAUSE_STORE_ACCESS	7

#define MMIO_ADDR		0x10000000	/* virt UART */

/* cbo.clean (a0) */
#define CBO_CLEAN_A0		.word 0x0015200f

	.option	norvc
	.text
	.global	_start
_start:
	lla	t0, mtrap
	csrw	mtvec, t0
	csrw	medeleg, zero

	li	t0, -1
	csrw	pmpaddr0, t0
	li	t0, 0x1f		/* NAPOT, RWX */
	csrw	pmpcfg0, t0

	li	t0, ENVCFG_CBCFE
	csrs	menvcfg, t0
	csrs	henvcfg, t0
	csrw	hgatp, zero
	csrw	vsatp, zero

	/*
	 * Each case sets:
	 *   s1 = expected mcause, s2 = expected mtval,
	 *   s3 = expected mstatus.GVA, s4 = where mtrap continues.
	 */

	/* Misaligned jump target from VS-mode. */
	lla	s2, target
	addi	s2, s2, 2
	li	s1, CAUSE_INST_ADDR_MIS
	li	s3, MSTATUS_GVA
	lla	s4, 1f
	lla	a0, vs_jump
	j	enter_vs
1:
	/* Misaligned sc.w from VS-mode. */
	lla	s2, buf
	addi	s2, s2, 2
	li	s1, CAUSE_STORE_ADDR_MIS
	li	s3, MSTATUS_GVA
	lla	s4, 1f
	lla	a0, vs_sc
	j	enter_vs
1:
	/* The same from M-mode: GVA must be clear again. */
	lla	s2, buf
	addi	s2, s2, 2
	li	s1, CAUSE_STORE_ADDR_MIS
	li	s3, 0
	lla	s4, 1f
	mv	a0, s2
	sc.w	t0, zero, (a0)
	j	fail
1:
	/* sc.w to MMIO from VS-mode. */
	li	s2, MMIO_ADDR
	li	s1, CAUSE_STORE_ACCESS
	li	s3, MSTATUS_GVA
	lla	s4, 1f
	lla	a0, vs_sc
	j	enter_vs
1:
	/* cbo.clean to MMIO from VS-mode. */
	li	s2, MMIO_ADDR
	li	s1, CAUSE_STORE_ACCESS
	li	s3, MSTATUS_GVA
	lla	s4, 1f
	lla	a0, vs_cbo
	j	enter_vs
1:
	li	a0, 0
	j	_exit

	/* mret to the VS-mode code at a0, passing s2 in a1. */
enter_vs:
	li	t0, MSTATUS_MPP
	csrc	mstatus, t0
	li	t0, (1 << 11) | MSTATUS_MPV	/* MPP = S, MPV = 1 */
	csrs	mstatus, t0
	csrw	mepc, a0
	mv	a1, s2
	mret

vs_jump:
	jr	a1
vs_sc:
	sc.w	t0, zero, (a1)
	ecall
vs_cbo:
	mv	a0, a1
	CBO_CLEAN_A0
	ecall

	.balign	8
target:
	nop
	nop
	ecall

	.balign	4
mtrap:
	csrr	t0, mcause
	bne	t0, s1, fail
	csrr	t0, mtval
	bne	t0, s2, fail
	csrr	t0, mstatus
	li	t1, MSTATUS_GVA
	and	t0, t0, t1
	bne	t0, s3, fail
	jr	s4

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
buf:
	.space	16
