#include "qemu/osdep.h"
#include "qemu/log.h"
#include "cpu.h"
#include "translate.h"
#include "tcg/tcg-op.h"
#include "tcg/tcg-op-gvec.h"
#include "tcg/tcg.h"
#include "tcg/tcg-global-mappings.h"
#include "scalar.h"

/* i32 helper_add */
void emit_add(TCGv_i32 tmp2, TCGv_i32 a, TCGv_i32 b)
{
tcg_gen_add_i32(tmp2, b, a);
}

/* i32 helper_cmov */
void emit_cmov(TCGv_i32 tmp5, TCGv_i32 c0, TCGv_i32 c1, TCGv_i32 a, TCGv_i32 b)
{
tcg_gen_movcond_i32(TCG_COND_LTU, tmp5, c0, c1, a, b);
}

/* i32 helper_cmov_imm */
void emit_cmov_imm(TCGv_i32 tmp6, uint32_t imm)
{
tcg_gen_movi_i32(tmp6, (((uint32_t)imm > (uint32_t)31) ? 0 : imm));
}

/* i32 helper_slt8 */
void emit_slt8(TCGv_i32 tmp2, TCGv_i32 a, TCGv_i32 b)
{
TCGv_i32 tmp3 = tcg_temp_new_i32();
tcg_gen_ext8s_i32(tmp3, a);
TCGv_i32 tmp4 = tcg_temp_new_i32();
tcg_gen_ext8s_i32(tmp4, b);
tcg_gen_setcond_i32(TCG_COND_LT, tmp2, tmp3, tmp4);
}

/* i32 helper_slt8_iv */
void emit_slt8_iv(TCGv_i32 tmp2, uint8_t imm, TCGv_i32 a)
{
TCGv_i32 tmp4 = tcg_temp_new_i32();
tcg_gen_ext8s_i32(tmp4, a);
tcg_gen_setcond_i32(TCG_COND_LT, tmp2, tcg_constant_i32(((uint32_t)(int8_t)imm)), tmp4);
}

/* i32 helper_slt8_vi */
void emit_slt8_vi(TCGv_i32 tmp2, TCGv_i32 a, uint8_t imm)
{
TCGv_i32 tmp3 = tcg_temp_new_i32();
tcg_gen_ext8s_i32(tmp3, a);
tcg_gen_setcondi_i32(TCG_COND_LT, tmp2, tmp3, ((uint32_t)(int8_t)imm));
}

/* i32 helper_ult32_arith_iiv */
void emit_ult32_arith_iiv(TCGv_i32 tmp6, uint8_t imm0, uint8_t imm1, TCGv_i32 tmp2)
{
tcg_gen_movi_i32(tmp6, ((uint32_t)(imm0 + -5) < (uint32_t)imm1));
}

/* i32 helper_smax8 */
void emit_smax8(TCGv_i32 tmp2, TCGv_i32 a)
{
TCGv_i32 tmp3 = tcg_temp_new_i32();
tcg_gen_ext8s_i32(tmp3, a);
tcg_gen_smax_i32(tmp2, tmp3, tcg_constant_i32(((uint32_t)(int8_t)(uint8_t) 247)));
tcg_gen_ext8s_i32(tmp2, tmp2);
}

/* i32 helper_rotl32 */
void emit_rotl32(TCGv_i32 tmp2, TCGv_i32 a)
{
tcg_gen_extract2_i32(tmp2, a, a, 32 - (5 % 32));
}

/* i64 helper_rotl64 */
void emit_rotl64(TCGv_i64 tmp2, TCGv_i64 a)
{
tcg_gen_extract2_i64(tmp2, a, a, 64 - (5ull % 64));
}
