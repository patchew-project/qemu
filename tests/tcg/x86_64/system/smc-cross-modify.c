/*
 * Cross-modifying code: one CPU rewrites an instruction while other
 * CPUs keep executing it (https://gitlab.com/qemu-project/qemu/-/issues/4669).
 *
 * The BSP owns a page of code holding "mov $n, %eax; ret". For each
 * round it stores a new n and then publishes n. Following the
 * cross-modifying code protocol in the Intel SDM (vol 3, 9.1.3), the
 * APs read the published value v, execute a serializing CPUID and call
 * the page. Once v has been observed the modification has completed,
 * so the call must return at least v; a smaller value means a stale
 * translation of the old instruction ran.
 *
 * The APs are started with INIT/SIPI through a real-mode trampoline
 * copied below 1MB, then switch to long mode using the BSP's page
 * tables. Expects -smp NCPUS.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include <stdbool.h>
#include <minilib.h>

#define NCPUS           4
#define ROUNDS          20000
#define DELAY_LOOPS     1000    /* writer pause after each publish */
#define BOOT_TIMEOUT    100000000

#define TRAMPOLINE      0x8000  /* SIPI vector 0x08 */
#define LAPIC_BASE      0xfee00000ul
#define LAPIC_SVR       0x0f0
#define LAPIC_ICR_LO    0x300
#define LAPIC_ICR_HI    0x310
#define ICR_ALL_BUT_SELF (3 << 18)
#define ICR_INIT        (5 << 8)
#define ICR_STARTUP     (6 << 8)
#define ICR_ASSERT      (1 << 14)
#define ICR_BUSY        (1 << 12)

#define STACK_SIZE 4096
uint8_t ap_stacks[NCPUS][STACK_SIZE] __attribute__((aligned(16)));
uint64_t ap_cr3;

/*
 * A page of its own, outside any other code or data. The immediate of
 * "mov $n, %eax" (b8 imm32) is placed at offset 4 so the writer can
 * update it with one aligned 32-bit store; execution starts at offset 3.
 */
uint8_t code_page[4096] __attribute__((aligned(4096), section(".data"))) = {
    [3] = 0xb8, [4 ... 7] = 0, [8] = 0xc3,
};
#define CODE_ENTRY      (&code_page[3])
#define CODE_IMM        ((uint32_t *)&code_page[4])

static uint32_t online;
static uint32_t published;
static uint32_t finished[NCPUS];
static uint64_t calls[NCPUS];
static uint64_t stale_calls[NCPUS];
static uint32_t stale_rounds[NCPUS];
static uint32_t first_stale[NCPUS];

void ap_main(uint32_t cpu);

/*
 * AP start-up. ap_tramp..ap_tramp_end is copied to TRAMPOLINE and runs
 * in real mode; ap_gdtr is inside it so it can be addressed with DS=0.
 * The GDT itself can live anywhere in the first 4GB.
 */
