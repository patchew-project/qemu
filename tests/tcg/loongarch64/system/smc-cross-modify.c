/*
 * Cross-modifying code: one CPU rewrites an instruction while other
 * CPUs keep executing it (https://gitlab.com/qemu-project/qemu/-/issues/4669).
 *
 * CPU 0 owns a page of code holding "lu12i.w $a0, n; jirl $zero, $ra, 0".
 * For each round it stores a new n and publishes n with a store-release.
 * The other CPUs load-acquire the published value v, execute IBAR and
 * call the page. Once v has been observed the modification has
 * completed, so the call must return at least v; a smaller value means
 * a stale translation of the old instruction ran.
 *
 * The other CPUs wait in QEMU's secondary boot code for an IPI and then
 * jump to the address in their mailbox 0; CPU 0 starts them one at a
 * time. _exit() cannot report a status on this machine, so the test
 * relies on the "FAIL" output being caught. Expects -smp NCPUS.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdbool.h>
#include <minilib.h>

#define NCPUS           4
#define ROUNDS          20000   /* must fit in lu12i.w's 20-bit immediate */
#define DELAY_LOOPS     1000    /* writer pause after each publish */
#define BOOT_TIMEOUT    100000000
#define RESEND_INTERVAL 100000

/* IOCSR IPI registers, as used by Linux's csr_mail_send() */
#define IOCSR_IPI_SEND          0x1040
#define IOCSR_MBUF_SEND         0x1048
#define IOCSR_SEND_BLOCKING     (1ul << 31)
#define IOCSR_SEND_CPU_SHIFT    16
#define IOCSR_MBUF_SEND_BOX_SHIFT 2

#define LU12I_A0(imm)   (0x14000000u | ((uint32_t)(imm) << 5) | 4)
#define RET             0x4c000020u     /* jirl $zero, $ra, 0 */

#define STACK_SIZE 4096
static uint8_t stacks[NCPUS][STACK_SIZE] __attribute__((aligned(16)));

/* Handed to each secondary CPU as it is started */
struct {
    uint64_t stack;
    uint64_t cpu;
} ap_boot;

/* A page of its own, outside any other code or data */
static uint32_t code_page[1024] __attribute__((aligned(4096))) = {
    LU12I_A0(0), RET,
};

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
    "    la.local $t0, ap_boot\n"
    "    ld.d $sp, $t0, 0\n"
    "    ld.d $a0, $t0, 8\n"
    "    bl ap_main\n"
    "1:  idle 0\n"
    "    b 1b\n");

extern char ap_entry[];

static void iocsr_write64(uint64_t val, uint32_t reg)
{
    asm volatile("iocsrwr.d %0, %1" : : "r" (val), "r" (reg) : "memory");
}

static void iocsr_write32(uint32_t val, uint32_t reg)
{
    asm volatile("iocsrwr.w %0, %1" : : "r" (val), "r" (reg) : "memory");
}

static void mail_send(uint64_t data, uint32_t cpu, uint32_t mailbox)
{
    uint64_t val = IOCSR_SEND_BLOCKING | (cpu << IOCSR_SEND_CPU_SHIFT);

    /* high word first: the boot code polls the low word */
    iocsr_write64(val | (((mailbox << 1) + 1) << IOCSR_MBUF_SEND_BOX_SHIFT) |
                  (data & 0xffffffff00000000ul), IOCSR_MBUF_SEND);
    iocsr_write64(val | ((mailbox << 1) << IOCSR_MBUF_SEND_BOX_SHIFT) |
                  (data << 32), IOCSR_MBUF_SEND);
}

void ap_main(uint64_t cpu)
{
    uint64_t (*fn)(void) = (uint64_t (*)(void))code_page;
    uint32_t v, last_stale = 0;

    __atomic_fetch_add(&online, 1, __ATOMIC_RELEASE);

    do {
        uint64_t r;

        v = __atomic_load_n(&published, __ATOMIC_ACQUIRE);
        asm volatile("ibar 0" : : : "memory");
        r = fn() >> 12;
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
    ap_boot.stack = (uint64_t)&stacks[cpu][STACK_SIZE];
    ap_boot.cpu = cpu;
    asm volatile("dbar 0" : : : "memory");

    /*
     * The secondary boot code clears its mailbox when it starts, which
     * may be after our first message, so keep resending until it is up.
     */
    for (uint32_t spin = 0;
         __atomic_load_n(&online, __ATOMIC_ACQUIRE) < cpu; spin++) {
        if (spin % RESEND_INTERVAL == 0) {
            mail_send((uint64_t)ap_entry, cpu, 0);
            iocsr_write32(IOCSR_SEND_BLOCKING | (cpu << IOCSR_SEND_CPU_SHIFT),
                          IOCSR_IPI_SEND);
        }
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
        __atomic_store_n(&code_page[0], LU12I_A0(n), __ATOMIC_RELAXED);
        asm volatile("ibar 0" : : : "memory");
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
