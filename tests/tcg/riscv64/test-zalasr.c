/*
 * Test release ordering of Zalasr loads (RVWMO rule 6).
 *
 * Store buffering (W->R): each thread stores 1 to one location and
 * reads the other with lw.aqrl. Both loads cannot read zero.
 *
 * Message passing (R->R): the writer orders its stores to x and y
 * with fence w,w. If the reader sees y = 1, its subsequent lw.aqrl
 * must see x = 1.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <assert.h>
#include <stdint.h>
#include <pthread.h>
#include <sched.h>

#define ROUNDS 100000

static _Alignas(128) uint32_t x;
static _Alignas(128) uint32_t y;

static struct {
    _Alignas(128) unsigned int seq;
    uint32_t value;
} peer[2];

static unsigned int sb_failures, mp_failures;

static void sync_peer(unsigned int thread_id, unsigned int seq)
{
    unsigned int spins = 0;

    __atomic_store_n(&peer[thread_id].seq, seq, __ATOMIC_RELEASE);
    while (__atomic_load_n(&peer[1 - thread_id].seq, __ATOMIC_ACQUIRE) < seq) {
        /* Let the peer run if both threads share a CPU. */
        if (++spins == 256) {
            sched_yield();
            spins = 0;
        }
    }
}

/*
 * Delay the first access without changing its address. Keep the
 * address of the following lw.aqrl independent of the multiplies.
 */
static const volatile uintptr_t factor = 1;
#define DELAY_ADDR ".rept 8\n\t"                    \
                   "mul %[addr], %[addr], %[k]\n\t" \
                   ".endr\n\t"

static uint32_t sb_access(const uint32_t *src, uint32_t *dst)
{
    uint32_t value;

    /* Encode lw.aqrl %[value], (%[src]) for assemblers without Zalasr. */
    asm volatile(DELAY_ADDR
                 "sw %[one], 0(%[addr])\n\t"
                 ".insn r 0x2f, 2, 0x1b, %[value], %[src], x0"
                 : [addr] "+&r" (dst), [value] "=r" (value)
                 : [k] "r" (factor), [one] "r" (1), [src] "r" (src)
                 : "memory");
    return value;
}

static void mp_read(void)
{
    uint32_t *addr = &y;
    uint32_t r0, r1;

    /* The release annotation on lw.aqrl must order the two loads. */
    asm volatile(DELAY_ADDR
                 "lw %[r0], 0(%[addr])\n\t"
                 ".insn r 0x2f, 2, 0x1b, %[r1], %[x], x0"
                 : [addr] "+&r" (addr), [r0] "=&r" (r0), [r1] "=r" (r1)
                 : [k] "r" (factor), [x] "r" (&x)
                 : "memory");

    if (r0 == 1 && r1 == 0) {
        mp_failures++;
    }
}

static void mp_write(void)
{
    asm volatile("sw %[one], 0(%[x])\n\t"
                 "fence w, w\n\t"
                 "sw %[one], 0(%[y])\n\t"
                 :
                 : [one] "r" (1), [x] "r" (&x), [y] "r" (&y)
                 : "memory");
}

static void *worker(void *arg)
{
    unsigned int id = (uintptr_t)arg;
    unsigned int seq = 0;
    uint32_t *src = id ? &x : &y;
    uint32_t *dst = id ? &y : &x;

    for (int round = 0; round < ROUNDS; ++round) {
        *src = 0;
        sync_peer(id, ++seq);

        peer[id].value = sb_access(src, dst);

        sync_peer(id, ++seq);

        if (!id && peer[0].value == 0 && peer[1].value == 0) {
            sb_failures++;
        }
    }

    for (int round = 0; round < ROUNDS; ++round) {
        *src = 0;
        sync_peer(id, ++seq);
        if (id) {
            mp_read();
        } else {
            mp_write();
        }
        sync_peer(id, ++seq);
    }
    return NULL;
}

int main(void)
{
    pthread_t thread;
    int ret;

    ret = pthread_create(&thread, NULL, worker, (void *)1);
    assert(ret == 0);
    worker(NULL);
    ret = pthread_join(thread, NULL);
    assert(ret == 0);

    if (sb_failures) {
        fprintf(stderr, "Zalasr SB: r1=0, r2=0 in %u of %d samples\n",
                sb_failures, ROUNDS);
    }
    if (mp_failures) {
        fprintf(stderr, "Zalasr MP: y=1, x=0 in %u of %d samples\n",
                mp_failures, ROUNDS);
    }
    return sb_failures || mp_failures;
}
