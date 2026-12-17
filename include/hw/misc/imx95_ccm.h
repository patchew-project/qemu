/*
 * i.MX 95 CCM IP block emulation code
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef IMX95_CCM_H
#define IMX95_CCM_H

#include "hw/misc/imx_ccm.h"
#include "qom/object.h"

#define IMX95_CCM_MEM_SIZE (0xbff4)
#define IMX95_CCM_CLK_ROOTS_MEM_SIZE (0x3d30 + 0x4)
#define IMX95_CCM_GPR_MEM_SIZE       (0x4cfc - 0x4800 + 0x4)
#define IMX95_CCM_OSCPLL_MEM_SIZE    (0x59b0 - 0x5000 + 0x4)
#define IMX95_CCM_LPCG_MEM_SIZE      (0xbff0 - 0x8000 + 0x4)

#define IMX95_CCM_CLK_ROOTS_MAX (123)
#define IMX95_CCM_GPR_MAX (16)
#define IMX95_CCM_OSCPLL_MAX (39)
#define IMX95_CCM_LPCG_MAX (256)

#define GPR_PRIVATE_BASE_OFFSET (0x400)

#define TYPE_IMX95_CCM "imx95.ccm"
OBJECT_DECLARE_SIMPLE_TYPE(IMX95CCMState, IMX95_CCM)

enum IMX95ClockRootRegisters {
    IMX95_CLOCK_ROOT_CONTROL = 0,
    IMX95_CLOCK_ROOT_STATUS  = 1,
    IMX95_CLOCK_ROOT_AUTHEN  = 2,
    IMX95_CLOCK_ROOT_MAX_REGS
};

enum IMX95GPRRegisters {
    IMX95_GPR_SHARED  = 0,
    IMX95_GPR_PRIVATE = 1,
    IMX95_GPR_MAX_REGS
};

enum IMX95OscPllRegisters {
    IMX95_OSCPLL_DIRECT      = 0,
    IMX95_OSCPLL_LPM_STATUS0 = 1,
    IMX95_OSCPLL_LPM_STATUS1 = 2,
    IMX95_OSCPLL_LPM0        = 4,
    IMX95_OSCPLL_LPM1        = 5,
    IMX95_OSCPLL_LPM_CUR     = 7,
    IMX95_OSCPLL_STATUS0     = 8,
    IMX95_OSCPLL_STATUS1     = 9,
    IMX95_OSCPLL_AUTHEN      = 12,
    IMX95_OSCPLL_MAX_REGS
};

enum IMX95LPCGRegisters {
    IMX95_LPCG_DIRECT      = 0,
    IMX95_LPCG_LPM_STATUS0 = 1,
    IMX95_LPCG_LPM_STATUS1 = 2,
    IMX95_LPCG_LPM0        = 4,
    IMX95_LPCG_LPM1        = 5,
    IMX95_LPCG_LPM_CUR     = 7,
    IMX95_LPCG_STATUS0     = 8,
    IMX95_LPCG_STATUS1     = 9,
    IMX95_LPCG_AUTHEN      = 12,
    IMX95_LPCG_MAX_REGS
};

struct IMX95CCMState {
    IMXCCMState parent_obj;

    MemoryRegion iomem;
    MemoryRegion clk_root_mem;
    MemoryRegion gpr_mem;
    MemoryRegion oscpll_mem;
    MemoryRegion lpcg_mem;

    uint32_t clk_root[IMX95_CLOCK_ROOT_MAX_REGS][IMX95_CCM_CLK_ROOTS_MAX];
    uint32_t gpr[IMX95_GPR_MAX_REGS][IMX95_CCM_GPR_MAX];
    uint32_t oscpll[IMX95_OSCPLL_MAX_REGS][IMX95_CCM_OSCPLL_MAX];
    uint32_t lpcg[IMX95_LPCG_MAX_REGS][IMX95_CCM_LPCG_MAX];
};

#endif /* IMX95_CCM_H */
