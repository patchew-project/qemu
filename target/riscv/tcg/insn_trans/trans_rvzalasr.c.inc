/*
 * RISC-V translation routines for the ZALASR (Load-Aquire and Store-Release)
 * Extension.
 *
 * Copyright (c) 2025 Roan Richmond, roan.richmond@codethink.co.uk
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The documentation of the ISA extension can be found here:
 *   https://github.com/riscv/riscv-zalasr/tree/v0.9
 */

#define REQUIRE_ZALASR(ctx) do {     \
    if (!ctx->cfg_ptr->ext_zalasr) { \
        return false;                \
    }                                \
} while (0)

/*
 * Zalasr accesses must be naturally aligned, but with Zama16b an access
 * whose bytes all lie in one 16-byte granule does not raise an exception
 * for reasons of alignment.  An access that crosses the granule is never
 * naturally aligned, so doing it with MO_ALIGN raises the usual
 * address-misaligned exception.
 */
static void gen_zalasr_access(DisasContext *ctx, TCGv val, TCGv addr,
                              MemOp memop, bool is_store)
{
    TCGLabel *cross, *done;
    TCGv off;

    memop |= ctx->mo_endianness;

    if (!ctx->cfg_ptr->ext_zama16b || (memop & MO_SIZE) == MO_8) {
        memop |= MO_ALIGN;
        if (is_store) {
            tcg_gen_qemu_st_tl(val, addr, ctx->mem_idx, memop);
        } else {
            tcg_gen_qemu_ld_tl(val, addr, ctx->mem_idx, memop);
        }
        return;
    }

    cross = gen_new_label();
    done = gen_new_label();
    off = tcg_temp_new();
    tcg_gen_andi_tl(off, addr, 15);
    tcg_gen_brcondi_tl(TCG_COND_GTU, off, 16 - memop_size(memop), cross);

    if (is_store) {
        tcg_gen_qemu_st_tl(val, addr, ctx->mem_idx, memop | MO_ATOM_WITHIN16);
    } else {
        tcg_gen_qemu_ld_tl(val, addr, ctx->mem_idx, memop | MO_ATOM_WITHIN16);
    }
    tcg_gen_br(done);

    gen_set_label(cross);
    if (is_store) {
        tcg_gen_qemu_st_tl(val, addr, ctx->mem_idx, memop | MO_ALIGN);
    } else {
        tcg_gen_qemu_ld_tl(val, addr, ctx->mem_idx, memop | MO_ALIGN);
    }
    gen_set_label(done);
}

static bool gen_load_acquire(DisasContext *ctx, arg_lb_aqrl *a, MemOp memop)
{
    decode_save_opc(ctx, 0);

    TCGv addr = get_address(ctx, a->rs1, 0);
    TCGv dest = get_gpr(ctx, a->rd, EXT_NONE);
    TCGBar bar = (a->rl) ? TCG_BAR_STRL : 0;

    /* Check that AQ is set, as this is mandatory */
    if (!a->aq) {
        return false;
    }

    gen_zalasr_access(ctx, dest, addr, memop, false);
    gen_set_gpr(ctx, a->rd, dest);

    /* Add a memory barrier implied by AQ (mandatory) and RL (optional) */
    tcg_gen_mb(TCG_MO_ALL | TCG_BAR_LDAQ | bar);

    return true;
}

static bool trans_lb_aqrl(DisasContext *ctx, arg_lb_aqrl *a)
{
    REQUIRE_ZALASR(ctx);
    return gen_load_acquire(ctx, a, MO_SB);
}

static bool trans_lh_aqrl(DisasContext *ctx, arg_lh_aqrl *a)
{
    REQUIRE_ZALASR(ctx);
    return gen_load_acquire(ctx, a, MO_SW);
}

static bool trans_lw_aqrl(DisasContext *ctx, arg_lw_aqrl *a)
{
    REQUIRE_ZALASR(ctx);
    return gen_load_acquire(ctx, a, MO_SL);
}

static bool trans_ld_aqrl(DisasContext *ctx, arg_ld_aqrl *a)
{
    REQUIRE_64BIT(ctx);
    REQUIRE_ZALASR(ctx);
    return gen_load_acquire(ctx, a, MO_UQ);
}

static bool gen_store_release(DisasContext *ctx, arg_sb_aqrl *a, MemOp memop)
{
    decode_save_opc(ctx, 0);

    TCGv addr = get_address(ctx, a->rs1, 0);
    TCGv data = get_gpr(ctx, a->rs2, EXT_NONE);
    TCGBar bar = (a->aq) ? TCG_BAR_LDAQ : 0;

    /* Check that RL is set, as this is mandatory */
    if (!a->rl) {
        return false;
    }

    /* Add a memory barrier implied by RL (mandatory) and AQ (optional) */
    tcg_gen_mb(TCG_MO_ALL | TCG_BAR_STRL | bar);

    gen_zalasr_access(ctx, data, addr, memop, true);

    /*
     * Zalasr annotations are always RCsc: per RVWMO Rule 7, the store
     * must also be ordered before any subsequent memory operation,
     * e.g. a load-acquire in a Store Buffering litmus test.  The
     * barrier above only orders previous memory ops before the store.
     */
    tcg_gen_mb(TCG_MO_ALL | TCG_BAR_SC);
    return true;
}

static bool trans_sb_aqrl(DisasContext *ctx, arg_sb_aqrl *a)
{
    REQUIRE_ZALASR(ctx);
    return gen_store_release(ctx, a, MO_SB);
}

static bool trans_sh_aqrl(DisasContext *ctx, arg_sh_aqrl *a)
{
    REQUIRE_ZALASR(ctx);
    return gen_store_release(ctx, a, MO_SW);
}

static bool trans_sw_aqrl(DisasContext *ctx, arg_sw_aqrl *a)
{
    REQUIRE_ZALASR(ctx);
    return gen_store_release(ctx, a, MO_SL);
}

static bool trans_sd_aqrl(DisasContext *ctx, arg_sd_aqrl *a)
{
    REQUIRE_64BIT(ctx);
    REQUIRE_ZALASR(ctx);
    return gen_store_release(ctx, a, MO_UQ);
}
