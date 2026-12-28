/* SPDX-License-Identifier: GPL-2.0-or-later */

    .text
    .globl _start
_start:
    addik   r3, r0, data
    addik   r4, r3, 0
    addik   r5, r0, 1

    /* The reversed load selects the other halfword without changing r3. */
    lhur    r7, r3, r0
    xor     r6, r3, r4
    bnei    r6, exit
    xori    r6, r7, 0x7856
    bnei    r6, exit

    /* Neither ordinary addressing mode should reverse the address. */
    lhu     r7, r3, r0
    xori    r6, r7, 0x1234
    bnei    r6, exit
    lhui    r7, r3, 0
    xori    r6, r7, 0x1234
    bnei    r6, exit
    addik   r5, r0, 0
exit:
    addik   r12, r0, 1
    brki    r14, 8

    .section .rodata
    .balign 4
data:
    .short  0x1234, 0x5678
