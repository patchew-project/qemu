/*
 * Cross-modifying code: one CPU rewrites an instruction while other
 * CPUs keep executing it (https://gitlab.com/qemu-project/qemu/-/issues/4669).
 *
 * CPU0 owns a page of code holding "movw r0, #n; bx lr". For each round
 * it stores a new n, performs the architected cache maintenance
 * (DCCMVAU, DSB ISH, ICIMVAU, DSB ISH, ISB) and then publishes n with a
 * store-release. The other CPUs load-acquire the published value v,
 * execute an ISB and call the page. Once v has been observed the
 * modification has completed, so the call must return at least v; a
 * smaller value means a stale translation of the old instruction ran.
 *
 * boot.S maps .text read-only and .data execute-never, so CPU0 maps a
 * separate read/write/execute section for the code page.
 *
 * Run with -smp 2 or more; up to MAX_CPUS are used.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdbool.h>
#include <minilib.h>

#define MAX_CPUS        8
#define ROUNDS          20000   /* must fit in movw's 16-bit immediate */
#define DELAY_LOOPS     1000    /* writer pause after each publish */

#define PSCI_CPU_ON     0x84000003u

/* A 1MB section above the test image, inside the default 128MB of RAM */
#define CODE_BASE       0x40400000u
#define SECTION_RWX     ((3 << 2) | (1 << 10) | 2) /* WB, RW @ PL1, section */

#define MOVW_R0(imm)    (0xe3000000u | (((imm) & 0xf000) << 4) | ((imm) & 0xfff))
#define BX_LR           0xe12fff1eu

#define READ_ONCE(x)        __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define WRITE_ONCE(x, v)    __atomic_store_n(&(x), (v), __ATOMIC_RELAXED)

static uint32_t published;
static uint32_t finished[MAX_CPUS];
static uint32_t calls[MAX_CPUS];
static uint32_t stale_calls[MAX_CPUS];
static uint32_t stale_rounds[MAX_CPUS];
static uint32_t first_stale[MAX_CPUS];

#define STACK_SIZE 4096
static uint8_t stacks[MAX_CPUS][STACK_SIZE] __attribute__((aligned(16)));

static volatile uint32_t * const code_page = (volatile uint32_t *)CODE_BASE;

static uint32_t this_cpu(void)
{
    uint32_t mpidr;

    asm volatile("mrc p15, 0, %0, c0, c0, 5" : "=r" (mpidr));
    return mpidr & 0xff;
}

/* Make a store to code visible to instruction fetch on all CPUs */
static void sync_code(volatile void *addr)
{
    asm volatile("mcr p15, 0, %0, c7, c11, 1\n"    /* DCCMVAU */
                 "dsb ish\n"
                 "mcr p15, 0, %0, c7, c5, 1\n"     /* ICIMVAU */
                 "dsb ish\n"
                 "isb"
                 : : "r" (addr) : "memory");
}

static void map_code_section(void)
{
    uint32_t ttbr0, *ttb;

    asm volatile("mrc p15, 0, %0, c2, c0, 0" : "=r" (ttbr0));
    ttb = (uint32_t *)(ttbr0 & ~0x7fu);
    ttb[CODE_BASE >> 20] = CODE_BASE | SECTION_RWX;
    asm volatile("dsb ish\n"
                 "mcr p15, 0, %0, c8, c3, 0\n"     /* TLBIALLIS */
                 "dsb ish\n"
                 "isb"
                 : : "r" (0) : "memory");
}

static void __attribute__((used)) secondary_main(void)
{
    uint32_t (*fn)(void) = (uint32_t (*)(void))CODE_BASE;
    uint32_t cpu = this_cpu();
    uint32_t v, last_stale = 0;

    do {
        uint32_t r;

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
 * Entered by PSCI CPU_ON in SVC mode with the MMU off; r0 holds the
 * context ID, which is the top of this CPU's stack.  Use the same
 * vectors and translation table as CPU0 (mmu_setup is in boot.S and
 * leaves the code section added by CPU0 in place).
 */
asm(".text\n"
    ".type secondary_entry, %function\n"
    "secondary_entry:\n"
    "    ldr r1, =vector_table\n"
    "    mcr p15, 0, r1, c12, c0, 0\n"
    "    mov sp, r0\n"
    "    bl mmu_setup\n"
    "    bl secondary_main\n"
    "1:  wfi\n"
    "    b 1b\n"
    "    .ltorg\n");

static int32_t psci_cpu_on(uint32_t mpidr, uint32_t entry, uint32_t ctx)
{
    register uint32_t r0 asm("r0") = PSCI_CPU_ON;
    register uint32_t r1 asm("r1") = mpidr;
    register uint32_t r2 asm("r2") = entry;
    register uint32_t r3 asm("r3") = ctx;

    asm volatile(".arch_extension virt\n"
                 "hvc #0"
                 : "+r" (r0)
                 : "r" (r1), "r" (r2), "r" (r3)
                 : "memory");
    return r0;
}

int main(void)
{
    uint32_t ncpus = 1, readers, done, entry;
    uint32_t total_calls = 0, total_stale = 0, total_rounds = 0;

    map_code_section();
    code_page[0] = MOVW_R0(0);
    code_page[1] = BX_LR;
    sync_code(&code_page[0]);

    asm("movw %0, #:lower16:secondary_entry\n"
        "movt %0, #:upper16:secondary_entry" : "=r" (entry));

    for (uint32_t cpu = 1; cpu < MAX_CPUS; cpu++) {
        if (psci_cpu_on(cpu, entry,
                        (uint32_t)&stacks[cpu][STACK_SIZE]) != 0) {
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
        code_page[0] = MOVW_R0(n);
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
        ml_printf("cpu%d: %d calls, %d stale in %d rounds (first at %d)\n",
                  cpu, calls[cpu], stale_calls[cpu], stale_rounds[cpu],
                  first_stale[cpu]);
        total_calls += calls[cpu];
        total_stale += stale_calls[cpu];
        total_rounds += stale_rounds[cpu];
    }

    if (total_stale) {
        ml_printf("FAIL: %d of %d calls ran stale code (%d rounds)\n",
                  total_stale, total_calls, total_rounds);
        return 1;
    }
    ml_printf("PASS\n");
    return 0;
}
