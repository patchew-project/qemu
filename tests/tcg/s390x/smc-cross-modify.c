/*
 * Cross-modifying code: one CPU rewrites an instruction while other
 * CPUs keep executing it (https://gitlab.com/qemu-project/qemu/-/issues/4669).
 *
 * CPU 0 owns a page of code holding "lghi %r2, n; br %r14". For each
 * round it stores a new n and then publishes n. The other CPUs read the
 * published value v, serialize with BCR 15,0 and call the page. Once v
 * has been observed the modification has completed, so the call must
 * return at least v; a smaller value means a stale translation of the
 * old instruction ran.
 *
 * The other CPUs start in the stopped state; CPU 0 starts them one at
 * a time with SIGP RESTART using the restart new PSW in the (shared,
 * prefix 0) lowcore. DAT stays off. Expects -smp NCPUS.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdbool.h>
#include <minilib.h>

#define NCPUS           4
#define ROUNDS          20000   /* must fit in lghi's 16-bit immediate */
#define DELAY_LOOPS     1000    /* writer pause after each publish */
#define BOOT_TIMEOUT    100000000

#define SIGP_SENSE      1
#define SIGP_STOP       5
#define SIGP_RESTART    6
#define SIGP_STAT_STOPPED 0x40
#define LC_RESTART_NEW_PSW 0x1a0
#define PSW_MASK_64     0x0000000180000000ul   /* EA + BA, DAT off */

#define LGHI_R2(imm)    (0xa7290000u | ((imm) & 0xffff))
#define BR_R14          0x07fe

#define STACK_SIZE 4096
static uint8_t stacks[NCPUS][STACK_SIZE] __attribute__((aligned(8)));

/* Handed to each secondary CPU as it is restarted */
struct {
    uint64_t stack;
    uint64_t cpu;
} ap_boot;

/* A page of its own, outside any other code or data */
static uint16_t code_page[2048] __attribute__((aligned(4096))) = {
    LGHI_R2(0) >> 16, LGHI_R2(0) & 0xffff, BR_R14,
};
#define CODE_IMM        (&code_page[1])

static uint32_t online;
static uint32_t published;
static uint32_t finished[NCPUS];
static uint64_t calls[NCPUS];
static uint64_t stale_calls[NCPUS];
static uint32_t stale_rounds[NCPUS];
static uint32_t first_stale[NCPUS];

void ap_main(uint64_t cpu);

asm(".text\n"
    ".global ap_entry\n"
    "ap_entry:\n"
    "    larl %r1, ap_boot\n"
    "    lg %r15, 0(%r1)\n"
    "    lg %r2, 8(%r1)\n"
    "    aghi %r15, -160\n"
    "    brasl %r14, ap_main\n"
    "0:  j 0b\n");

extern char ap_entry[];

static int sigp_status(uint16_t cpu, unsigned long order, uint32_t *status)
{
    register unsigned long r1 asm("1") = 0;
    int cc;

    asm volatile("sigp %[r1], %[cpu], 0(%[order])\n"
                 "ipm %[cc]\n"
                 "srl %[cc], 28"
                 : [cc] "=d" (cc), [r1] "+d" (r1)
                 : [cpu] "d" (cpu), [order] "a" (order)
                 : "cc", "memory");
    *status = r1;
    return cc;
}

static int sigp(uint16_t cpu, unsigned long order)
{
    uint32_t status;

    return sigp_status(cpu, order, &status);
}

/*
 * QEMU only honours the success wait PSW if it is loaded by the last
 * running CPU, so stop the others before returning from main().
 */
static void stop_cpu(uint32_t cpu)
{
    uint32_t status;

    sigp(cpu, SIGP_STOP);
    while (sigp_status(cpu, SIGP_SENSE, &status) != 1 ||
           !(status & SIGP_STAT_STOPPED)) {
        /* wait */
    }
}

static void serialize(void)
{
    asm volatile("bcr 15, 0" : : : "memory");
}

void ap_main(uint64_t cpu)
{
    uint64_t (*fn)(void) = (uint64_t (*)(void))code_page;
    uint32_t v, last_stale = 0;

    __atomic_fetch_add(&online, 1, __ATOMIC_RELEASE);

    do {
        uint64_t r;

        v = __atomic_load_n(&published, __ATOMIC_ACQUIRE);
        serialize();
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

static bool start_cpu(uint32_t cpu)
{
    uint64_t *restart_psw;

    /* launder the lowcore address so the compiler doesn't see a NULL page */
    asm("lghi %0, %1" : "=d" (restart_psw) : "i" (LC_RESTART_NEW_PSW));
    restart_psw[0] = PSW_MASK_64;
    restart_psw[1] = (uint64_t)ap_entry;

    ap_boot.stack = (uint64_t)&stacks[cpu][STACK_SIZE];
    ap_boot.cpu = cpu;
    serialize();

    if (sigp(cpu, SIGP_RESTART) != 0) {
        return false;
    }
    for (uint32_t spin = 0;
         __atomic_load_n(&online, __ATOMIC_ACQUIRE) < cpu; spin++) {
        if (spin > BOOT_TIMEOUT) {
            return false;
        }
    }
    return true;
}

int main(void)
{
    uint32_t readers = NCPUS - 1, done, total_rounds = 0;
    uint64_t total_calls = 0, total_stale = 0;

    for (uint32_t cpu = 1; cpu < NCPUS; cpu++) {
        if (!start_cpu(cpu)) {
            ml_printf("FAIL: could not start CPU %d\n", cpu);
            return 1;
        }
    }
    ml_printf("%d CPUs, %d readers, %d rounds\n", NCPUS, readers, ROUNDS);

    for (uint32_t n = 1; n <= ROUNDS; n++) {
        __atomic_store_n(CODE_IMM, (uint16_t)n, __ATOMIC_RELAXED);
        serialize();
        __atomic_store_n(&published, n, __ATOMIC_RELEASE);
        for (uint32_t spin = 0; spin < DELAY_LOOPS; spin++) {
            asm volatile("" : : : "memory");
        }
    }

    do {
        done = 0;
        for (uint32_t cpu = 1; cpu < NCPUS; cpu++) {
            done += __atomic_load_n(&finished[cpu], __ATOMIC_ACQUIRE);
        }
    } while (done < readers);

    for (uint32_t cpu = 1; cpu < NCPUS; cpu++) {
        stop_cpu(cpu);
    }

    for (uint32_t cpu = 1; cpu < NCPUS; cpu++) {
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
