/*
 * Test that LDRD and MRRC with PC as a destination do not abort QEMU.
 * Both are UNPREDICTABLE, so the test accepts any signal.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <signal.h>
#include <string.h>

static sigjmp_buf env;

static void handler(int sig)
{
    siglongjmp(env, 1);
}

int main(void)
{
    static long long data;
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handler;
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);

    if (!sigsetjmp(env, 1)) {
        asm volatile("mov r0, %0\n\t"
                     ".inst 0xe080e0df"     /* ldrd lr, pc, [r0], pc */
                     : : "r"(&data) : "r0", "lr", "memory");
    }
    if (!sigsetjmp(env, 1)) {
        asm volatile(".inst 0xec5f1f09"     /* mrrc p15, 0, r1, pc, c9 */
                     : : : "r1", "memory");
    }
    return 0;
}
