/*
 * Run the same instruction sequence twice with vstart = 1,
 * first with vl = VLMAX and then with vl = 3.
 *
 * The vle8.v instruction clears vstart before the jump. If both
 * runs share the same source TB, the second run may follow the
 * direct link established by the first run and execute a full-length
 * vadd.vi, incorrectly overwriting the tail elements of v10.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const uint8_t src[128];

static __attribute__((noinline)) void
run_once(size_t vl, size_t vlmax, uint8_t *dst)
{
    asm volatile(
        "vsetvli zero, %[vlmax], e8, m1, tu, mu\n\t"
        "vmv.v.i v8, 0\n\t"
        "vle8.v v10, (%[dst])\n\t"
        "vsetvli zero, %[vl], e8, m1, tu, mu\n\t"
        "csrwi vstart, 1\n\t"
        ".balign 16\n\t"
        "vle8.v v9, (%[src])\n\t"
        "j 1f\n\t"
        "1:\n\t"
        "vadd.vi v10, v8, 1\n\t"
        "vsetvli zero, %[vlmax], e8, m1, tu, mu\n\t"
        "vse8.v v10, (%[dst])\n\t"
        :
        : [vl] "r" (vl),
          [vlmax] "r" (vlmax),
          [src] "r" (src),
          [dst] "r" (dst)
        : "v8", "v9", "v10", "memory"
    );
}

int main(void)
{
    uint8_t dst[128];
    size_t vlmax, i;

    asm volatile("vsetvli %0, zero, e8, m1, tu, mu" : "=r" (vlmax));
    assert(vlmax >= 8 && vlmax <= sizeof(dst));

    /* Round 1: enter TB_A with vstart = 1, vl = vlmax -> links to full TB_B. */
    memset(dst, 0xff, vlmax);
    run_once(vlmax, vlmax, dst);
    for (i = 0; i < vlmax; i++) {
        assert(dst[i] == 1);
    }

    /* Round 2: enter TB_A with vstart = 1, vl = 3 -> must preserve tail. */
    memset(dst, 0xff, vlmax);
    run_once(3, vlmax, dst);
    for (i = 0; i < 3; i++) {
        assert(dst[i] == 1);
    }
    for (i = 3; i < vlmax; i++) {
        assert(dst[i] == 0xff);
    }

    return 0;
}
