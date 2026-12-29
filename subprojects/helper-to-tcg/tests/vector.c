#include <stdint.h>

#define ANNOTATE(str) __attribute__((annotate(str)))

/* Provides the size of the `--temp-vector-block=vmem` field. */
struct CPUArchState {
    uint8_t vmem[1024];
} env;

ANNOTATE("ptr-to-vector: 0")
void helper_vec_splat_reg(void *restrict d, uint8_t imm)
{
    for (int i = 0; i < 32; ++i) {
        ((uint8_t *)d)[i] = imm;
    }
}

ANNOTATE("immediate: 1")
ANNOTATE("ptr-to-vector: 0")
void helper_vec_splat_imm(void *restrict d, uint8_t imm)
{
    for (int i = 0; i < 32; ++i) {
        ((uint8_t *)d)[i] = imm;
    }
}

ANNOTATE("ptr-to-vector: 0, 1, 2")
void helper_vec_add(void *restrict d, void *restrict a, void *restrict b)
{
    for (int i = 0; i < 32; ++i) {
        ((uint8_t *)d)[i] = ((uint8_t *)a)[i] + ((uint8_t *)b)[i];
    }
}

ANNOTATE("ptr-to-vector: 0, 1, 2")
void helper_vec_add32(void *restrict d, void *restrict a, void *restrict b)
{
    for (int i = 0; i < 32; ++i) {
        ((uint32_t *)d)[i] = ((uint32_t *)a)[i] + ((uint32_t *)b)[i];
    }
}

ANNOTATE("ptr-to-vector: 0, 1")
uint32_t helper_vec_reduce_add32(void *restrict a, void *restrict b)
{
    uint32_t sum = 0;
    for (int i = 0; i < 32; ++i) {
        sum += ((uint32_t *)a)[i] ^ ((uint32_t *)b)[i];
    }
    return sum;
}
