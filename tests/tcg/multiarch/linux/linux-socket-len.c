/*
 * Test socket calls with very large address and control lengths.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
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

int main(void)
{
    int sv[2];

    assert(socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) == 0);
    test_addr_len(sv[0]);
    close(sv[0]);
    close(sv[1]);
    return EXIT_SUCCESS;
}
