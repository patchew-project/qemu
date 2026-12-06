/* SPDX-License-Identifier: GPL-2.0-or-later */

#define _DEFAULT_SOURCE
#include <assert.h>
#include <unistd.h>

int main(void)
{
    enum { SIZE = 64 * 1024 };
    void *initial = sbrk(0);
    /* Keep heap accesses observable to the compiler. */
    volatile unsigned char *heap = initial;

    assert(initial != (void *)-1);
    assert(sbrk(SIZE) == initial);
    assert(sbrk(0) == (char *)initial + SIZE);

    for (unsigned int i = 0; i < SIZE; i++) {
        heap[i] = i;
    }
    for (unsigned int i = 0; i < SIZE; i++) {
        assert(heap[i] == (unsigned char)i);
    }

    assert(sbrk(-SIZE) == (char *)initial + SIZE);
    assert(sbrk(0) == initial);
    return 0;
}
