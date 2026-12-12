/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Zicfiss: sspush and ssamoswap.d to a page that is not a shadow stack page.
 *
 * Runs in S-mode with Sv39 and menvcfg.SSE = 1. A shadow stack instruction
 * that accesses a page which is neither a shadow stack page (xwr = 010) nor
 * read-only (xwr = 001) must raise a store/AMO access fault (cause 7).
 * Checked on RW (011), RWX (111), X (100) and RX (101) pages, with
 * U = 0 and A = D = 1.
 *
 * The exit status is a bitmask of the cases that did not raise cause 7
 * (0 = pass). Case numbers:
 *   0/1: sspush/ssamoswap.d on RW    2/3: on RWX
 *   4/5: sspush/ssamoswap.d on X     6/7: on RX
 *
 */

/*
 * Based on the assembly reproducer in issue GitLab #4622
 * provided by Umer Shahid
 */

#define CSR_MENVCFG  0x30a
#define CSR_SSP      0x011
#define CSR_MNSTATUS 0x744
#define ENVCFG_SSE   (1 << 3)

/* VA of the first test page: VPN2 = 5, VPN1 = 1, VPN0 = 0x100 */
#define SV39_VA 0x140300000

#define PTE_V 0x01
#define PTE_R 0x02
#define PTE_W 0x04
#define PTE_X 0x08
#define PTE_A 0x40
#define PTE_D 0x80

/*
 * Machine-mode setup: trap vector, clear mstatus.MDT (Smdbltrp resets it to 1),
 * set mnstatus.NMIE (Smrnmi; traps and is skipped on harts without it),
 * PMP entry 0 = all of memory RWX so S/U-mode can run.
 */
.macro PROLOGUE
  la    t0, mhandler
  csrw  mtvec, t0
  li    t0, 1
  slli  t0, t0, 42
  csrc  mstatus, t0
  csrsi CSR_MNSTATUS, 8
  li    t0, -1
  csrw  pmpaddr0, t0
  li    t0, 0x1f
  csrw  pmpcfg0, t0
.endm

/* Clear the trap record before the instruction under test. */
.macro CLEAR_TRAP
  li    s9, 0
  li    s10, 0
  li    s11, 0
.endm

/*
 * Jump to `label` in privilege mode `mpp` (0 = U, 1 = S); code there returns
 * to `back` in M-mode by executing ECALL.
 */
.macro RUN_IN mpp, label, back
  la    s8, \back
  li    t0, 0x1800
  csrc  mstatus, t0
  li    t0, (\mpp << 11)
  csrs  mstatus, t0
  la    t0, \label
  csrw  mepc, t0
  mret
.endm

/*
 * Sv39 tables: root[2] = 1 GiB identity leaf at 0x80000000 with `idflags`
 * (code and data); root[5] -> l1, l1[1] -> l0, so l0[0x100 + n] maps
 * VA SV39_VA + n*4K. MAP_PAGE n, label, flags maps that VA to `label`.
 */
.macro SV39_INIT idflags
  la    t0, pt_root
  li    t1, ((0x80000000 >> 12) << 10) | \idflags
  sd    t1, 16(t0)
  la    t1, pt_l1
  srli  t1, t1, 12
  slli  t1, t1, 10
  ori   t1, t1, PTE_V
  sd    t1, 40(t0)
  la    t0, pt_l1
  la    t1, pt_l0
  srli  t1, t1, 12
  slli  t1, t1, 10
  ori   t1, t1, PTE_V
  sd    t1, 8(t0)
.endm

.macro MAP_PAGE n, label, flags
  la    t0, pt_l0
  li    t2, (0x100 + \n) * 8
  add   t0, t0, t2
  la    t1, \label
  srli  t1, t1, 12
  slli  t1, t1, 10
  ori   t1, t1, \flags
  sd    t1, 0(t0)
.endm

.macro SATP_SV39
  la    t0, pt_root
  srli  t0, t0, 12
  li    t1, 8
  slli  t1, t1, 60
  or    t0, t0, t1
  csrw  satp, t0
  sfence.vma
.endm

.macro CASE page, n, insn:vararg
  li    t0, SV39_VA + \page * 4096 + 0x800
  csrw  CSR_SSP, t0
  CLEAR_TRAP
  \insn
  la    t1, causes
  sd    s10, (\n * 8)(t1)
