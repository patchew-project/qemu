/*
 * Cross-modifying code: one CPU rewrites an instruction while other
 * CPUs keep executing it (https://gitlab.com/qemu-project/qemu/-/issues/4669).
 *
 * CPU0 owns a page of code holding "movz x0, #n; ret". For each round
 * it stores a new n, performs the architected cache maintenance
 * (DC CVAU, DSB ISH, IC IVAU, DSB ISH, ISB) and then publishes n with a
 * store-release. The other CPUs load-acquire the published value v,
 * execute an ISB and call the page. Once v has been observed the
 * modification has completed, so the call must return at least v; a
 * smaller value means a stale translation of the old instruction ran.
 *
 * Run with -smp 2 or more; up to MAX_CPUS are used.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdbool.h>
#include <minilib.h>

#define MAX_CPUS        8
#define ROUNDS          20000   /* must fit in movz's 16-bit immediate */
#define DELAY_LOOPS     1000    /* writer pause after each publish */

#define PSCI_CPU_ON_64  0xc4000003ul

#define MOVZ_X0(imm)    (0xd2800000u | ((uint32_t)(imm) << 5))
#define RET             0xd65f03c0u

#define READ_ONCE(x)        __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define WRITE_ONCE(x, v)    __atomic_store_n(&(x), (v), __ATOMIC_RELAXED)

/* from Linux's include/linux/stringify.h */
#define __stringify_1(x...) #x
#define __stringify(x...)   __stringify_1(x)

#define read_sysreg(r) ({                                           \
            uint64_t __val;                                         \
            asm volatile("mrs %0, " __stringify(r) : "=r" (__val)); \
            __val;                                                  \
})

/*
 * A page of its own in the executable (and writable) text mapping, so
 * no other code shares the page being modified.
 */
asm(".text\n"
    ".balign 4096\n"
    "code_page:\n"
    ".space 4096\n");
extern uint32_t code_page[];

static uint32_t published;
static uint32_t finished[MAX_CPUS];
static uint64_t calls[MAX_CPUS];
static uint64_t stale_calls[MAX_CPUS];
static uint32_t stale_rounds[MAX_CPUS];
static uint32_t first_stale[MAX_CPUS];

/* CPU0's EL1 MMU configuration, copied by the secondaries */
struct boot_regs {
    uint64_t vbar, mair, tcr, ttbr0, sctlr, cpacr;
};
static struct boot_regs __attribute__((used)) boot_regs;

#define STACK_SIZE 4096
static uint8_t stacks[MAX_CPUS][STACK_SIZE] __attribute__((aligned(16)));

static uint32_t this_cpu(void)
{
    return read_sysreg(mpidr_el1) & 0xff;
}

/* Make a store to code visible to instruction fetch on all CPUs */
static void sync_code(void *addr)
{
    asm volatile("dc cvau, %0\n"
                 "dsb ish\n"
                 "ic ivau, %0\n"
                 "dsb ish\n"
                 "isb"
                 : : "r" (addr) : "memory");
}

static void __attribute__((used)) secondary_main(void)
{
    uint64_t (*fn)(void) = (uint64_t (*)(void))code_page;
    uint32_t cpu = this_cpu();
    uint32_t v, last_stale = 0;

    do {
        uint64_t r;

        v = __atomic_load_n(&published, __ATOMIC_ACQUIRE);
        asm volatile("isb" : : : "memory");
        r = fn();
        calls[cpu]++;
        if (r < v) {
            stale_calls[cpu]++;
            if (v != last_stale) {
                stale_rounds[cpu]++;
                last_stale = v;
            }
            if (!first_stale[cpu]) {
                first_stale[cpu] = v;
            }
        }
    } while (v < ROUNDS);

    __atomic_store_n(&finished[cpu], 1, __ATOMIC_RELEASE);
}

/*
 * Entered by PSCI CPU_ON at EL1 with the MMU off; x0 holds the context
 * ID, which is the top of this CPU's stack.
 */