asm(".section .text\n"
    ".code16\n"
    ".global ap_tramp, ap_tramp_end\n"
    "ap_tramp:\n"
    "    cli\n"
    "    xorw %ax, %ax\n"
    "    movw %ax, %ds\n"
    "    lgdtl " "(ap_gdtr - ap_tramp + 0x8000)\n"
    "    movl %cr0, %eax\n"
    "    orl $1, %eax\n"
    "    movl %eax, %cr0\n"
    "    ljmpl $0x08, $ap_start32\n"
    "    .balign 8\n"
    "ap_gdtr:\n"
    "    .short ap_gdt_end - ap_gdt - 1\n"
    "    .long ap_gdt\n"
    "ap_tramp_end:\n"
    ".code32\n"
    "ap_start32:\n"
    "    movl $0x10, %eax\n"
    "    movl %eax, %ds\n"
    "    movl %eax, %es\n"
    "    movl %eax, %ss\n"
    "    movl %cr4, %eax\n"
    "    btsl $5, %eax\n"                  /* PAE */
    "    movl %eax, %cr4\n"
    "    movl $0xc0000080, %ecx\n"          /* EFER */
    "    rdmsr\n"
    "    btsl $8, %eax\n"                  /* LME */
    "    wrmsr\n"
    "    movl ap_cr3, %eax\n"
    "    movl %eax, %cr3\n"
    "    movl %cr0, %eax\n"
    "    btsl $31, %eax\n"                 /* PG */
    "    movl %eax, %cr0\n"
    "    ljmp $0x18, $ap_start64\n"
    ".code64\n"
    "ap_start64:\n"
    "    movl $1, %eax\n"
    "    cpuid\n"
    "    shrl $24, %ebx\n"                 /* initial APIC ID */
    "    movl %ebx, %edi\n"
    "    leaq 1(%rbx), %rax\n"
    "    shlq $12, %rax\n"
    "    leaq ap_stacks(%rax), %rsp\n"
    "    call ap_main\n"
    "1:  cli\n"
    "    hlt\n"
    "    jmp 1b\n"
    ".section .data\n"
    ".balign 16\n"
    "ap_gdt:\n"
    "    .quad 0\n"
    "    .quad 0x00cf9b000000ffff\n"        /* 0x08: 32-bit code */
    "    .quad 0x00cf93000000ffff\n"        /* 0x10: data */
    "    .quad 0x00af9b000000ffff\n"        /* 0x18: 64-bit code */
    "ap_gdt_end:\n"
    ".section .text\n");

extern uint8_t ap_tramp[], ap_tramp_end[];

static void lapic_write(uint32_t reg, uint32_t val)
{
    *(volatile uint32_t *)(LAPIC_BASE + reg) = val;
}

static uint32_t lapic_read(uint32_t reg)
{
    return *(volatile uint32_t *)(LAPIC_BASE + reg);
}

static void send_ipi(uint32_t lo)
{
    lapic_write(LAPIC_ICR_HI, 0);
    lapic_write(LAPIC_ICR_LO, lo);
    while (lapic_read(LAPIC_ICR_LO) & ICR_BUSY) {
        asm volatile("pause");
    }
}

static void serialize(void)
{
    uint32_t a = 0, b, c = 0, d;

    asm volatile("cpuid" : "+a" (a), "=b" (b), "+c" (c), "=d" (d)
                 : : "memory");
}

static void start_aps(void)
{
    uint8_t *dst = (uint8_t *)TRAMPOLINE;

    for (uint8_t *src = ap_tramp; src < ap_tramp_end; src++) {
        *dst++ = *src;
    }
    asm volatile("mov %%cr3, %0" : "=r" (ap_cr3));

    lapic_write(LAPIC_SVR, lapic_read(LAPIC_SVR) | 0x100);
    send_ipi(ICR_ALL_BUT_SELF | ICR_INIT | ICR_ASSERT);
    for (int i = 0; i < 2; i++) {
        send_ipi(ICR_ALL_BUT_SELF | ICR_STARTUP | (TRAMPOLINE >> 12));
    }
}

void ap_main(uint32_t cpu)
{
    uint32_t (*fn)(void) = (uint32_t (*)(void))CODE_ENTRY;
    uint32_t v, last_stale = 0;

    __atomic_fetch_add(&online, 1, __ATOMIC_RELEASE);

    do {
        uint32_t r;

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

int main(void)
{
    uint32_t readers = NCPUS - 1, done, total_rounds = 0;
    uint64_t total_calls = 0, total_stale = 0;

    start_aps();
    for (uint32_t spin = 0;
         __atomic_load_n(&online, __ATOMIC_ACQUIRE) < readers; spin++) {
        if (spin > BOOT_TIMEOUT) {
            ml_printf("FAIL: only %d of %d CPUs came up\n",
                      __atomic_load_n(&online, __ATOMIC_ACQUIRE) + 1, NCPUS);
            return 1;
        }
    }
    ml_printf("%d CPUs, %d readers, %d rounds\n", NCPUS, readers, ROUNDS);

    for (uint32_t n = 1; n <= ROUNDS; n++) {
        __atomic_store_n(CODE_IMM, n, __ATOMIC_RELAXED);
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
