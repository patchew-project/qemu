/*
 * Test Loongson MMI and EXT user-mode instructions.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdint.h>
#include "../include/tap.h"

#define MMI_OP(insn)                                            \
static uint64_t insn(uint64_t fs, uint64_t ft)                  \
{                                                               \
    uint64_t fd;                                                \
                                                                \
    asm volatile(                                               \
        "dmtc1 %[fs], $f2\n\t"                                  \
        "dmtc1 %[ft], $f4\n\t"                                  \
        #insn " $f6, $f2, $f4\n\t"                              \
        "dmfc1 %[fd], $f6\n\t"                                  \
        : [fd] "=r" (fd)                                        \
        : [fs] "r" (fs), [ft] "r" (ft)                          \
        : "$f2", "$f4", "$f6");                                 \
                                                                \
    return fd;                                                  \
}

MMI_OP(packushb)
MMI_OP(psubusb)
MMI_OP(psubush)
MMI_OP(pmaxub)
MMI_OP(pminub)
MMI_OP(pcmpgtb)
MMI_OP(pcmpgth)
MMI_OP(pcmpgtw)

static uint64_t gslwxc1_f0(const void *base, uint64_t index)
{
    uint64_t r;

    asm volatile(
        "dmtc1 $0, $f0\n\t"
        "gslwxc1 $f0, 0(%[base], %[index])\n\t"
        "mfc1 %[r], $f0\n\t"
        : [r] "=r" (r)
        : [base] "r" (base), [index] "r" (index)
        : "$f0");

    return r;
}

static uint64_t gsldxc1_f0(const void *base, uint64_t index)
{
    uint64_t r;

    asm volatile(
        "dmtc1 $0, $f0\n\t"
        "gsldxc1 $f0, 0(%[base], %[index])\n\t"
        "dmfc1 %[r], $f0\n\t"
        : [r] "=r" (r)
        : [base] "r" (base), [index] "r" (index)
        : "$f0");

    return r;
}

static uint64_t gsldx_zero_index(const void *base)
{
    uint64_t r;

    asm volatile(
        "gsldx %[r], 0(%[base], $0)\n\t"
        : [r] "=r" (r)
        : [base] "r" (base));

    return r;
}

int main(void)
{
    static const uint64_t mem[2] = { 0, 0x0123456789abcdefull };

    TAP_START();

    /* Unsigned saturation clamps negative values to zero */
    TAP_CHECK(packushb(0x800000800100ffffull, 0x007fff807fff0001ull) ==
              0x7f00ff010080ff00ull);
    TAP_CHECK(psubusb(0x000180ff107f0009ull, 0x01027fff2080ff05ull) ==
              0x0000010000000004ull);
    TAP_CHECK(psubush(0x000080000001ffffull, 0x00017fff00020001ull) ==
              0x000000010000fffeull);

    /* All eight bytes are compared */
    TAP_CHECK(pmaxub(0x01ff7f8000ff0180ull, 0xff0180ff01007f7full) ==
              0xffff80ff01ff7f80ull);
    TAP_CHECK(pminub(0x01ff7f8000ff0180ull, 0xff0180ff01007f7full) ==
              0x01017f800000017full);

    /* Compares are signed */
    TAP_CHECK(pcmpgtb(0x7f80ff0001ff8000ull, 0x807f00ff00017f80ull) ==
              0xff0000ffff0000ffull);
    TAP_CHECK(pcmpgth(0x7fff8000ffff0000ull, 0x80007fff0000ffffull) ==
              0xffff00000000ffffull);
    TAP_CHECK(pcmpgtw(0x7fffffffffffffffull, 0x8000000000000000ull) ==
              0xffffffff00000000ull);
    TAP_CHECK(pcmpgtw(0x8000000000000000ull, 0x7fffffffffffffffull) ==
              0x00000000ffffffffull);

    /* Indexed FP loads into $f0 are not prefetches */
    TAP_CHECK(gslwxc1_f0(mem, 8) == 0xffffffff89abcdefull);
    TAP_CHECK(gsldxc1_f0(mem, 8) == 0x0123456789abcdefull);

    /* $zero is a valid index register */
    TAP_CHECK(gsldx_zero_index(mem + 1) == 0x0123456789abcdefull);

    return tap_done();
}
