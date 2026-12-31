/*
 * On a hart with only M-mode, mstatus.MPP can only hold M (11b),
 * and MRET must stay in M-mode. See Gitlab 5322.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

.option norvc
	.text
	.global _start

_start:
	lla	t0, trap
	csrw	mtvec, t0
	li	t2, 3

	/* mstatus.MPP must be 11b after reset */
	csrr	s0, mstatus
	srli	s0, s0, 11
	and	s0, s0, t2
	bne	s0, t2, _fail

	/* Writing 00b (U-mode, not implemented) must leave MPP at 11b */
	li	t0, 3
	slli	t0, t0, 11
	csrc	mstatus, t0
	csrr	s0, mstatus
	srli	s0, s0, 11
	and	s0, s0, t2
	bne	s0, t2, _fail

	/* MRET must return to M-mode: the csrr below would trap otherwise */
	lla	t0, 1f
	csrw	mepc, t0
	mret
1:
	csrr	s0, mstatus
	srli	s0, s0, 11
	and	s0, s0, t2
	bne	s0, t2, _fail

	li	a0, 0
	j	_exit

_fail:
	li	a0, 1
	j	_exit

trap:
	# Any trap is a fail code 1
	li	a0, 1

# Exit code in a0
_exit:
	lla	a1, semiargs
	li	t0, 0x20026	# ADP_Stopped_ApplicationExit
	sd	t0, 0(a1)
	sd	a0, 8(a1)
	li	a0, 0x20	# TARGET_SYS_EXIT_EXTENDED

	# Semihosting call sequence
.balign	16
	slli	zero, zero, 0x1f
	ebreak
	srai	zero, zero, 0x7
	j	.

	.data
	.balign	16
semiargs:
	.space	16
