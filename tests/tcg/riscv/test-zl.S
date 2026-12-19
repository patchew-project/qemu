/*
 * Zl lengths, required fetches and IALIGN=16 with C/Zca disabled.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
    .option norvc
    .option norelax
    .text
    .balign 4096
    .global _start

    /* s0: faulting PC; s1: cause; s2: tval; s3: resume PC. */
    .macro expect_exception cause, offset=0
    li s1, \cause
    lla s3, 1f
    jalr zero, \offset(s0)
1:
    .endm

_start:
    lla t0, trap_handler
    csrw mtvec, t0
    csrw mie, zero
    li s4, 0
    csrr t0, misa
    andi t0, t0, 4
    bnez t0, failed

    /*
     * Lock two read-only PMP regions so they also apply in M-mode:
     * the last word of one page (NA4) and a separate 4 KiB page (NAPOT).
     * Allow S-mode access everywhere else.
     */
    lla t0, noexec_word
    srli t0, t0, 2
    csrw pmpaddr0, t0
    lla t0, noexec_page
    srli t0, t0, 2
    ori t0, t0, (4096 / 8 - 1)
    csrw pmpaddr1, t0
    li t0, -1
    csrw pmpaddr2, t0
    li t0, 0x1f9991             /* RWX NAPOT, locked R NAPOT, locked R NA4 */
    csrw pmpcfg0, t0

    /*
     * These CPUs do not implement this 48-bit custom encoding, so a
     * complete fetch leads to an illegal instruction exception.
     * Fetching parcel D would instead cause an instruction access fault.
     */
    lla s0, page_tail
#if __riscv_xlen == 64
    li s2, 0x5a692468005f
#else
    li s2, 0x2468005f
#endif
    expect_exception 2

    /* Change only C. Both 64-bit and reserved lengths require D. */
    lla s2, noexec_page
    li t0, 0x5a63
    sh t0, 4(s0)
    fence.i
    expect_exception 1
    li t0, 0x5a7f
    sh t0, 4(s0)
    fence.i
    expect_exception 1

    /* Move A and B forward by two bytes so that C faults instead. */
    addi s0, s0, 2
    li t0, 0x2468005f
    sw t0, 0(s0)
    fence.i
    expect_exception 1

    /* The ADDI must execute before fetching the protected word. */
    lla s0, noexec_word
    mv s2, s0
    li a0, 0
    expect_exception 1, -4
    li t0, 1
    bne a0, t0, failed

    lla s0, insn64
#if __riscv_xlen == 64
    li s2, 0x9abc5a632468005f
#else
    li s2, 0x2468005f
#endif
    expect_exception 2

    /* JAL and a word-aligned BEQ must reach halfword targets. */
    jal zero, half_jal
    j failed
    .balign 4, 0
    .2byte 0
half_jal:
    j branch_entry
    .balign 4, 0
branch_entry:
    beq zero, zero, half_branch
    j failed
    .balign 4, 0
    .2byte 0
half_branch:
    lla t0, half_return
    andi t1, t0, 3
    li t2, 2
    bne t1, t2, failed
    csrw mepc, t0
    csrr t1, mepc
    bne t0, t1, failed
    li t1, 0x1800
    csrs mstatus, t1
    mret
    .balign 4, 0
    .2byte 0
half_return:
    lla s0, compressed
    li s2, 1
    expect_exception 2

    /* Check the same reserved encoding in M-mode and S-mode. */
    lla s0, insn_reserved
#if __riscv_xlen == 64
    li s2, 0x9abc5a7f2468005f
#else
    li s2, 0x2468005f
#endif
    expect_exception 2
    li t0, 8
    bne s4, t0, failed

    lla t0, supervisor_trap_handler
    csrw stvec, t0
    li t0, 4
    csrw medeleg, t0
    csrw mepc, s0
    li t0, 0x1800
    csrc mstatus, t0
    li t0, 0x800
    csrs mstatus, t0
    mret

    .balign 4, 0
trap_handler:
    csrr t0, mcause
    bne t0, s1, failed
    csrr t0, mepc
    bne t0, s0, failed
    csrr t0, mtval
    bne t0, s2, failed
    addi s4, s4, 1
    csrw mepc, s3
    mret

    .balign 4, 0
supervisor_trap_handler:
    csrr t0, scause
    bne t0, s1, failed
    csrr t0, sepc
    bne t0, s0, failed
    csrr t0, stval
    bne t0, s2, failed
    j passed

    /* Use the custom opcode group (inst[6:5] = 10) on a generic CPU. */
insn64:
    .2byte 0x005f, 0x2468, 0x5a63, 0x9abc
insn_reserved:
    .2byte 0x005f, 0x2468, 0x5a7f, 0x9abc
compressed:
    .2byte 0x0001, 0

    .balign 4, 0
passed:
    li a0, 4
    lla a1, pass
    .balign 16
    slli zero, zero, 31
    ebreak
    srai zero, zero, 7
    li a0, 0
    j exit
failed:
    li a0, 1
exit:
    lla a1, semiargs
#if __riscv_xlen == 64
    sd a0, 8(a1)
#else
    sw a0, 4(a1)
#endif
    li a0, 0x20
    .balign 16
    slli zero, zero, 31
    ebreak
    srai zero, zero, 7
    j .

    .org 0x1000 - 8
    addi a0, zero, 1
noexec_word:
    nop

    .org 0x2000 - 6
page_tail:
    .2byte 0x005f, 0x2468, 0x5a69
noexec_page:
    .2byte 0x9abc

    .data
    .balign 8
semiargs:
#if __riscv_xlen == 64
    .dword 0x20026, 0
#else
    .word 0x20026, 0
#endif
pass:
    .asciz "Zl PASS\n"
