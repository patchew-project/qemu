/*
 * Test that a blocked SIGILL or SIGFPE sent with kill() stays pending.
 *
 * QEMU's helper threads do not block these signals, so the host may
 * deliver them to a thread that has no guest CPU.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void test_signal(int sig)
{
    struct timespec timeout = { .tv_sec = 5 };
    sigset_t set;
    int status;
    pid_t pid;

    /* Fork so that each round starts with fresh helper threads. */
    pid = fork();
    assert(pid != -1);
    if (pid == 0) {
        sigemptyset(&set);
        sigaddset(&set, sig);
        assert(sigprocmask(SIG_BLOCK, &set, NULL) == 0);
        assert(kill(getpid(), sig) == 0);
        _exit(sigtimedwait(&set, NULL, &timeout) == sig ? 0 : 1);
    }
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

int main(void)
{
    int i;

    for (i = 0; i < 10; i++) {
        test_signal(SIGILL);
        test_signal(SIGFPE);
    }
    return EXIT_SUCCESS;
}
