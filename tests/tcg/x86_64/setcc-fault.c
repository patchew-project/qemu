/*
 * Test that SETcc and PUSHF keep the flags when their store faults.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>
#include <ucontext.h>

#define CC_C 0x001
#define CC_P 0x004
#define CC_A 0x010
#define CC_Z 0x040
#define CC_S 0x080
#define CC_O 0x800
#define CC_ALL (CC_C | CC_P | CC_A | CC_Z | CC_S | CC_O)

static uint8_t *page;
static uint64_t saved_flags;
static int faults;

static void handler(int sig, siginfo_t *info, void *puc)
{
    ucontext_t *uc = puc;

    saved_flags = uc->uc_mcontext.gregs[REG_EFL] & CC_ALL;
    faults++;
    assert(mprotect(page, 4096, PROT_READ | PROT_WRITE) == 0);
}

static void protect(void)
{
    assert(mprotect(page, 4096, PROT_NONE) == 0);
    faults = 0;
}

int main(void)
{
    static uint8_t stack[65536] __attribute__((aligned(16)));
    stack_t ss = { .ss_sp = stack, .ss_size = sizeof(stack) };
    struct sigaction sa = {
        .sa_sigaction = handler,
        .sa_flags = SA_SIGINFO | SA_ONSTACK,
    };
    uint64_t flags;

    assert(sigaltstack(&ss, NULL) == 0);
    assert(sigaction(SIGSEGV, &sa, NULL) == 0);
    page = mmap(NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(page != MAP_FAILED);

    /* 7 + 3 > 0 */
    protect();
    asm volatile("mov $7, %%ecx\n\t"
                 "add $3, %%ecx\n\t"
                 "setg (%1)\n\t"
                 "pushfq\n\t"
                 "pop %0"
                 : "=r"(flags) : "r"(page) : "ecx", "cc", "memory");
    assert(faults == 1);
    assert(page[0] == 1);
    assert(saved_flags == CC_P);
    assert((flags & CC_ALL) == CC_P);

    /* 1 - 2 borrows */
    protect();
    asm volatile("mov $1, %%ecx\n\t"
                 "sub $2, %%ecx\n\t"
                 "setp (%1)\n\t"
                 "pushfq\n\t"
                 "pop %0"
                 : "=r"(flags) : "r"(page) : "ecx", "cc", "memory");
    assert(faults == 1);
    assert(page[0] == 1);
    assert(saved_flags == (CC_C | CC_P | CC_A | CC_S));
    assert((flags & CC_ALL) == (CC_C | CC_P | CC_A | CC_S));

    /* PUSHF, with the stack in the page */
    protect();
    asm volatile("mov %%rsp, %%rdx\n\t"
                 "mov $5, %%ecx\n\t"
                 "lea 64(%1), %%rsp\n\t"
                 "neg %%ecx\n\t"
                 "pushfq\n\t"
                 "pop %0\n\t"
                 "mov %%rdx, %%rsp"
                 : "=&r"(flags) : "r"(page) : "ecx", "rdx", "cc", "memory");
    assert(faults == 1);
    assert(saved_flags == (CC_C | CC_A | CC_S));
    assert((flags & CC_ALL) == (CC_C | CC_A | CC_S));
    return 0;
}
