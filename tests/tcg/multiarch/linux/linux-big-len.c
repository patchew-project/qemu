/*
 * Test syscalls that take a buffer length from the guest with very
 * large lengths.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <sched.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#define BIG_LEN (16 * 1024 * 1024)

static void test_sockaddr_len(void *buf)
{
    socklen_t len;
    char c;
    int sv[2];

    assert(socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) == 0);
    len = BIG_LEN;
    assert(getsockname(sv[0], buf, &len) == 0);
    len = BIG_LEN;
    assert(getpeername(sv[0], buf, &len) == 0);
    len = BIG_LEN;
    assert(recvfrom(sv[0], &c, 1, MSG_DONTWAIT, buf, &len) == -1);
    assert(errno == EAGAIN);
    close(sv[0]);
    close(sv[1]);
}

static void test_affinity_len(void *buf)
{
    /* The kernel only uses the bytes that a CPU mask needs. */
    assert(sched_getaffinity(0, BIG_LEN, buf) == 0);
    assert(sched_setaffinity(0, BIG_LEN, buf) == 0);
}

int main(void)
{
    void *buf;

    buf = mmap(NULL, BIG_LEN, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(buf != MAP_FAILED);
    test_sockaddr_len(buf);
    test_affinity_len(buf);
    return EXIT_SUCCESS;
}
