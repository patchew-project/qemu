/*
 * Regression test for SPARC FNADD and FNHADD (Oracle SPARC Architecture
 * 2015, section 8.5.2): negate the exact result before rounding.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

#define NX 0x01
#define UF 0x04
#define OF 0x08
#define NV 0x10

/* FSR.RD, FSR.AEXC, FSR.CEXC */
#define FSR_MASK UINT64_C(0xc00003ff)

/* FSR.RD order: nearest even, toward zero, +infinity, -infinity. */
#define ALL(x) { x, x, x, x }
#define NEG_TIE(even, away) { even, even, even, away }
#define POS_TIE(even, away) { even, even, away, even }
#define CANCEL_ZERO(sign) { 0, 0, 0, sign }

struct test_case {
    uint64_t a, b;
    uint64_t add[4], half[4];
    unsigned int add_exceptions, half_exceptions;
};

static const struct test_case single_tests[] = {
    /* Positive and negative halfway cases. */
    { 0x3f800000, 0x33800000,
      NEG_TIE(0xbf800000, 0xbf800001), NEG_TIE(0xbf000000, 0xbf000001),
      NX, NX },
    { 0xbf800000, 0xb3800000,
      POS_TIE(0x3f800000, 0x3f800001), POS_TIE(0x3f000000, 0x3f000001),
      NX, NX },
    /* Same-sign zeros negate; exact cancellation follows FSR.RD. */
    { 0, 0, ALL(0x80000000), ALL(0x80000000), 0, 0 },
    { 0x80000000, 0x80000000, ALL(0), ALL(0), 0, 0 },
    { 0, 0x80000000,
      CANCEL_ZERO(0x80000000), CANCEL_ZERO(0x80000000), 0, 0 },
    { 0x3f800000, 0xbf800000,
      CANCEL_ZERO(0x80000000), CANCEL_ZERO(0x80000000), 0, 0 },
    /* Halving before rounding prevents overflow. */
    { 0x7f7fffff, 0x7f7fffff,
      { 0xff800000, 0xff7fffff, 0xff7fffff, 0xff800000 },
      ALL(0xff7fffff), OF | NX, 0 },
    /* Exact subnormal sum, inexact tiny halved result. */
    { 1, 0, ALL(0x80000001), NEG_TIE(0x80000000, 0x80000001), 0, UF | NX },
    /* Halved result is tiny before rounding, even when rounded to normal. */
    { 0x007ffffe, 0x00800001, ALL(0x80ffffff),
      { 0x80800000, 0x807fffff, 0x807fffff, 0x80800000 }, 0, UF | NX },
    { 0x7f800000, 0xff800000, ALL(0x7fffffff), ALL(0x7fffffff), NV, NV },
    { 0x7f800000, 0x7f800000, ALL(0xff800000), ALL(0xff800000), 0, 0 },
    /* NaN sign and payload are preserved; signalling NaNs are quieted. */
    { 0xffc00123, 0x3f800000, ALL(0xffc00123), ALL(0xffc00123), 0, 0 },
    { 0x3f800000, 0xff800123, ALL(0xffc00123), ALL(0xffc00123), NV, NV },
    { 0xffc00123, 0x7fc00456, ALL(0x7fc00456), ALL(0x7fc00456), 0, 0 },
    { 0xff800123, 0x7fc00456, ALL(0xffc00123), ALL(0xffc00123), NV, NV },
};

