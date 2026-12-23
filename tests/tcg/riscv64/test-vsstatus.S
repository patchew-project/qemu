/*
 * Test vsstatus read/write behavior and its effect on mstatus/sstatus
 * when entering VS-mode:
 *
 * 1) vsstatus.SD (bit 63) must read as 1 when vsstatus.FS = Dirty.
 * 2) M-mode only mstatus bits (TVM, TW, TSR) are WPRI in vsstatus and
 *    must read as zero.
 * 3) HS-mode writing TVM | TW | TSR in vsstatus and doing sret into
 *    VS-mode must not set those bits in mstatus.
 * 4) HS-mode writing SXL = 3 | FS = Dirty in vsstatus and doing sret
 *    into VS-mode must not change the XLEN: sstatus.SD must still be
 *    read from bit 63 in VS-mode.
 *
 * AI reduced from the reproducer attached to
 * https://gitlab.com/qemu-project/qemu/-/work_items/4787.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define MSTATUS_MPP_S       (1 << 11)
#define MSTATUS_MPP_M       (3 << 11)
#define MSTATUS_SPP         (1 << 8)
#define MSTATUS_FS_DIRTY    (3 << 13)
#define MSTATUS_TVM_TW_TSR  (7 << 20)
#define MSTATUS_SXL_128     (3 << 34)
#define HSTATUS_SPV         (1 << 7)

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
	csrw	hedeleg, zero

	/* Subtest 1: FS = Dirty in vsstatus must set vsstatus.SD. */
	li	t0, MSTATUS_FS_DIRTY
	csrw	vsstatus, t0
	csrr	t1, vsstatus
	srli	t1, t1, 63
	li	a0, 1
	beqz	t1, _exit

	/* Subtest 2: TVM | TW | TSR must read as zero from vsstatus. */
	li	t0, MSTATUS_TVM_TW_TSR
	csrw	vsstatus, t0
	csrr	t1, vsstatus
	and	t1, t1, t0
	li	a0, 2
	bnez	t1, _exit
	csrw	vsstatus, zero

	/*
	 * Subtest 3: go to HS-mode, write TVM | TW | TSR in vsstatus and
	 * sret into VS-mode. The ecall in VS-mode brings us back to M-mode
	 * where mstatus is saved in s3 by m_trap.
	 */
	li	t0, MSTATUS_MPP_S | MSTATUS_SPP
	csrw	mstatus, t0
	lla	t0, hs_tvm_tw_tsr
	csrw	mepc, t0
	lla	s10, after_sub3
	mret

hs_tvm_tw_tsr:
	li	t0, MSTATUS_TVM_TW_TSR
	csrw	vsstatus, t0
	li	t0, HSTATUS_SPV
	csrw	hstatus, t0
	lla	t0, vs_ecall
	csrw	sepc, t0
	sret

vs_ecall:
	ecall
	j	.

after_sub3:
	li	t0, MSTATUS_TVM_TW_TSR
	and	t1, s3, t0
	li	a0, 3
	bnez	t1, _exit

	/*
	 * Subtest 4: go to HS-mode, write SXL = 3 | FS = Dirty in vsstatus
	 * and sret into VS-mode, which reads sstatus.SD.
	 */
	li	t0, MSTATUS_MPP_S | MSTATUS_SPP
	csrw	mstatus, t0
	lla	t0, hs_sxl_128
	csrw	mepc, t0
	lla	s10, after_sub4
	mret

hs_sxl_128:
	li	t0, MSTATUS_SXL_128 | MSTATUS_FS_DIRTY
	csrw	vsstatus, t0
	li	t0, HSTATUS_SPV
	csrw	hstatus, t0
	lla	t0, vs_read_sstatus
	csrw	sepc, t0
	sret

vs_read_sstatus:
	csrr	s9, sstatus
	srli	s9, s9, 63
	ecall
	j	.

after_sub4:
	li	a0, 4
	beqz	s9, _exit

	li	a0, 0
	j	_exit

m_trap:
	/* Save mstatus, then resume M-mode at s10. */
	csrr	s3, mstatus
	csrw	mepc, s10
	li	t0, MSTATUS_MPP_M
	csrs	mstatus, t0
	mret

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

	.data
	.balign	16
semiargs:
	.space	16
