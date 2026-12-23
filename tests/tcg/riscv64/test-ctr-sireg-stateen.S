/*
 * Test that sireg/vsireg accesses to CTR entry registers
 * (siselect/vsiselect in 0x200..0x2ff) honor mstateen0.CTR and
 * hstateen0.CTR.
 *
 * Smctr, State Enable Access Control:
 *  - with mstateen0.CTR = 0, below M-mode, sireg access with siselect in
 *    0x200..0x2ff raises an illegal instruction exception;
 *  - with mstateen0.CTR = 1 and hstateen0.CTR = 0, VS-mode access to sireg
 *    (really vsireg) with vsiselect in 0x200..0x2ff raises a virtual
 *    instruction exception.
 *
 * mstateen0.CSRIND and hstateen0.CSRIND stay 1 so siselect/sireg
 * themselves are accessible.
 *
 * Checks 1 and 3 (sctrctl) are controls that already worked; checks 2
 * and 4 (sireg) are the actual regression tests. The exit code is the
 * number of the first failing check, 0 if all pass.
 *
 * Reduced from the reproducer attached to
 * https://gitlab.com/qemu-project/qemu/-/work_items/4834.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define MSTATEEN0       0x30c
#define HSTATEEN0       0x60c
#define SCTRCTL         0x14e
#define SISELECT        0x150
#define SIREG           0x151

#define STATEEN0_SE0    (1 << 63)
#define STATEEN0_CSRIND (1 << 60)
#define STATEEN0_CTR    (1 << 54)

#define CAUSE_ILLEGAL_INST      2
#define CAUSE_VIRT_INST         22

#define CTR_ENTRY_ISEL  0x200

/* Return to M-mode at \ret after running \target in HS-mode. */
.macro enter_hs target, ret
	lla	a0, \ret
	lla	t0, \target
	csrw	mepc, t0
	li	t0, 0x1800
	csrc	mstatus, t0
	li	t0, 0x800		/* MPP = S */
	csrs	mstatus, t0
	mret
.endm

/* No trap leaves s2 at -1, which never matches a cause. */
.macro check n, cause
	li	t1, \cause
	li	a0, \n
	bne	s2, t1, _exit
.endm

	.option	norvc
	.text
	.global	_start
_start:
	/* Allow lower privilege modes to access all memory. */
	li	t0, -1
	csrw	pmpaddr0, t0
	li	t0, 0x1f	/* NAPOT, RWX */
	csrw	pmpcfg0, t0

	lla	t0, m_trap
	csrw	mtvec, t0
	csrw	medeleg, zero
	csrw	mideleg, zero

	/* mstateen0: SE0 and CSRIND set, CTR clear. */
	li	t0, STATEEN0_SE0 | STATEEN0_CSRIND
	csrw	MSTATEEN0, t0

	/* Check 1 (control): S-mode sctrctl traps. */
	li	s2, -1
	enter_hs s_sctrctl, 1f
1:	check	1, CAUSE_ILLEGAL_INST

	/* Check 2: S-mode sireg with siselect in the CTR range traps. */
	li	s2, -1
	enter_hs s_sireg, 1f
1:	check	2, CAUSE_ILLEGAL_INST

	/* mstateen0.CTR = 1, hstateen0.CTR = 0. */
	li	t0, STATEEN0_SE0 | STATEEN0_CSRIND | STATEEN0_CTR
	csrw	MSTATEEN0, t0
	li	t0, STATEEN0_SE0 | STATEEN0_CSRIND
	csrw	HSTATEEN0, t0

	/* Check 3 (control): VS-mode sctrctl raises a virtual instruction. */
	li	s2, -1
	lla	a1, s_sctrctl
	enter_hs hs_to_vs, 1f
1:	check	3, CAUSE_VIRT_INST

	/* Check 4: VS-mode sireg (vsireg) in the CTR range likewise. */
	li	s2, -1
	lla	a1, s_sireg
	enter_hs hs_to_vs, 1f
1:	check	4, CAUSE_VIRT_INST

	li	a0, 0

/* Exit code in a0. */
_exit:
	lla	a1, semiargs
	li	t0, 0x20026	/* ADP_Stopped_ApplicationExit */
	sd	t0, 0(a1)
	sd	a0, 8(a1)
	li	a0, 0x20	/* TARGET_SYS_EXIT_EXTENDED */

	/* Semihosting call sequence. */
	.balign	16
	slli	zero, zero, 0x1f
	ebreak
	srai	zero, zero, 0x7
	j	.

/* Code run in S-mode or VS-mode; ecall returns to M-mode at a0. */
s_sctrctl:
	csrr	t1, SCTRCTL
	ecall

s_sireg:
	li	t0, CTR_ENTRY_ISEL
	csrw	SISELECT, t0
	csrr	t1, SIREG
	ecall

/* HS-mode: sret into VS-mode at a1. */
hs_to_vs:
	csrw	sepc, a1
	li	t0, 0x100
	csrs	sstatus, t0	/* SPP = S */
	li	t0, 0x80
	csrs	hstatus, t0	/* SPV = 1 */
	sret

/*
 * ecall from U/S/VS (causes 8-10): return to M-mode at a0.
 * Anything else: record mcause in s2, skip the instruction and resume
 * in the same mode.
 */
	.balign	4
m_trap:
	csrr	t3, mcause
	addi	t4, t3, -8
	bltz	t4, 1f
	addi	t4, t3, -11
	bgez	t4, 1f
	li	t0, 0x1800
	csrs	mstatus, t0	/* MPP = M */
	csrw	mepc, a0
	mret
1:	mv	s2, t3
	csrr	t4, mepc
	addi	t4, t4, 4
	csrw	mepc, t4
	mret

	.data
	.balign	16
semiargs:
	.space	16
