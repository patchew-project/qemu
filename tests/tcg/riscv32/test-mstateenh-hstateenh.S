/*
 * Test if we're not clearing upper bits from mstateen0h and
 * hstateen0h by writing mstateen0/hstateen0.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

	.option	norvc

	.text
	.global	_start
_start:
	lla	t0, trap
	csrw	mtvec, t0

	/* SE0 (bit 63) | ENVCFG (bit 62) */
	li	t0, 0xc0000000
	csrw	mstateen0h, t0
	csrw	hstateen0h, t0

	/* SE0 (bit 63) */
	li	t2, 0x80000000
	csrw	mstateen1h, t2

	/* mstateen0/hstateen0 bit 2 (JVT) */
	li	t1, 4
	csrs	mstateen0, t1
	csrs	hstateen0, t1

	/*
	 * This will wipe out mstateen1h if we're not
	 * handling the wr_mask for mstateen1 correctly.
	 */
	csrs	mstateen1, zero

	csrr	t3, mstateen1
	csrw	mstateen1, t3

	csrr	s1, mstateen0h
	csrr	s2, hstateen0h
	csrr	s3, mstateen1h

	li	a0, 1
	csrr	s1, mstateen0h
	bne	s1, t0, _fail

	li	a0, 2
	csrr	s2, hstateen0h
	bne	s2, t0, _fail

	li	a0, 3
	csrr	s3, mstateen1h
	bne	s3, t2, _fail

	li	a0, 0
	j	_pass

trap:
	li	a0, 4
	j	_fail


_pass:
	li	t0, 0x100000
	li	t1, 0x5555	/* FINISHER_PASS */
	sw	t1, 0(t0)
	j	.

_fail:
	li	t0, 0x100000
	li	t1, 0x13333	/* status = FINISHER_FAIL, code = 1 */
	sw	t1, 0(t0)
	j	.
