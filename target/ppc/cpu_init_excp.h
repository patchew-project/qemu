/*
 * PowerPC CPU initialization: exception vector initializers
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
#ifndef CPU_INIT_EXCP_H
#define CPU_INIT_EXCP_H

#include "cpu.h"

void init_excp_4xx(CPUPPCState *env);
void init_excp_ppe42(CPUPPCState *env);
void init_excp_MPC5xx(CPUPPCState *env);
void init_excp_MPC8xx(CPUPPCState *env);
void init_excp_G2(CPUPPCState *env);
void init_excp_e500(CPUPPCState *env, target_ulong ivpr_mask);
void init_excp_BookE(CPUPPCState *env);
void init_excp_603(CPUPPCState *env);
void init_excp_604(CPUPPCState *env);
void init_excp_7x0(CPUPPCState *env);
void init_excp_750cl(CPUPPCState *env);
void init_excp_750cx(CPUPPCState *env);
void init_excp_7x5(CPUPPCState *env);
void init_excp_7400(CPUPPCState *env);
void init_excp_7450(CPUPPCState *env);
#if defined(TARGET_PPC64)
void init_excp_970(CPUPPCState *env);
void init_excp_POWER7(CPUPPCState *env);
void init_excp_POWER8(CPUPPCState *env);
void init_excp_POWER9(CPUPPCState *env);
void init_excp_POWER10(CPUPPCState *env);
#endif

#endif /* CPU_INIT_EXCP_H */
