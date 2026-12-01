/*
 * Test 128-bit division functions
 *
 * Copyright (c) 2021 Instituto de Pesquisas Eldorado (eldorado.org.br)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "qemu/host-utils.h"

typedef struct {
    uint64_t high;
    uint64_t low;
    uint64_t rhigh;
    uint64_t rlow;
    uint64_t divisor;
    uint64_t remainder;
} test_data_unsigned;

/*
 * Each Int128 is stored as {upper 64 bits, lower 64 bits}.
 * The 256-bit dividend is (high,low) and the 256-bit quotient is (rhigh,rlow).
 */
typedef struct {
    uint64_t high[2];
    uint64_t low[2];
    uint64_t rhigh[2];
    uint64_t rlow[2];
    uint64_t divisor[2];
    uint64_t remainder[2];
} test_data_unsigned_256;

typedef struct {
    int64_t high;
    uint64_t low;
    int64_t rhigh;
    uint64_t rlow;
    int64_t divisor;
    int64_t remainder;
} test_data_signed;

static const test_data_unsigned test_table_unsigned[] = {
    /* Dividend fits in 64 bits */
    { 0x0000000000000000ULL, 0x0000000000000000ULL,
      0x0000000000000000ULL, 0x0000000000000000ULL,
      0x0000000000000001ULL, 0x0000000000000000ULL},
    { 0x0000000000000000ULL, 0x0000000000000001ULL,
      0x0000000000000000ULL, 0x0000000000000001ULL,
      0x0000000000000001ULL, 0x0000000000000000ULL},
    { 0x0000000000000000ULL, 0x0000000000000003ULL,
      0x0000000000000000ULL, 0x0000000000000001ULL,
      0x0000000000000002ULL, 0x0000000000000001ULL},
    { 0x0000000000000000ULL, 0x8000000000000000ULL,
      0x0000000000000000ULL, 0x8000000000000000ULL,
      0x0000000000000001ULL, 0x0000000000000000ULL},
    { 0x0000000000000000ULL, 0xa000000000000000ULL,
      0x0000000000000000ULL, 0x0000000000000002ULL,
      0x4000000000000000ULL, 0x2000000000000000ULL},
    { 0x0000000000000000ULL, 0x8000000000000000ULL,
      0x0000000000000000ULL, 0x0000000000000001ULL,
      0x8000000000000000ULL, 0x0000000000000000ULL},

    /* Dividend > 64 bits, with MSB 0 */
    { 0x123456789abcdefeULL, 0xefedcba987654321ULL,
      0x123456789abcdefeULL, 0xefedcba987654321ULL,
      0x0000000000000001ULL, 0x0000000000000000ULL},
    { 0x123456789abcdefeULL, 0xefedcba987654321ULL,
      0x0000000000000001ULL, 0x000000000000000dULL,
      0x123456789abcdefeULL, 0x03456789abcdf03bULL},
    { 0x123456789abcdefeULL, 0xefedcba987654321ULL,
      0x0123456789abcdefULL, 0xeefedcba98765432ULL,
      0x0000000000000010ULL, 0x0000000000000001ULL},

    /* Dividend > 64 bits, with MSB 1 */
    { 0xfeeddccbbaa99887ULL, 0x766554433221100fULL,
      0xfeeddccbbaa99887ULL, 0x766554433221100fULL,
      0x0000000000000001ULL, 0x0000000000000000ULL},
    { 0xfeeddccbbaa99887ULL, 0x766554433221100fULL,
      0x0000000000000001ULL, 0x0000000000000000ULL,
      0xfeeddccbbaa99887ULL, 0x766554433221100fULL},
    { 0xfeeddccbbaa99887ULL, 0x766554433221100fULL,
      0x0feeddccbbaa9988ULL, 0x7766554433221100ULL,
      0x0000000000000010ULL, 0x000000000000000fULL},
    { 0xfeeddccbbaa99887ULL, 0x766554433221100fULL,
      0x000000000000000eULL, 0x00f0f0f0f0f0f35aULL,
      0x123456789abcdefeULL, 0x0f8922bc55ef90c3ULL},

    /**
     * Divisor == 64 bits, with MSB 1
     * and high 64 bits of dividend >= divisor
     * (for testing normalization)
     */
    { 0xfeeddccbbaa99887ULL, 0x766554433221100fULL,
      0x0000000000000001ULL, 0x0000000000000000ULL,
      0xfeeddccbbaa99887ULL, 0x766554433221100fULL},
    { 0xfeeddccbbaa99887ULL, 0x766554433221100fULL,
      0x0000000000000001ULL, 0xfddbb9977553310aULL,
      0x8000000000000001ULL, 0x78899aabbccddf05ULL},

    /* Dividend > 64 bits, divisor almost as big */
    { 0x0000000000000001ULL, 0x23456789abcdef01ULL,
      0x0000000000000000ULL, 0x000000000000000fULL,
      0x123456789abcdefeULL, 0x123456789abcde1fULL},
};