asm(".text\n"
    ".type secondary_entry, %function\n"
    "secondary_entry:\n"
    "    mov sp, x0\n"
    "    adrp x1, boot_regs\n"
    "    add x1, x1, :lo12:boot_regs\n"
    "    ldp x2, x3, [x1, #0]\n"
    "    msr vbar_el1, x2\n"
    "    msr mair_el1, x3\n"
    "    ldp x2, x3, [x1, #16]\n"
    "    msr tcr_el1, x2\n"
    "    msr ttbr0_el1, x3\n"
    "    ldp x2, x3, [x1, #32]\n"
    "    msr cpacr_el1, x3\n"
    "    isb\n"
    "    dsb sy\n"
    "    msr sctlr_el1, x2\n"
    "    isb\n"
    "    bl secondary_main\n"
    "1:  wfi\n"
    "    b 1b\n");

static int64_t psci_cpu_on(uint64_t mpidr, uint64_t entry, uint64_t ctx)
{
    register uint64_t x0 asm("x0") = PSCI_CPU_ON_64;
    register uint64_t x1 asm("x1") = mpidr;
    register uint64_t x2 asm("x2") = entry;
    register uint64_t x3 asm("x3") = ctx;

    asm volatile("hvc #0"
                 : "+r" (x0), "+r" (x1), "+r" (x2), "+r" (x3)
                 :
                 : "memory");
    return x0;
}

int main(void)
{
    uint32_t ncpus = 1, readers, done, total_rounds = 0;
    uint64_t total_calls = 0, total_stale = 0, entry;

    boot_regs.vbar = read_sysreg(vbar_el1);
    boot_regs.mair = read_sysreg(mair_el1);
    boot_regs.tcr = read_sysreg(tcr_el1);
    boot_regs.ttbr0 = read_sysreg(ttbr0_el1);
    boot_regs.sctlr = read_sysreg(sctlr_el1);
    boot_regs.cpacr = read_sysreg(cpacr_el1);

    WRITE_ONCE(code_page[0], MOVZ_X0(0));
    WRITE_ONCE(code_page[1], RET);
    sync_code(&code_page[0]);
    asm volatile("dsb sy" : : : "memory");

    asm("adrp %0, secondary_entry\n"
        "add %0, %0, :lo12:secondary_entry" : "=r" (entry));

    for (uint32_t cpu = 1; cpu < MAX_CPUS; cpu++) {
        if (psci_cpu_on(cpu, entry,
                        (uint64_t)&stacks[cpu][STACK_SIZE]) != 0) {
            break;
        }
        ncpus++;
    }
    readers = ncpus - 1;
    if (readers < 1) {
        ml_printf("SKIP: need -smp 2 or more (found %d CPUs)\n", ncpus);
        return 0;
    }
    ml_printf("%d CPUs, %d readers, %d rounds\n", ncpus, readers, ROUNDS);

    for (uint32_t n = 1; n <= ROUNDS; n++) {
        WRITE_ONCE(code_page[0], MOVZ_X0(n));
        sync_code(&code_page[0]);
        __atomic_store_n(&published, n, __ATOMIC_RELEASE);
        for (uint32_t spin = 0; spin < DELAY_LOOPS; spin++) {
            asm volatile("" : : : "memory");
        }
    }

    do {
        done = 0;
        for (uint32_t cpu = 1; cpu < ncpus; cpu++) {
            done += __atomic_load_n(&finished[cpu], __ATOMIC_ACQUIRE);
        }
    } while (done < readers);

    for (uint32_t cpu = 1; cpu < ncpus; cpu++) {
        ml_printf("cpu%d: %ld calls, %ld stale in %d rounds (first at %d)\n",
                  cpu, calls[cpu], stale_calls[cpu], stale_rounds[cpu],
                  first_stale[cpu]);
        total_calls += calls[cpu];
        total_stale += stale_calls[cpu];
        total_rounds += stale_rounds[cpu];
    }

    if (total_stale) {
        ml_printf("FAIL: %ld of %ld calls ran stale code (%d rounds)\n",
                  total_stale, total_calls, total_rounds);
        return 1;
    }
    ml_printf("PASS\n");
    return 0;
}
