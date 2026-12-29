/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Check the siginfo delivered for LoongArch bounds check exceptions. */
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>

static sigjmp_buf resume;

static void handler(int sig, siginfo_t *info, void *context)
{
    if (sig != SIGSEGV || info->si_code != SEGV_BNDERR ||
        (uintptr_t)info->si_addr != 8) {
        _Exit(1);
    }
    siglongjmp(resume, 1);
}

int main(void)
{
    struct sigaction sa = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO };

    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSEGV, &sa, NULL) || sigaction(SIGSYS, &sa, NULL)) {
        return 1;
    }

    if (sigsetjmp(resume, 1) == 0) {
        asm volatile("asrtle.d %0, %1" : : "r"(8L), "r"(0L));
        return 1;
    }
    if (sigsetjmp(resume, 1) == 0) {
        asm volatile("asrtgt.d %0, %1" : : "r"(8L), "r"(16L));
        return 1;
    }
    if (sigsetjmp(resume, 1) == 0) {
        asm volatile("ldgt.d $zero, %0, %1" : : "r"(8L), "r"(16L));
        return 1;
    }
    if (sigsetjmp(resume, 1) == 0) {
        asm volatile("ldle.d $zero, %0, %1" : : "r"(8L), "r"(0L));
        return 1;
    }
    return 0;
}
