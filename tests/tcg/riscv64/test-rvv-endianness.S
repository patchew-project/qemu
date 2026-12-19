/* SPDX-License-Identifier: GPL-2.0-or-later */

	.option	norvc
	.option	norelax

	.text
	.globl	_start
_start:
	li	t0, (1 << 9)	/* Set mstatus.VS to Initial. */
	csrs	mstatus, t0
	vsetivli zero, 1, e32, m1, ta, ma
	li	a0, 0

	/* Check the numeric value loaded from a known byte sequence. */
	lla	t0, input
	li	t1, 0x61626380
	vle32.v	v1, (t0)
	vmv.x.s	t2, v1
	beq	t1, t2, 1f
	ori	a0, a0, 1

1:
	/* Store a value independent of the preceding load. */
	lla	t0, output
	li	t1, 0x01020304
	vmv.v.x	v1, t1
	vse32.v	v1, (t0)
	lwu	t2, 0(t0)
	beq	t1, t2, 2f
	ori	a0, a0, 2

2:
	/* The virt test finisher expects little-endian values. */
	li	t1, 0x55550000	/* FINISHER_PASS */
	beqz	a0, 3f
	li	t1, 0x33330000	/* FINISHER_FAIL */
	slli	a0, a0, 8
	or	t1, t1, a0
3:
	li	t0, 0x100000
	sw	t1, 0(t0)
	j	.

	.section .rodata
	.balign	4
input:
	.byte	0x61, 0x62, 0x63, 0x80

	.bss
	.balign	4
output:
	.space	4
