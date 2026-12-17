/*
 * i.MX95 ANALOG IP block emulation code
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef IMX95_ANALOG_H
#define IMX95_ANALOG_H

#include "qom/object.h"
#include "hw/core/sysbus.h"

#define GET_ANALOG_REG(offset) \
        (((offset) & 0xFF) >> 2)

#define SET_MSK BIT(0)
#define CLR_MSK BIT(1)
#define TOG_MSK (BIT(0) | BIT(1))

/* PLL CTRL register fields */
#define PLL_CTRL_POWERUP        BIT(0)
#define PLL_CTRL_CLKMUX_EN      BIT(1)
#define PLL_CTRL_CLKMUX_BYPASS  BIT(2)
#define PLL_CTRL_SPREADCTL      BIT(8)
#define PLL_CTRL_HW_CTRL_SEL    BIT(16)
#define PLL_CTRL_LOCK_BYPASS    BIT(31)

/* PLL STATUS register fields */
#define PLL_STATUS_PLL_LOCK     BIT(0)
#define PLL_STATUS_ANA_MFN      (~(BIT(0) | BIT(1)))

/* DFS CTRL */
#define DFS_CTRL_ENABLE         BIT(31)
#define DFS_CTRL_CLKOUT_EN      BIT(30)
#define DFS_CTRL_CLKOUT_DIV2_EN BIT(29)
#define DFS_CTRL_BYPASS_EN      BIT(23)

/* DFS STATUS */
#define DFS_STATUS_OK           BIT(0)

/* NUMERATOR */
#define NUMERATOR_MFN      (~(BIT(0) | BIT(1)))

enum IMX95AnalogRegisters {
    CTRL = 0x0 / 4,
    CTRL_SET = 0x4 / 4,
    CTRL_CLR = 0x8 / 4,
    CTRL_TOG = 0xC / 4,
    SPREAD_SPECTRUM = 0x30 / 4,
    SPREAD_SPECTRUM_SET = 0x34 / 4,
    SPREAD_SPECTRUM_CLR = 0x38 / 4,
    SPREAD_SPECTRUM_TOG = 0x3C / 4,
    NUMERATOR = 0x40 / 4,
    NUMERATOR_SET = 0x44 / 4,
    NUMERATOR_CLR = 0x48 / 4,
    NUMERATOR_TOG = 0x4C / 4,
    DENOMINATOR   = 0x50 / 4,
    DENOMINATOR_SET = 0x54 / 4,
    DENOMINATOR_CLR = 0x58 / 4,
    DENOMINATOR_TOG = 0x5C / 4,
    DIV = 0x60 / 4,
    DIV_SET = 0x64 / 4,
    DIV_CLR = 0x68 / 4,
    DIV_TOG = 0x6C / 4,
    DFS_CTRL_0 = 0x70 / 4,
    DFS_CTRL_0_SET = 0x74 / 4,
    DFS_CTRL_0_CLR = 0x78 / 4,
    DFS_CTRL_0_TOG = 0x7C / 4,
    DFS_DIV_0 = 0x80 / 4,
    DFS_DIV_0_SET = 0x84 / 4,
    DFS_DIV_0_CLR = 0x88 / 4,
    DFS_DIV_0_TOG = 0x8C / 4,
    DFS_CTRL_1 = 0x90 / 4,
    DFS_CTRL_1_SET = 0x94 / 4,
    DFS_CTRL_1_CLR = 0x98 / 4,
    DFS_CTRL_1_TOG = 0x9C / 4,
    DFS_DIV_1 = 0xA0 / 4,
    DFS_DIV_1_SET = 0xA4 / 4,
    DFS_DIV_1_CLR = 0xA8 / 4,
    DFS_DIV_1_TOG = 0xAC / 4,
    DFS_CTRL_2 = 0xB0 / 4,
    DFS_CTRL_2_SET = 0xB4 / 4,
    DFS_CTRL_2_CLR = 0xB8 / 4,
    DFS_CTRL_2_TOG = 0xBC / 4,
    DFS_DIV_2 = 0xC0 / 4,
    DFS_DIV_2_SET = 0xC4 / 4,
    DFS_DIV_2_CLR = 0xC8 / 4,
    DFS_DIV_2_TOG = 0xCC / 4,
    DFS_CTRL_3 = 0xD0 / 4,
    DFS_CTRL_3_SET = 0xD4 / 4,
    DFS_CTRL_3_CLR = 0xD8 / 4,
    DFS_CTRL_3_TOG = 0xDC / 4,
    DFS_DIV_3 = 0xE0 / 4,
    DFS_DIV_3_SET = 0xE4 / 4,
    DFS_DIV_3_CLR = 0xE8 / 4,
    DFS_DIV_3_TOG = 0xEC / 4,
    PLL_STATUS = 0xF0 / 4,
    DFS_STATUS = 0xF4 / 4,
    ANALOG_REG_MAX = 0xF8 / 4
};

enum IMX95AnalogPLLs {
    PLL1_SYS       = 0x0,
    PLL1_AUDIO     = 0x1,
    PLL2_AUDIO     = 0x2,
    PLL1_VIDEO     = 0x3,
    PLL1_ARM       = 0x4,
    PLL1_DRAM      = 0x5,
    PLL1_HSIO      = 0x6,
    PLL1_DISPLAY   = 0x7,
    PLL_MAX
};

#define TYPE_IMX95_ANALOG "imx95.analog"
OBJECT_DECLARE_SIMPLE_TYPE(IMX95AnalogState, IMX95_ANALOG)

typedef struct IMX95AnalogBlock {
    IMX95AnalogState *state;
    int index;
} IMX95AnalogBlock;

struct IMX95AnalogState {
    SysBusDevice parent_obj;

    struct {
        MemoryRegion container;
        MemoryRegion pll[PLL_MAX];
        MemoryRegion ram;
    } mmio;

    IMX95AnalogBlock pll_blk[PLL_MAX];
    uint32_t plls[PLL_MAX][ANALOG_REG_MAX];
};

#endif /* IMX95_ANALOG_H */
