/*
 * Memory tagging, SVE and LDAPUR/STLUR accesses.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <setjmp.h>
#include <stdbool.h>
#include "mte.h"

static sigjmp_buf env;

static void handler(int sig, siginfo_t *info, void *uc)
{
    assert(info->si_code == SEGV_MTESERR);
    siglongjmp(env, 1);
}

/* Run INSN with the address P in x9, and check if there is a tag fault. */
#define TEST(p, fault, insn)                                            \
    do {                                                                \
        if (sigsetjmp(env, 1) == 0) {                                   \
            asm volatile(".arch_extension sve\n\t"                      \
                         "mov x9, %0\n\t" insn                          \
                         : : "r"(p) : "x0", "x9", "v0", "p0", "p1",     \
                         "memory");                                     \
            assert(!fault);                                             \
        } else {                                                        \
            assert(fault);                                              \
        }                                                               \
    } while (0)

int main(void)
{
    struct sigaction sa = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO };
    char *mem, *p1, *p2;

    enable_mte(PR_MTE_TCF_SYNC);
    mem = alloc_mte_mem(32);

    /* Bytes 0 to 15 have tag 1, and bytes 16 to 31 have tag 2. */
    p1 = mem + (1ul << 56);
    p2 = mem + (2ul << 56);
    asm("stg %0, [%0]" : : "r"(p1));
    asm("stg %0, [%0]" : : "r"(p2 + 16));

    sigaction(SIGSEGV, &sa, NULL);

    /* Bytes 0 to 15. Every CPU with SVE can load 16 bytes at once. */
    TEST(p1, false, "ptrue p0.b, vl16\n\t" "ld1b {z0.b}, p0/z, [x9]");
    TEST(p2, true, "ptrue p0.b, vl16\n\t" "ld1b {z0.b}, p0/z, [x9]");
    TEST(p2, true, "ptrue p0.b, vl16\n\t" "st1b {z0.b}, p0, [x9]");

    /* Bytes 8 to 23: tag 1 is right only for the first half. */
    TEST(p1 + 8, true, "ptrue p0.b, vl16\n\t" "ld1b {z0.b}, p0/z, [x9]");
    TEST(p1 + 8, true, "ptrue p0.b, vl16\n\t" "st1b {z0.b}, p0, [x9]");

    /* Bytes 16 to 23, with the address of byte 8. Its tag does not matter. */
    TEST(p2 + 8, false, "ptrue p0.b, vl16\n\t" "ptrue p1.b, vl8\n\t"
         "bic p0.b, p0/z, p0.b, p1.b\n\t" "ld1b {z0.b}, p0/z, [x9]");

    TEST(p1, false, "ldapur x0, [x9, #8]");
    TEST(p2, true, "ldapur x0, [x9, #8]");
    TEST(p1, false, "stlur x0, [x9, #8]");
    TEST(p2, true, "stlur x0, [x9, #8]");

    return 0;
}
