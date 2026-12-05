/*
 * Test signed halfword to unsigned byte saturation in Loongson MMI PACKUSHB.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <inttypes.h>
#include "../include/tap.h"

int main(void)
{
    /* Least significant lane first: -2, -1, 1, 256. */
    uint64_t fs = UINT64_C(0x01000001fffffffe);
    /* Least significant lane first: -32767, 0, 255, 32767. */
    uint64_t ft = UINT64_C(0x7fff00ff00008001);
    uint64_t result;

    TAP_START();
    /* Use the encoding for assemblers without Loongson MMI support. */
    asm volatile(
        "dmtc1 %[fs], $f0\n\t"
        "dmtc1 %[ft], $f2\n\t"
        ".word 0x4b620102\n\t" /* packushb $f4, $f0, $f2 */
        "dmfc1 %[result], $f4"
        : [result] "=r" (result)
        : [fs] "r" (fs), [ft] "r" (ft)
        : "$f0", "$f2", "$f4");
    tap_report(result == UINT64_C(0xffff0000ff010000),
               "PACKUSHB result = 0x%016" PRIx64, result);
    return tap_done();
}
