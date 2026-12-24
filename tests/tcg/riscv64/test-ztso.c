/*
 * Ztso ordering with floating-point or vector memory accesses.
 * Ztso provides default memory ordering of R->R, R->W and W->W.
 * Message passing (MP) exercises W->W and R->R.
 * Load buffering (LB) exercises R->W.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <assert.h>
#include <stdint.h>
#include <pthread.h>
#include <sched.h>

#if defined(TEST_FP) == defined(TEST_VECTOR)
#error "Define exactly one of TEST_FP or TEST_VECTOR"
#endif

#define ROUNDS 200000

/*
 * Keep the locations on separate cache lines. Whole-register accesses
 * transfer 16 bytes at VLEN=128, but only the first word is observed.
 */
static _Alignas(128) uint32_t data[4];
static _Alignas(128) uint32_t flag[4];

/* Two peers are cache line aligned. */
static struct {
    _Alignas(128) unsigned int seq;
    uint32_t value;
} peer[2];

static unsigned int mp_failures, lb_failures;

/*
 * Two threads wait for each other before starting a test and before
 * reset flag & data.
 *
 * thread_id: current thread id.
 * seq: current thread token, which another thread is waiting for.
 */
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
 * Delay the first memory access without changing its address.
 * This increases the likelihood of observing a memory ordering
 * violation if the required ordering is not enforced.
 */
static const volatile uintptr_t factor = 1;
#define DELAY_ADDR ".rept 8\n\t"                    \
                   "mul %[addr], %[addr], %[k]\n\t" \
                   ".endr\n\t"

static void mp_write(void)
{
    uint32_t *addr = data;

#ifdef TEST_VECTOR
    asm volatile("vsetivli zero, 4, e32, m1, ta, ma\n\t"
                 "vmv.v.i v8, 1\n\t"
                 DELAY_ADDR
                 "sw %[one], 0(%[addr])\n\t"
                 "vs1r.v v8, (%[flag])"
                 : [addr] "+&r" (addr)
                 : [k] "r" (factor), [one] "r" (1), [flag] "r" (flag)
                 : "v8", "memory");
#elif defined(TEST_FP)
    asm volatile("fmv.w.x ft0, %[one]\n\t"
                 DELAY_ADDR
                 "sw %[one], 0(%[addr])\n\t"
                 "fsw ft0, 0(%[flag])"
                 : [addr] "+&r" (addr)
                 : [k] "r" (factor), [one] "r" (1), [flag] "r" (flag)
                 : "ft0", "memory");
#endif
}

static void mp_read(void)
{
    uint32_t *addr = flag;
    uint32_t seen_flag, seen_data;

#ifdef TEST_VECTOR
    asm volatile("vsetivli zero, 4, e32, m1, ta, ma\n\t"
                 DELAY_ADDR
                 "vl1re32.v v8, (%[addr])\n\t"
                 "lw %[data], 0(%[data_addr])\n\t"
                 "vmv.x.s %[flag], v8"
                 : [addr] "+&r" (addr), [flag] "=r" (seen_flag),
                   [data] "=r" (seen_data)
                 : [k] "r" (factor), [data_addr] "r" (data)
                 : "v8", "memory");
#elif defined(TEST_FP)
    asm volatile(DELAY_ADDR
                 "flw ft0, 0(%[addr])\n\t"
                 "lw %[data], 0(%[data_addr])\n\t"
                 "fmv.x.w %[flag], ft0"
                 : [addr] "+&r" (addr), [flag] "=r" (seen_flag),
                   [data] "=r" (seen_data)
                 : [k] "r" (factor), [data_addr] "r" (data)
                 : "ft0", "memory");
#endif

    if (seen_flag == 1 && seen_data == 0) {
        mp_failures++;
    }
}

/*
 * LB: each thread reads one location and writes 1 to the other.
 */
static uint32_t lb_access(const uint32_t *src, uint32_t *dst)
{
    uint32_t value;

#ifdef TEST_VECTOR
    asm volatile("vsetivli zero, 4, e32, m1, ta, ma\n\t"
                 "vmv.v.i v9, 1\n\t"
                 DELAY_ADDR
                 "vl1re32.v v8, (%[addr])\n\t"
                 "vs1r.v v9, (%[dst])\n\t"
                 "vmv.x.s %[value], v8"
                 : [addr] "+&r" (src), [value] "=r" (value)
                 : [k] "r" (factor), [dst] "r" (dst)
                 : "v8", "v9", "memory");
#elif defined(TEST_FP)
    asm volatile("fmv.w.x ft1, %[one]\n\t"
                 DELAY_ADDR
                 "flw ft0, 0(%[addr])\n\t"
                 "fsw ft1, 0(%[dst])\n\t"
                 "fmv.x.w %[value], ft0"
                 : [addr] "+&r" (src), [value] "=r" (value)
                 : [k] "r" (factor), [dst] "r" (dst), [one] "r" (1)
                 : "ft0", "ft1", "memory");
#endif
    return value;
}

static void *worker(void *arg)
{
    unsigned int id = (uintptr_t)arg;
    unsigned int seq = 0;
    uint32_t *src = id ? flag : data;
    uint32_t *dst = id ? data : flag;

    for (int round = 0; round < ROUNDS; round++) {
        /* Let the reader own the data line and the writer own the flag. */
        *dst = 0;
        sync_peer(id, ++seq);
        if (id) {
            mp_read();
        } else {
            mp_write();
        }
        sync_peer(id, ++seq);
    }

    for (int round = 0; round < ROUNDS; round++) {
        *dst = 0;
        sync_peer(id, ++seq);
        peer[id].value = lb_access(src, dst);
        sync_peer(id, ++seq);

        /* Under Ztso at least one load must see the initial zero. */
        if (!id && peer[0].value == 1 && peer[1].value == 1) {
            lb_failures++;
        }
    }
    return NULL;
}

int main(void)
{
    pthread_t thread;
    int ret;

#ifdef TEST_VECTOR
    uintptr_t vlenb;

    asm volatile("csrr %0, vlenb" : "=r" (vlenb));
    if (vlenb != sizeof(flag)) {
        fprintf(stderr, "Ztso vector test requires VLEN=128\n");
        return 1;
    }
#endif

    ret = pthread_create(&thread, NULL, worker, (void *)1);
    assert(ret == 0);
    worker(NULL);
    ret = pthread_join(thread, NULL);
    assert(ret == 0);

    if (mp_failures) {
        fprintf(stderr, "Ztso MP: flag=1, data=0 in %u of %d samples\n",
                mp_failures, ROUNDS);
    }
    if (lb_failures) {
        fprintf(stderr, "Ztso LB: r1=1, r2=1 in %u of %d samples\n",
                lb_failures, ROUNDS);
    }
    return mp_failures || lb_failures;
}