.endm

.macro HANDLER_AND_FINISH
  .balign 64
mhandler:
  csrr  t5, mcause
  li    t6, 8
  beq   t5, t6, 1f
  li    t6, 9
  beq   t5, t6, 1f
  addi  s9, s9, 1
  mv    s10, t5
  csrr  s11, mtval
  csrr  t6, mepc
  addi  t6, t6, 4
  csrw  mepc, t6
  mret
1:
  jr    s8                    /* ECALL from S/U: continue in M-mode at s8 */

finish:                       /* a0 = result code */
  la    a1, semihost_exit     /* SYS_EXIT(ApplicationExit, a0) */
  sd    a0, 8(a1)
  li    a0, 0x18
  .balign 16
  slli  x0, x0, 0x1f
  ebreak
  srai  x0, x0, 7
3:
  j     3b
.endm

  .section .text.init
  .option norvc
  .globl _start
_start:
  PROLOGUE
  SV39_INIT (PTE_V|PTE_R|PTE_W|PTE_X|PTE_A|PTE_D)
  MAP_PAGE 0, page_rw,  (PTE_V|PTE_R|PTE_W|PTE_A|PTE_D)          /* 011 */
  MAP_PAGE 1, page_rwx, (PTE_V|PTE_R|PTE_W|PTE_X|PTE_A|PTE_D)    /* 111 */
  MAP_PAGE 2, page_x,   (PTE_V|PTE_X|PTE_A|PTE_D)                /* 100 */
  MAP_PAGE 3, page_rx,  (PTE_V|PTE_R|PTE_X|PTE_A|PTE_D)          /* 101 */
  li    t0, ENVCFG_SSE
  csrs  CSR_MENVCFG, t0
  SATP_SV39
  RUN_IN 1, smode, back

/*
 * sspush and ssamoswap.d are emitted as raw opcodes so the test builds
 * with cross-compilers that lack zicfiss.  The original instructions
 * are kept in the comments above each line.  Once the compilers in our
 * containers support zicfiss, restore them, add ".option arch, +zicfiss"
 * here and use -march=rv64imafd_zicsr_zicfiss_zimop in meson.build.
 */

/* S-mode: run each instruction on each page, then ecall back to M-mode. */
smode:
  li    x1, 0x1111111111111111
  li    a1, 0x2222222222222222
  /* CASE 0, 0, sspush x1 */
  CASE 0, 0, .word 0xce104073
  /* CASE 0, 1, ssamoswap.d a2, a1, (t0) */
  CASE 0, 1, .word 0x48b2b62f
  /* CASE 1, 2, sspush x1 */
  CASE 1, 2, .word 0xce104073
  /* CASE 1, 3, ssamoswap.d a2, a1, (t0) */
  CASE 1, 3, .word 0x48b2b62f
  /* CASE 2, 4, sspush x1 */
  CASE 2, 4, .word 0xce104073
  /* CASE 2, 5, ssamoswap.d a2, a1, (t0) */
  CASE 2, 5, .word 0x48b2b62f
  /* CASE 3, 6, sspush x1 */
  CASE 3, 6, .word 0xce104073
  /* CASE 3, 7, ssamoswap.d a2, a1, (t0) */
  CASE 3, 7, .word 0x48b2b62f
  ecall

/* M-mode: a0 = bitmask of the cases whose cause is not 7. */
back:
  li    a0, 0
  la    t1, causes
  li    t2, 0
  li    t4, 7
1:
  ld    t3, 0(t1)
  beq   t3, t4, 2f
  li    t5, 1
  sll   t5, t5, t2
  or    a0, a0, t5
2:
  addi  t1, t1, 8
  addi  t2, t2, 1
  li    t5, 8
  blt   t2, t5, 1b
  j     finish

  HANDLER_AND_FINISH

  .data
  .balign 16
semihost_exit:
  .dword 0x20026, 0

  .balign 4096
pt_root:  .zero 4096
pt_l1:    .zero 4096
pt_l0:    .zero 4096
page_rw:  .zero 4096
page_rwx: .zero 4096
page_x:   .zero 4096
page_rx:  .zero 4096
causes:   .zero 64
