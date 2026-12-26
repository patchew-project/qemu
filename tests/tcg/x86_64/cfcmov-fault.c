/*
 * Test that CFCMOVcc keeps the flags when its memory access faults.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <assert.h>
#include <cpuid.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <ucontext.h>

#define CC_P 0x004
#define CC_ALL 0x8d5

static uint32_t *page;
static uint64_t saved_flags;
static int faults;

static void handler(int sig, siginfo_t *info, void *puc)
{
    ucontext_t *uc = puc;

    saved_flags = uc->uc_mcontext.gregs[REG_EFL] & CC_ALL;
    faults++;
    assert(mprotect(page, 4096, PROT_READ | PROT_WRITE) == 0);
}

static int have_apx(void)
{
    uint32_t a, b, c, d;

    if (!__get_cpuid(1, &a, &b, &c, &d) || !(c & bit_OSXSAVE)) {
        return 0;
    }
    asm("xgetbv" : "=a"(a), "=d"(d) : "c"(0));
    if (!(a & (1 << 19))) {
        return 0;
    }
    return __get_cpuid_count(7, 1, &a, &b, &c, &d) && (d & (1 << 21));
}

int main(void)
{
    struct sigaction sa = {
        .sa_sigaction = handler,
        .sa_flags = SA_SIGINFO,
    };
    uint64_t flags;
    uint32_t val;

    if (!have_apx()) {
        printf("SKIP: no APX\n");
        return 0;
    }
    assert(sigaction(SIGSEGV, &sa, NULL) == 0);
    page = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(page != MAP_FAILED);

    /* 7 + 3 > 0: cfcmovg (%rdi), %edx */
    page[0] = 0x1234;
    assert(mprotect(page, 4096, PROT_NONE) == 0);
    asm volatile("mov $7, %%ecx\n\t"
                 "add $3, %%ecx\n\t"
                 ".byte 0x62, 0xf4, 0x7c, 0x08, 0x4f, 0x17\n\t"
                 "pushfq\n\t"
                 "pop %0"
                 : "=r"(flags), "=d"(val) : "D"(page)
                 : "ecx", "cc", "memory");
    assert(faults == 1);
    assert(val == 0x1234);
    assert(saved_flags == CC_P);
    assert((flags & CC_ALL) == CC_P);

    /* 7 + 3 > 0: cfcmovg %edx, (%rdi) */
    assert(mprotect(page, 4096, PROT_NONE) == 0);
    asm volatile("mov $7, %%ecx\n\t"
                 "add $3, %%ecx\n\t"
                 ".byte 0x62, 0xf4, 0x7c, 0x0c, 0x4f, 0x17\n\t"
                 "pushfq\n\t"
                 "pop %0"
                 : "=r"(flags) : "D"(page), "d"(0x5678)
                 : "ecx", "cc", "memory");
    assert(faults == 2);
    assert(page[0] == 0x5678);
    assert(saved_flags == CC_P);
    assert((flags & CC_ALL) == CC_P);
    return 0;
}
