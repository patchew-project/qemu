/*
 * PowerPC CPU initialization: classic 32-bit Book3S SPR registration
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
#ifndef CPU_SPR_BOOK3S32_H
#define CPU_SPR_BOOK3S32_H

#include "cpu.h"

void register_745_sprs(CPUPPCState *env);
void register_755_sprs(CPUPPCState *env);
void register_7xx_sprs(CPUPPCState *env);
void register_604_sprs(CPUPPCState *env);
void register_604e_sprs(CPUPPCState *env);
void register_603_sprs(CPUPPCState *env);
void register_e300_sprs(CPUPPCState *env);
void register_G2_sprs(CPUPPCState *env);
void register_74xx_sprs(CPUPPCState *env);
void register_l3_ctrl(CPUPPCState *env);

#endif /* CPU_SPR_BOOK3S32_H */
