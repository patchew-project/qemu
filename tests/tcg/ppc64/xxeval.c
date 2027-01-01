#include <assert.h>
#include <stdint.h>

typedef uint8_t v16u8 __attribute__((vector_size(16)));

#define CASE_N(M, base, n) M((base) + (n))
#define CASES_16(M, base)                                             \
    CASE_N(M, base, 0)  CASE_N(M, base, 1)  CASE_N(M, base, 2)        \
    CASE_N(M, base, 3)  CASE_N(M, base, 4)  CASE_N(M, base, 5)        \
    CASE_N(M, base, 6)  CASE_N(M, base, 7)  CASE_N(M, base, 8)        \
    CASE_N(M, base, 9)  CASE_N(M, base, 10) CASE_N(M, base, 11)       \
    CASE_N(M, base, 12) CASE_N(M, base, 13) CASE_N(M, base, 14)       \
    CASE_N(M, base, 15)
#define CASES_256(M)                                                  \
    CASES_16(M, 0)   CASES_16(M, 16)  CASES_16(M, 32)  CASES_16(M, 48) \
    CASES_16(M, 64)  CASES_16(M, 80)  CASES_16(M, 96)  CASES_16(M, 112) \
    CASES_16(M, 128) CASES_16(M, 144) CASES_16(M, 160) CASES_16(M, 176) \
    CASES_16(M, 192) CASES_16(M, 208) CASES_16(M, 224) CASES_16(M, 240)

static v16u8 xxe_distinct(v16u8 a, v16u8 b, v16u8 c, unsigned imm)
{
    v16u8 d = a;

    switch (imm) {
#define M(IMM)                                                        \
    case IMM:                                                         \
        asm("xxeval %x0, %x1, %x2, %x3, %4"                           \
            : "=wa"(d) : "wa"(a), "wa"(b), "wa"(c), "i"(IMM));       \
        break;
    CASES_256(M)
#undef M
    default:
        break;
    }
    return d;
}

static v16u8 xxe_alias_a(v16u8 a, v16u8 b, v16u8 c, unsigned imm)
{
    v16u8 d = a;

    switch (imm) {
#define M(IMM)                                                        \
    case IMM:                                                         \
        asm("xxeval %x0, %x0, %x1, %x2, %3"                           \
            : "+wa"(d) : "wa"(b), "wa"(c), "i"(IMM));                \
        break;
    CASES_256(M)
#undef M
    default:
        break;
    }
    return d;
}

static v16u8 xxe_alias_b(v16u8 a, v16u8 b, v16u8 c, unsigned imm)
{
    v16u8 d = b;

    switch (imm) {
#define M(IMM)                                                        \
    case IMM:                                                         \
        asm("xxeval %x0, %x1, %x0, %x2, %3"                           \
            : "+wa"(d) : "wa"(a), "wa"(c), "i"(IMM));                \
        break;
    CASES_256(M)
#undef M
    default:
        break;
    }
    return d;
}

static v16u8 xxe_alias_c(v16u8 a, v16u8 b, v16u8 c, unsigned imm)
{
    v16u8 d = c;

    switch (imm) {
#define M(IMM)                                                        \
    case IMM:                                                         \
        asm("xxeval %x0, %x1, %x2, %x0, %3"                           \
            : "+wa"(d) : "wa"(a), "wa"(b), "i"(IMM));                \
        break;
    CASES_256(M)
#undef M
    default:
        break;
    }
    return d;
}

static v16u8 xxe_model(v16u8 a, v16u8 b, v16u8 c, unsigned imm)
{
    v16u8 r;

    for (int i = 0; i < 16; i++) {
        uint8_t v = 0;

        for (int bit = 0; bit < 8; bit++) {
            unsigned idx = ((a[i] >> bit & 1) << 2) |
                           ((b[i] >> bit & 1) << 1) |
                           (c[i] >> bit & 1);

            /* PowerISA numbers the immediate bits from the MSB.  */
            v |= ((imm >> (7 - idx)) & 1) << bit;
        }
        r[i] = v;
    }
    return r;
}

static void check(v16u8 d, v16u8 expected)
{
    for (int i = 0; i < 16; i++) {
        assert(d[i] == expected[i]);
    }
}

int main(void)
{
    v16u8 a, b, c, expected;

    /* Each bit position in a byte exercises a different A/B/C combination.  */
    for (int i = 0; i < 16; i++) {
        a[i] = 0xf0 & (i * 0x11);
        b[i] = 0xcc & (i * 0x11);
        c[i] = 0xaa & (i * 0x11);
    }

    for (unsigned imm = 0; imm < 256; imm++) {
        expected = xxe_model(a, b, c, imm);
        check(xxe_distinct(a, b, c, imm), expected);
        check(xxe_alias_a(a, b, c, imm), expected);
        check(xxe_alias_b(a, b, c, imm), expected);
        check(xxe_alias_c(a, b, c, imm), expected);
    }

    return 0;
}
