/*
 * PowerPC CPU initialization: embedded CPU SPR registration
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
#ifndef CPU_SPR_EMBEDDED_H
#define CPU_SPR_EMBEDDED_H

#include "cpu.h"

void register_BookE_sprs(CPUPPCState *env, uint64_t ivor_mask);
void register_BookE206_sprs(CPUPPCState *env, uint32_t mas_mask,
                            uint32_t *tlbncfg, uint32_t mmucfg);
void register_atb_sprs(CPUPPCState *env);
void register_440_sprs(CPUPPCState *env);
void register_40x_sprs(CPUPPCState *env);
void register_405_sprs(CPUPPCState *env);
void register_5xx_8xx_sprs(CPUPPCState *env);
void register_5xx_sprs(CPUPPCState *env);
void register_8xx_sprs(CPUPPCState *env);
void register_ppe42_sprs(CPUPPCState *env);

#if !defined(CONFIG_USER_ONLY)
static inline uint32_t register_tlbncfg(uint32_t assoc, uint32_t minsize,
                                   uint32_t maxsize, uint32_t flags,
                                   uint32_t nentries)
{
    return (assoc << TLBnCFG_ASSOC_SHIFT) |
           (minsize << TLBnCFG_MINSIZE_SHIFT) |
           (maxsize << TLBnCFG_MAXSIZE_SHIFT) |
           flags | nentries;
}
#endif /* !CONFIG_USER_ONLY */

#endif /* CPU_SPR_EMBEDDED_H */
