/*
 * Test socket calls with very large address and control lengths.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define BIG_LEN 0x7fffffff

static void test_addr_len(int fd)
{
    struct sockaddr_un addr;

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    assert(bind(fd, (struct sockaddr *)&addr, BIG_LEN) == -1);
    assert(errno == EINVAL);
    assert(connect(fd, (struct sockaddr *)&addr, BIG_LEN) == -1);
    assert(errno == EINVAL);
    assert(sendto(fd, "x", 1, MSG_DONTWAIT,
                  (struct sockaddr *)&addr, BIG_LEN) == -1);
    assert(errno == EINVAL);
}

static void test_msg_namelen(int fd)
{
    struct sockaddr_un addr;
    struct iovec iov = { .iov_base = "x", .iov_len = 1 };
    struct msghdr msg = {
        .msg_name = &addr,
        .msg_namelen = BIG_LEN,
        .msg_iov = &iov,
        .msg_iovlen = 1,
    };

    /*
     * The kernel cuts the length down to a sockaddr_storage, which is
     * still too long for a sockaddr_un.
     */
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    assert(sendmsg(fd, &msg, MSG_DONTWAIT) == -1);
    assert(errno == EINVAL);
}

static void test_msg_controllen(int fd)
{
    char buf[1];
    struct iovec iov = { .iov_base = buf, .iov_len = sizeof(buf) };
    struct msghdr msg = {
        .msg_iov = &iov,
        .msg_iovlen = 1,
        .msg_control = buf,
        .msg_controllen = 0x1000000,
    };
    struct mmsghdr mmsg[2] = { { .msg_hdr = msg }, { .msg_hdr = msg } };

    /* Nothing is queued, and the kernel does not copy the control. */
    assert(recvmsg(fd, &msg, MSG_DONTWAIT) == -1);
    assert(errno == EAGAIN);
    assert(recvmmsg(fd, mmsg, 2, MSG_DONTWAIT, NULL) == -1);
    assert(errno == EAGAIN);
}

int main(void)
{
    int sv[2];

    assert(socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) == 0);
    test_addr_len(sv[0]);
    test_msg_namelen(sv[0]);
    test_msg_controllen(sv[0]);
    close(sv[0]);
    close(sv[1]);
    return EXIT_SUCCESS;
}
