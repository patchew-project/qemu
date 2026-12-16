/*
 * PowerPC CPU initialization: Book3S 64-bit SPR registration
 *
 *  Copyright (c) 2003-2007 Jocelyn Mayer
 *  Copyright 2011 Freescale Semiconductor, Inc.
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
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef CPU_SPR_BOOK3S64_H
#define CPU_SPR_BOOK3S64_H

#include "cpu.h"

#if defined(TARGET_PPC64)
void register_amr_sprs(CPUPPCState *env);
void register_iamr_sprs(CPUPPCState *env);
void register_970_hid_sprs(CPUPPCState *env);
void register_970_hior_sprs(CPUPPCState *env);
void register_book3s_ctrl_sprs(CPUPPCState *env);
void register_book3s_altivec_sprs(CPUPPCState *env);
void register_book3s_dbg_sprs(CPUPPCState *env);
void register_book3s_207_dbg_sprs(CPUPPCState *env);
void register_book3s_310_dbg_sprs(CPUPPCState *env);
void register_970_dbg_sprs(CPUPPCState *env);
void register_book3s_pmu_sup_sprs(CPUPPCState *env);
void register_book3s_pmu_user_sprs(CPUPPCState *env);
void register_970_pmu_sup_sprs(CPUPPCState *env);
void register_970_pmu_user_sprs(CPUPPCState *env);
void register_power8_pmu_sup_sprs(CPUPPCState *env);
void register_power8_pmu_user_sprs(CPUPPCState *env);
void register_power10_pmu_sup_sprs(CPUPPCState *env);
void register_power10_pmu_user_sprs(CPUPPCState *env);
void register_power5p_ear_sprs(CPUPPCState *env);
void register_power5p_tb_sprs(CPUPPCState *env);
void register_970_lpar_sprs(CPUPPCState *env);
void register_power5p_lpar_sprs(CPUPPCState *env);
void register_book3s_ids_sprs(CPUPPCState *env);
void register_rmor_sprs(CPUPPCState *env);
void register_power8_ids_sprs(CPUPPCState *env);
void register_book3s_purr_sprs(CPUPPCState *env);
void register_power6_dbg_sprs(CPUPPCState *env);
void register_power5p_common_sprs(CPUPPCState *env);
void register_power6_common_sprs(CPUPPCState *env);
void register_HEIR32_spr(CPUPPCState *env);
void register_HEIR64_spr(CPUPPCState *env);
void register_power7_common_sprs(CPUPPCState *env);
void register_power8_tce_address_control_sprs(CPUPPCState *env);
void register_power8_tm_sprs(CPUPPCState *env);
void register_power8_ebb_sprs(CPUPPCState *env);
void register_vtb_sprs(CPUPPCState *env);
void register_power8_fscr_sprs(CPUPPCState *env);
void register_power8_pspb_sprs(CPUPPCState *env);
void register_power8_dpdes_sprs(CPUPPCState *env);
void register_power8_ic_sprs(CPUPPCState *env);
void register_power9_book4_sprs(CPUPPCState *env);
void register_power8_book4_sprs(CPUPPCState *env);
void register_power7_book4_sprs(CPUPPCState *env);
void register_power8_rpr_sprs(CPUPPCState *env);
void register_power9_mmu_sprs(CPUPPCState *env);
void register_power10_hash_sprs(CPUPPCState *env);
void register_power10_dexcr_sprs(CPUPPCState *env);
void init_tcg_pmu_power8(CPUPPCState *env);
#endif /* defined(TARGET_PPC64) */

#endif /* CPU_SPR_BOOK3S64_H */
