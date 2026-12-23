/*
 * Test that sctrclr executed in S-mode with mstateen0.CTR = 0 raises an
 * illegal instruction exception and writes the instruction encoding
 * (0x10400073) to stval.
 *
 * The exit code is 0 on success, otherwise the number of the failing check.
 *
 * Reduced from the issue described in
 * https://gitlab.com/qemu-project/qemu/-/work_items/4200.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define MSTATEEN0       0x30c
#define STATEEN0_SE0    (1 << 63)

	.option	norvc

	.text
	.global	_start
_start:
	/* Unexpected traps to M-mode fail the test. */
	lla	t0, machine_trap
	csrw	mtvec, t0

	/* Delegate illegal-instruction exceptions to S-mode. */
	li	t0, 1 << 2
	csrs	medeleg, t0

	lla	t0, supervisor_trap
	csrw	stvec, t0

	/* Give S-mode read, write and execute access to all memory. */
	li	t0, -1
	csrw	pmpaddr0, t0
	li	t0, 0xf
	csrw	pmpcfg0, t0

	/* mstateen0: SE0 set, CTR clear. */
	li	t0, STATEEN0_SE0
	csrw	MSTATEEN0, t0

	/* Select S-mode for mret. */
	li	t0, 3 << 11
	csrc	mstatus, t0
	li	t0, 1 << 11
	csrs	mstatus, t0

	lla	t0, supervisor_start
	csrw	mepc, t0
	mret

supervisor_start:
	/* sctrclr must trap because mstateen0.CTR is 0. */
	li	a0, 1
sctrclr_insn:
	.word	0x10400073
	j	_exit

machine_trap:
	li	a0, 2
	j	_exit

supervisor_trap:
	li	a0, 3
	csrr	t0, scause
	li	t1, 2
	bne	t0, t1, _exit

	li	a0, 4
	csrr	t0, sepc
	lla	t1, sctrclr_insn
	bne	t0, t1, _exit

	li	a0, 5
	csrr	t1, stval
	li	t2, 0x10400073
	bne	t1, t2, _exit

	li	a0, 0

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

	.data
	.balign	16
semiargs:
	.space	16
