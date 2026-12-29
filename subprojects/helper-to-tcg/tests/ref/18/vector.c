#include "qemu/osdep.h"
#include "qemu/log.h"
#include "cpu.h"
#include "translate.h"
#include "tcg/tcg-op.h"
#include "tcg/tcg-op-gvec.h"
#include "tcg/tcg.h"
#include "tcg/tcg-global-mappings.h"
#include "vector.h"

/* Vector memory */
typedef struct VectorMem {
    uint32_t allocated;
} VectorMem;

static TCGv_ptr temp_new_gvec(VectorMem *mem, uint32_t size)
{
    uint32_t off = ROUND_UP(mem->allocated, size);
    g_assert(off + size <= STRUCT_SIZEOF_FIELD(CPUArchState, vmem));
    mem->allocated = off + size;
    TCGv_ptr ptr = tcg_temp_new_ptr();
    tcg_gen_addi_ptr(ptr, tcg_env, offsetof(CPUArchState, vmem) + off);
    return ptr;
}

/* void helper_vec_splat_reg */
void emit_vec_splat_reg(TCGv_ptr d, TCGv_i32 imm)
{
tcg_gen_gvec_dup_i32_var(MO_8, d, 0, 32ull, 32ull, imm);
}

/* void helper_vec_splat_imm */
void emit_vec_splat_imm(TCGv_ptr d, uint8_t imm)
{
tcg_gen_gvec_dup_imm_var(MO_8, d, 0, 32ull, 32ull, imm);
}

/* void helper_vec_add */
void emit_vec_add(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
tcg_gen_gvec_add_var(MO_8, d, 0, b, 0, a, 0, 32, 32);
}

/* void helper_vec_add32 */
void emit_vec_add32(TCGv_ptr d, TCGv_ptr a, TCGv_ptr b)
{
tcg_gen_gvec_add_var(MO_32, d, 0, b, 0, a, 0, 128, 128);
}

/* i32 helper_vec_reduce_add32 */
void emit_vec_reduce_add32(TCGv_i32 tmp2, TCGv_ptr a, TCGv_ptr b)
{
VectorMem mem = {0};
TCGv_ptr vec3 = temp_new_gvec(&mem, 128);
tcg_gen_gvec_xor_var(MO_32, vec3, 0, b, 0, a, 0, 128, 128);
tcg_gen_gvec_add_var(MO_32, vec3, 0, vec3, 0, vec3, 64, 64, 64);
tcg_gen_gvec_add_var(MO_32, vec3, 0, vec3, 0, vec3, 32, 32, 32);
tcg_gen_gvec_add_var(MO_32, vec3, 0, vec3, 0, vec3, 16, 16, 16);
tcg_gen_gvec_add_var(MO_32, vec3, 0, vec3, 0, vec3, 8, 8, 8);
tcg_gen_ld_i32(tmp2, vec3, 0);
TCGv_i32 tmp9 = tcg_temp_new_i32();
tcg_gen_ld_i32(tmp9, vec3, 4);
tcg_gen_add_i32(tmp2, tmp2, tmp9);
}
