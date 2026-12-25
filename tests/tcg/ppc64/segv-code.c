/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Check the SIGSEGV reason for writes to protected and unmapped pages. */
#include <assert.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>

static sigjmp_buf resume;
static volatile sig_atomic_t code;

static void handle_segv(int sig, siginfo_t *info, void *context)
{
    code = info->si_code;
    siglongjmp(resume, 1);
}

/* The byte store must execute even though its value is never read. */
static void check_store(volatile char *addr, int expected)
{
    code = 0;
    if (sigsetjmp(resume, 1) == 0) {
        *addr = 1;
    }
    assert(code == expected);
}

int main(void)
{
    struct sigaction sa = {
        .sa_sigaction = handle_segv,
        .sa_flags = SA_SIGINFO,
    };
    char *page = mmap(NULL, 1, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    assert(page != MAP_FAILED);
    sigemptyset(&sa.sa_mask);
    assert(sigaction(SIGSEGV, &sa, NULL) == 0);
    check_store(page, 0);
    assert(mprotect(page, 1, PROT_READ) == 0);
    check_store(page, SEGV_ACCERR);
    assert(mprotect(page, 1, PROT_NONE) == 0);
    check_store(page, SEGV_ACCERR);
    assert(munmap(page, 1) == 0);
    check_store(page, SEGV_MAPERR);
    return 0;
}
