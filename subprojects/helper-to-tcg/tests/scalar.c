#include <stdint.h>

#define ANNOTATE(str) __attribute__((annotate(str)))

/* Simple arithmetic */
uint32_t helper_add(uint32_t a, uint32_t b)
{
    return a + b;
}

/* Control flow reducable to conditinal move */
uint32_t helper_cmov(uint32_t c0, uint32_t c1, uint32_t a, uint32_t b)
{
    if (c0 < c1) {
        return a;
    } else {
        return b;
    }
}

/* Conditional move of immediates, folded to a C ternary */
ANNOTATE("immediate: 0") uint32_t helper_cmov_imm(uint32_t imm)
{
    return imm > 31 ? 0 : imm;
}

/*
 * Mixed narrow immediate/value comparisons to catch accidental C promotion
 * errors.
 */

uint32_t helper_slt8(int8_t a, int8_t b)
{
    return a < b;
}

ANNOTATE("immediate: 0") uint32_t helper_slt8_iv(int8_t imm, int8_t a)
{
    return imm < a;
}

ANNOTATE("immediate: 1") uint32_t helper_slt8_vi(int8_t a, int8_t imm)
{
    return a < imm;
}

ANNOTATE("immediate: 0, 1")
uint32_t helper_ult32_arith_iiv(uint8_t imm0, uint8_t imm1, uint32_t a)
{
    return (uint32_t)(imm0 - 5u) < imm1;
}

uint32_t helper_smax8(int8_t a)
{
    return a > -9 ? a : -9;
}

/* Funnel shift by a constant. */
uint32_t helper_rotl32(uint32_t a)
{
    return (a << 5) | (a >> 27);
}

uint64_t helper_rotl64(uint64_t a)
{
    return (a << 5) | (a >> 59);
}
