#include "qemu/osdep.h"
#include "qemu/log.h"
#include "cpu.h"
#include "translate.h"
#include "tcg/tcg-op.h"
#include "tcg/tcg-op-gvec.h"
#include "tcg/tcg.h"
#include "tcg/tcg-global-mappings.h"
#include "call-to-declaration.h"

/* i32 f0 */
void emit_f0(TCGv_i32 tmp2, TCGv_i32 tmp0, TCGv_i32 b)
{
tcg_gen_mov_i32(tmp2, fdecl_tt(b));
}

/* i32 f1 */
void emit_f1(TCGv_i32 tmp4, TCGv_i32 cond, TCGv_i32 b)
{
TCGv_i32 i = tcg_temp_new_i32();
tcg_gen_mov_i32(i, fdecl_tt(b));
TCGv_i32 tmp6 = tcg_temp_new_i32();
tcg_gen_movcond_i32(TCG_COND_EQ, tmp6, cond, tcg_constant_i32(0), b, tcg_constant_i32(0));
tcg_gen_add_i32(tmp4, i, tmp6);
}

/* i32 f2 */
void emit_f2(TCGv_i32 tmp2, TCGv_i32 tmp0, uint32_t b)
{
tcg_gen_mov_i32(tmp2, fdecl_tt(tcg_constant_i32(b)));
}

/* i32 f3 */
void emit_f3(TCGv_i32 tmp4, TCGv_i32 cond, uint32_t b)
{
TCGv_i32 tmp5 = tcg_temp_new_i32();
tcg_gen_mov_i32(tmp5, fdecl_tt(tcg_constant_i32(b)));
TCGv_i32 tmp6 = tcg_temp_new_i32();
tcg_gen_mul_i32(tmp6, tmp5, tcg_constant_i32(b));
tcg_gen_add_i32(tmp5, tmp5, tcg_constant_i32(b));
tcg_gen_movcond_i32(TCG_COND_EQ, tmp4, cond, tcg_constant_i32(0), tmp5, tmp6);
}

/* i32 f4 */
void emit_f4(TCGv_i32 tmp3, TCGv_i32 tmp0, uint32_t b)
{
uint32_t imm2 = fdecl_ii(b);
tcg_gen_movi_i32(tmp3, imm2);
}

/* i32 f5 */
void emit_f5(TCGv_i32 tmp7, TCGv_i32 cond, uint32_t b)
{
uint32_t i = fdecl_ii(b);
tcg_gen_movcond_i32(TCG_COND_EQ, tmp7, cond, tcg_constant_i32(0), tcg_constant_i32((i + b)), tcg_constant_i32((i * b)));
}

/* i32 f8 */
void emit_f8(TCGv_i32 tmp1, TCGv_i32 b)
{
tcg_gen_movi_i32(tmp1, fdecl_ti(b));
}

/* i32 f9 */
void emit_f9(TCGv_i32 tmp4, TCGv_i32 cond, TCGv_i32 b)
{
TCGv_i32 tmp5 = tcg_temp_new_i32();
tcg_gen_movi_i32(tmp5, fdecl_ti(b));
TCGv_i32 tmp6 = tcg_temp_new_i32();
tcg_gen_mul_i32(tmp6, tmp5, b);
tcg_gen_add_i32(tmp5, tmp5, b);
tcg_gen_movcond_i32(TCG_COND_EQ, tmp4, cond, tcg_constant_i32(0), tmp5, tmp6);
}