static const struct test_case double_tests[] = {
    { 0x3ff0000000000000, 0x3ca0000000000000,
      NEG_TIE(0xbff0000000000000, 0xbff0000000000001),
      NEG_TIE(0xbfe0000000000000, 0xbfe0000000000001), NX, NX },
    { 0xbff0000000000000, 0xbca0000000000000,
      POS_TIE(0x3ff0000000000000, 0x3ff0000000000001),
      POS_TIE(0x3fe0000000000000, 0x3fe0000000000001), NX, NX },
    { 0, 0, ALL(0x8000000000000000), ALL(0x8000000000000000), 0, 0 },
    { 0x8000000000000000, 0x8000000000000000, ALL(0), ALL(0), 0, 0 },
    { 0, 0x8000000000000000,
      CANCEL_ZERO(0x8000000000000000), CANCEL_ZERO(0x8000000000000000),
      0, 0 },
    { 0x3ff0000000000000, 0xbff0000000000000,
      CANCEL_ZERO(0x8000000000000000), CANCEL_ZERO(0x8000000000000000),
      0, 0 },
    { 0x7fefffffffffffff, 0x7fefffffffffffff,
      { 0xfff0000000000000, 0xffefffffffffffff,
        0xffefffffffffffff, 0xfff0000000000000 },
      ALL(0xffefffffffffffff), OF | NX, 0 },
    { 1, 0, ALL(0x8000000000000001),
      NEG_TIE(0x8000000000000000, 0x8000000000000001), 0, UF | NX },
    { 0x000ffffffffffffe, 0x0010000000000001, ALL(0x801fffffffffffff),
      { 0x8010000000000000, 0x800fffffffffffff,
        0x800fffffffffffff, 0x8010000000000000 }, 0, UF | NX },
    { 0x7ff0000000000000, 0xfff0000000000000,
      ALL(0x7fffffffffffffff), ALL(0x7fffffffffffffff), NV, NV },
    { 0x7ff0000000000000, 0x7ff0000000000000,
      ALL(0xfff0000000000000), ALL(0xfff0000000000000), 0, 0 },
    { 0xfff8000000000123, 0x3ff0000000000000,
      ALL(0xfff8000000000123), ALL(0xfff8000000000123), 0, 0 },
    { 0x3ff0000000000000, 0xfff0000000000123,
      ALL(0xfff8000000000123), ALL(0xfff8000000000123), NV, NV },
    { 0xfff8000000000123, 0x7ff8000000000456,
      ALL(0x7ff8000000000456), ALL(0x7ff8000000000456), 0, 0 },
    { 0xfff0000000000123, 0x7ff8000000000456,
      ALL(0xfff8000000000123), ALL(0xfff8000000000123), NV, NV },
};

#define DEFINE_OP(name, uint_type, fp_type, constraint)                       \
    static uint64_t name(uint64_t a, uint64_t b, uint64_t fsr_in,              \
                         uint64_t *fsr_out)                                  \
    {                                                                         \
        union { uint_type i; fp_type f; } x = { .i = a }, y = { .i = b }, r; \
                                                                              \
        asm volatile("ldx %2, %%fsr\n\t"                                    \
                     #name " %3, %4, %0\n\t"                                \
                     "stx %%fsr, %1"                                         \
                     : "=" constraint (r.f), "=m"(*fsr_out)                  \
                     : "m"(fsr_in), constraint (x.f), constraint (y.f));      \
        return r.i;                                                           \
    }

DEFINE_OP(fnadds, uint32_t, float, "f")
DEFINE_OP(fnhadds, uint32_t, float, "f")
DEFINE_OP(fnaddd, uint64_t, double, "e")
DEFINE_OP(fnhaddd, uint64_t, double, "e")

typedef uint64_t (*fp_op)(uint64_t, uint64_t, uint64_t, uint64_t *);

static int check(const char *name, fp_op op, const struct test_case *test,
                 unsigned int rd, uint64_t expected, unsigned int exceptions)
{
    uint64_t fsr_in = (uint64_t)rd << 30;
    uint64_t expected_fsr = fsr_in | (exceptions << 5) | exceptions;
    uint64_t fsr, result;

    result = op(test->a, test->b, fsr_in, &fsr);
    fsr &= FSR_MASK;
    if (result != expected || fsr != expected_fsr) {
        fprintf(stderr, "%s(0x%016" PRIx64 ", 0x%016" PRIx64 ") RD=%u:\n"
                "  result 0x%016" PRIx64 " expected 0x%016" PRIx64 "\n"
                "  FSR    0x%08" PRIx64 " expected 0x%08" PRIx64 "\n",
                name, test->a, test->b, rd, result, expected, fsr, expected_fsr);
        return 1;
    }
    return 0;
}

int main(void)
{
    unsigned int rd, i;
    int failed = 0;

    for (rd = 0; rd < 4; rd++) {
        for (i = 0; i < sizeof(single_tests) / sizeof(single_tests[0]); i++) {
            const struct test_case *t = &single_tests[i];

            failed |= check("fnadds", fnadds, t, rd,
                            t->add[rd], t->add_exceptions);
            failed |= check("fnhadds", fnhadds, t, rd,
                            t->half[rd], t->half_exceptions);
        }
        for (i = 0; i < sizeof(double_tests) / sizeof(double_tests[0]); i++) {
            const struct test_case *t = &double_tests[i];

            failed |= check("fnaddd", fnaddd, t, rd,
                            t->add[rd], t->add_exceptions);
            failed |= check("fnhaddd", fnhaddd, t, rd,
                            t->half[rd], t->half_exceptions);
        }
    }
    return failed;
}