static const test_data_signed test_table_signed[] = {
    /* Positive dividend, positive/negative divisors */
    { 0x0000000000000000LL, 0x0000000000bc614eULL,
      0x0000000000000000LL, 0x0000000000bc614eULL,
      0x0000000000000001LL, 0x0000000000000000LL},
    { 0x0000000000000000LL, 0x0000000000bc614eULL,
      0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0xffffffffffffffffLL, 0x0000000000000000LL},
    { 0x0000000000000000LL, 0x0000000000bc614eULL,
      0x0000000000000000LL, 0x00000000005e30a7ULL,
      0x0000000000000002LL, 0x0000000000000000LL},
    { 0x0000000000000000LL, 0x0000000000bc614eULL,
      0xffffffffffffffffLL, 0xffffffffffa1cf59ULL,
      0xfffffffffffffffeLL, 0x0000000000000000LL},
    { 0x0000000000000000LL, 0x0000000000bc614eULL,
      0x0000000000000000LL, 0x0000000000178c29ULL,
      0x0000000000000008LL, 0x0000000000000006LL},
    { 0x0000000000000000LL, 0x0000000000bc614eULL,
      0xffffffffffffffffLL, 0xffffffffffe873d7ULL,
      0xfffffffffffffff8LL, 0x0000000000000006LL},
    { 0x0000000000000000LL, 0x0000000000bc614eULL,
      0x0000000000000000LL, 0x000000000000550dULL,
      0x0000000000000237LL, 0x0000000000000183LL},
    { 0x0000000000000000LL, 0x0000000000bc614eULL,
      0xffffffffffffffffLL, 0xffffffffffffaaf3ULL,
      0xfffffffffffffdc9LL, 0x0000000000000183LL},

    /* Negative dividend, positive/negative divisors */
    { 0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0x0000000000000001LL, 0x0000000000000000LL},
    { 0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0x0000000000000000LL, 0x0000000000bc614eULL,
      0xffffffffffffffffLL, 0x0000000000000000LL},
    { 0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0xffffffffffffffffLL, 0xffffffffffa1cf59ULL,
      0x0000000000000002LL, 0x0000000000000000LL},
    { 0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0x0000000000000000LL, 0x00000000005e30a7ULL,
      0xfffffffffffffffeLL, 0x0000000000000000LL},
    { 0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0xffffffffffffffffLL, 0xffffffffffe873d7ULL,
      0x0000000000000008LL, 0xfffffffffffffffaLL},
    { 0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0x0000000000000000LL, 0x0000000000178c29ULL,
      0xfffffffffffffff8LL, 0xfffffffffffffffaLL},
    { 0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0xffffffffffffffffLL, 0xffffffffffffaaf3ULL,
      0x0000000000000237LL, 0xfffffffffffffe7dLL},
    { 0xffffffffffffffffLL, 0xffffffffff439eb2ULL,
      0x0000000000000000LL, 0x000000000000550dULL,
      0xfffffffffffffdc9LL, 0xfffffffffffffe7dLL},
};

static const test_data_unsigned_256 test_table_unsigned_256[] = {
    /* Divide an integer with most significant bit set by 2 */
    { { 0x8000000000000000ULL, 0x0000000000000001ULL },     /* high */
      { 0x0000000000000000ULL, 0x0000000000000003ULL },     /* low */
      { 0x4000000000000000ULL, 0x0000000000000000ULL },     /* rhigh */
      { 0x8000000000000000ULL, 0x0000000000000001ULL },     /* rlow */
      { 0x0000000000000000ULL, 0x0000000000000002ULL },     /* divisor */
      { 0x0000000000000000ULL, 0x0000000000000001ULL } },   /* remainder */
};

static void test_divu128(void)
{
    int i;
    uint64_t rem;
    test_data_unsigned tmp;

    for (i = 0; i < ARRAY_SIZE(test_table_unsigned); ++i) {
        tmp = test_table_unsigned[i];

        rem = divu128(&tmp.low, &tmp.high, tmp.divisor);
        g_assert_cmpuint(tmp.low, ==, tmp.rlow);
        g_assert_cmpuint(tmp.high, ==, tmp.rhigh);
        g_assert_cmpuint(rem, ==, tmp.remainder);
    }
}

static void test_divs128(void)
{
    int i;
    int64_t rem;
    test_data_signed tmp;

    for (i = 0; i < ARRAY_SIZE(test_table_signed); ++i) {
        tmp = test_table_signed[i];

        rem = divs128(&tmp.low, &tmp.high, tmp.divisor);
        g_assert_cmpuint(tmp.low, ==, tmp.rlow);
        g_assert_cmpuint(tmp.high, ==, tmp.rhigh);
        g_assert_cmpuint(rem, ==, tmp.remainder);
    }
}

static Int128 make_int128(const uint64_t v[2])
{
    return int128_make128(v[1], v[0]);
}

static void assert_int128_eq(Int128 actual, const uint64_t expected[2])
{
    g_assert_cmphex((uint64_t)int128_gethi(actual), ==, expected[0]);
    g_assert_cmphex(int128_getlo(actual), ==, expected[1]);
}

static void test_divu256(void)
{
    int i;
    Int128 low, high, divisor, rem;
    test_data_unsigned_256 tmp;

    for (i = 0; i < ARRAY_SIZE(test_table_unsigned_256); ++i) {
        tmp = test_table_unsigned_256[i];

        low = make_int128(tmp.low);
        high = make_int128(tmp.high);
        divisor = make_int128(tmp.divisor);

        rem = divu256(&low, &high, divisor);

        assert_int128_eq(low, tmp.rlow);
        assert_int128_eq(high, tmp.rhigh);
        assert_int128_eq(rem, tmp.remainder);
    }
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/host-utils/test_divu128", test_divu128);
    g_test_add_func("/host-utils/test_divs128", test_divs128);
    g_test_add_func("/host-utils/test_divu256", test_divu256);
    return g_test_run();
}
