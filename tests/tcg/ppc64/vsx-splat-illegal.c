/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Test that xxspltw and xxspltib raise SIGILL on a CPU without VSX.
 * Do not use libc, because it may need a newer CPU.
 */
#include <asm/unistd.h>
#include <linux/signal.h>

static void syscall4(long nr, long a, long b, long c, long d)
{
    register long r0 asm("r0") = nr;
    register long r3 asm("r3") = a;
    register long r4 asm("r4") = b;
    register long r5 asm("r5") = c;
    register long r6 asm("r6") = d;

    asm volatile("sc" : "+r"(r0), "+r"(r3), "+r"(r4), "+r"(r5), "+r"(r6)
                 : : "r7", "r8", "r9", "r10", "r11", "r12", "cr0", "ctr",
                 "memory");
}

static void handler(int sig)
{
    static int count;

    if (++count == 2) {
        syscall4(__NR_exit, 0, 0, 0, 0);
    }
    asm volatile(".long 0xf00002d0");   /* xxspltib 0,0 */
    syscall4(__NR_exit, 1, 0, 0, 0);
}

void _start(void)
{
    struct sigaction sa = { .sa_handler = handler, .sa_flags = SA_NODEFER };

    syscall4(__NR_rt_sigaction, SIGILL, (long)&sa, 0, sizeof(sa.sa_mask));
    asm volatile(".long 0xf0000290");   /* xxspltw 0,0,0 */
    syscall4(__NR_exit, 1, 0, 0, 0);
}
