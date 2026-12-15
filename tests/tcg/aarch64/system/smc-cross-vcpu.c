/*
 * Code patched by one vCPU while another one runs it
 *
 * Copyright (c) 2026 Ole André Vadla Ravnås
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <minilib.h>

#define ROUNDS 10000

#define INSN_NOP   0xd503201fu
#define INSN_B_12  0x14000003u
#define INSN_MOV_1 0x52800020u
#define INSN_MOV_2 0x52800040u
#define INSN_RET   0xd65f03c0u

/*
 * Patching the first instruction between NOP and B selects which value is
 * returned.  Both are among the instructions that may be modified while
 * another PE executes them.
 */
static uint32_t code[1024] __attribute__((aligned(4096), section(".data")));

static uint64_t seen[3];

#define read_sysreg(r) ({                                   \
            uint64_t __val;                                 \
            asm volatile("mrs %0, " #r : "=r" (__val));     \
            __val;                                          \
})

/*
 * At EL2 with virtualization enabled, QEMU's PSCI implementation uses the
 * SMC conduit.
 */
#define PSCI_CPU_ON 0xc4000003UL

static uint64_t psci_cpu_on(uint64_t mpidr, uint64_t entry)
{
    register uint64_t x0 asm("x0") = PSCI_CPU_ON;
    register uint64_t x1 asm("x1") = mpidr;
    register uint64_t x2 asm("x2") = entry;
    register uint64_t x3 asm("x3") = 0;

    asm volatile("smc #0" : "+r" (x0) : "r" (x1), "r" (x2), "r" (x3)
                 : "memory");
    return x0;
}

asm(".pushsection .bss\n"
    ".balign 16\n"
    "secondary_stack:\n"
    ".space 4096\n"
    "secondary_stack_end:\n"
    ".popsection\n"
    ".global secondary_entry\n"
    "secondary_entry:\n"
    "adrp x0, secondary_stack_end\n"
    "add x0, x0, :lo12:secondary_stack_end\n"
    "mov sp, x0\n"
    "b secondary_main\n");

static void __attribute__((used)) secondary_main(void)
{
    int (*func)(void) = (int (*)(void))code;

    for (;;) {
        int r;

        asm volatile("isb" : : : "memory");
        r = func();
        uint64_t *counter = &seen[(r == 1 || r == 2) ? r : 0];

        /* Only this CPU writes the counters. */
        __atomic_store_n(counter, *counter + 1, __ATOMIC_RELAXED);
    }
}

static void sync_code(void *start, void *end)
{
    asm volatile("dc cvau, %0" : : "r" (start) : "memory");
    asm volatile("dsb ish" : : : "memory");
    for (uint8_t *p = start; p < (uint8_t *)end; p += 4) {
        asm volatile("ic ivau, %0" : : "r" (p) : "memory");
    }
    asm volatile("dsb ish\n\tisb" : : : "memory");
}

static void patch(uint32_t insn)
{
    __atomic_store_n(&code[0], insn, __ATOMIC_RELAXED);
    sync_code(&code[0], &code[1]);
}

static int await_sighting(int value, uint64_t deadline)
{
    uint64_t before = __atomic_load_n(&seen[value], __ATOMIC_RELAXED);

    while (__atomic_load_n(&seen[value], __ATOMIC_RELAXED) == before) {
        if (read_sysreg(cntvct_el0) > deadline) {
            return 0;
        }
    }
    return 1;
}

int main(void)
{
    uint64_t entry, freq;
    int round;

    ml_printf("Cross-vCPU code modification test\n");

    code[0] = INSN_NOP;
    code[1] = INSN_MOV_1;
    code[2] = INSN_RET;
    code[3] = INSN_MOV_2;
    code[4] = INSN_RET;
    sync_code(&code[0], &code[5]);

    asm("adrp %0, secondary_entry\n"
        "add %0, %0, :lo12:secondary_entry" : "=r" (entry));
    if (psci_cpu_on(1, entry) != 0) {
        ml_printf("FAIL: cannot start CPU 1\n");
        return 1;
    }

    freq = read_sysreg(cntfrq_el0);
    if (!await_sighting(1, read_sysreg(cntvct_el0) + 10 * freq)) {
        ml_printf("FAIL: CPU 1 does not run the code\n");
        return 1;
    }

    for (round = 0; round < ROUNDS; round++) {
        patch(INSN_B_12);
        if (!await_sighting(2, read_sysreg(cntvct_el0) + 5 * freq)) {
            break;
        }
        patch(INSN_NOP);
        if (!await_sighting(1, read_sysreg(cntvct_el0) + 5 * freq)) {
            break;
        }
    }

    if (round != ROUNDS) {
        ml_printf("FAIL: CPU 1 still runs the old code in round %d\n", round);
        return 1;
    }
    if (seen[0] != 0) {
        ml_printf("FAIL: unexpected return value\n");
        return 1;
    }

    ml_printf("PASS\n");
    return 0;
}
