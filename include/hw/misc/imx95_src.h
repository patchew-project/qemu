/*
 * i.MX95 System Reset Controller
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef IMX95_SRC_H
#define IMX95_SRC_H

#include "hw/core/sysbus.h"
#include "qemu/bitops.h"
#include "qemu/timer.h"
#include "qom/object.h"

#define TYPE_IMX95_SRC "imx95.src"
OBJECT_DECLARE_SIMPLE_TYPE(IMX95SRCState, IMX95_SRC)

/* Register Fields */

/* AUTHEN CTRL */
#define AUTHEN_CTRL_LPM_MODE     BIT(2)

/* SLICE_SW_CTRL */
#define SLICE_SW_CTRL_PDN_SOFT   BIT(31)

/* FUNC STAT */
#define FUNC_STAT_PSW_STAT       BIT(0)
#define FUNC_STAT_RST_STAT       BIT(2)
#define FUNC_STAT_ISO_STAT       BIT(4)
#define FUNC_STAT_SSAR_STAT      BIT(8)
#define FUNC_STAT_A55_HDSK_STAT  BIT(10)
#define FUNC_STAT_MEM_STAT       BIT(12)
#define FUNC_STAT_SYSMAN_STAT    BIT(14)

enum IMX95PowerDomain {
    INVALID_DOMAIN = -1,
    ANA_DOMAIN,
    AON_DOMAIN,
    BBSM_DOMAIN,
    CAMERA_DOMAIN,
    CCMSRCGPC_DOMAIN,
    CORTEX_A55_CORE0_DOMAIN    = 5,
    CORTEX_A55_CORE1_DOMAIN,
    CORTEX_A55_CORE2_DOMAIN,
    CORTEX_A55_CORE3_DOMAIN,
    CORTEX_A55_CORE4_DOMAIN,
    CORTEX_A55_CORE5_DOMAIN,
    CORTEX_A55_PLATFORM_DOMAIN = 11,
    DRAM_DOMAIN,
    DISPLAY_DOMAIN,
    GPU_DOMAIN,
    HSIO_TOP_DOMAIN,
    HSIO_WAON_DOMAIN,
    CORTEX_M7_DOMAIN,
    NETC_DOMAIN,
    NOC_DOMAIN,
    NPU_DOMAIN,
    VPU_DOMAIN,
    WAKEUP_DOMAIN,
    MAX_DOMAINS
};

#define A55_CORE_COUNT (CORTEX_A55_PLATFORM_DOMAIN - CORTEX_A55_CORE0_DOMAIN)

enum IMX95Mem {
    AON_MEM,
    CAMERA_MEM,
    CORTEX_A55_CORE0_MEM,
    CORTEX_A55_CORE1_MEM,
    CORTEX_A55_CORE2_MEM,
    CORTEX_A55_CORE3_MEM,
    CORTEX_A55_CORE4_MEM,
    CORTEX_A55_CORE5_MEM,
    CORTEX_A55_PLATFORM_MEM0,
    CORTEX_A55_PLATFORM_MEM1,
    DRAM_MEM,
    DISPLAY_MEM,
    GPU_MEM,
    HSIO_MEM,
    CORTEX_M7_MEM,
    NETC_MEM,
    NOC_MEM0,
    NOC_MEM1,
    NPU_MEM,
    VPU_MEM,
    WAKEUP_MEM,
    MAX_MEM
};

enum IMX95SRCGeneralRegs {
    AUTHEN_CTRL                 = 0x04 / 4,
    SRTMR                       = 0x14 / 4,
    SRMASK                      = 0x18 / 4,
    SBMR1                       = 0x40 / 4,
    SBMR2                       = 0x44 / 4,
    SMRSR                       = 0x4C / 4,
    SRESR                       = 0x50 / 4,
    GPR1                        = 0x54 / 4,
    GPR2                        = 0x58 / 4,
    GPR3                        = 0x5C / 4,
    GPR4                        = 0x60 / 4,
    GPR5                        = 0x64 / 4,
    GPR6                        = 0x68 / 4,
    GPR7                        = 0x6C / 4,
    GPR8                        = 0x70 / 4,
    GPR9                        = 0x74 / 4,
    GPR10                       = 0x78 / 4,
    GPR11                       = 0x7C / 4,
    GPR12                       = 0x80 / 4,
    GPR13                       = 0x84 / 4,
    GPR14                       = 0x88 / 4,
    GPR15                       = 0x8C / 4,
    GPR16                       = 0x90 / 4,
    GPR17                       = 0x94 / 4,
    GPR18                       = 0x98 / 4,
    GPR19                       = 0x9C / 4,
    GPR20                       = 0x100 / 4,
    RESET_EVENT_SSAR_ACK_CTRL   = 0x108 / 4,
    A55_DENY_STAT               = 0x114 / 4,
    EVENT_RESET_SYSMAN_ACK_CTRL = 0x118 / 4,
    SRMR0                       = 0x120 / 4,
    SRMR1,
    SRMR2,
    SRMR3,
    SRMR4,
    SRMR5,
    SRMR6,
    SRMR7,
    SRMR8,
    SRMR9,
    SRMR10,
    SRMR11,
    SRMR12,
    SRMR13                      = 0x154 / 4,
    SRDR                        = 0x1C0 / 4,
    SMMU_OPERATIONAL_STAT       = 0x1C4 / 4,
    GEN_REGS_MAX
};

enum IMX95SRCPowerRegionRegs {
    PD_AUTHEN_CTRL       = 0x4 / 4,
    PD_LPM_SETTING0      = 0x10 / 4,
    PD_LPM_SETTING1      = 0x14 / 4,
    PD_LPM_SETTING2      = 0x18 / 4,
    PD_SLICE_SW_CTRL     = 0x20 / 4,
    PD_IRST_REQ_CTRL     = 0x24 / 4,
    PD_A55_HDSK_ACK_CTRL = 0x40 / 4,
    PD_A55_HDSK_ACK_STAT = 0x44 / 4,
    PD_SYSMAN_ACK_CTRL   = 0x48 / 4,
    PD_SYSMAN_ACK_STAT   = 0x4C / 4,
    PD_SSAR_ACK_CTRL     = 0x50 / 4,
    PD_SSAR_ACK_STAT     = 0x54 / 4,
    PD_PSW_ACK_CTRL0     = 0x80 / 4,
    PD_PSW_ACK_CTRL1     = 0x84 / 4,
    PD_PSW_ACK_STAT      = 0x88 / 4,
    PD_UPI_STAT0         = 0xA0 / 4,
    PD_UPI_STAT1         = 0xA4 / 4,
    PD_UPI_STAT2         = 0xA8 / 4,
    PD_UPI_STAT3         = 0xAC / 4,
    PD_FSM_STAT          = 0xB0 / 4,
    PD_FUNC_STAT         = 0xB4 / 4,
    PD_RSTR_STAT         = 0xB8 / 4,
    PR_REGS_MAX
};

enum IMX95SRCMemRegs {
    MEM_CTRL             = 0x04 / 4,
    MEM_STAT             = 0x18 / 4,
    MEM_REGS_MAX
};

typedef struct IMX95SRCBlock {
    IMX95SRCState *src;
    int index;
} IMX95SRCBlock;

struct IMX95SRCState {
    /* <private> */
    SysBusDevice parent_obj;

    /* <public> */
    MemoryRegion iomem;
    MemoryRegion gpr_mem;
    MemoryRegion pd_mem[MAX_DOMAINS];
    MemoryRegion mem_mem[MAX_MEM];
    IMX95SRCBlock pd_blk[MAX_DOMAINS];
    IMX95SRCBlock mem_blk[MAX_MEM];

    uint32_t gp_regs[GEN_REGS_MAX];
    uint32_t pd_regs[MAX_DOMAINS][PR_REGS_MAX];
    uint32_t mem_regs[MAX_MEM][MEM_REGS_MAX];

    uint32_t a55_cores;
    uint32_t a55_platform_obj_n;

    /*
     * CPU indexes computed on init
     */
    int first_a55_idx;
    int m33_idx;
    int m7_idx;

    /*
     * Property set from board init, pointing to BLKCTRL_AON_S addresses
     * that hold the CPU reset vectors (set beforehand by the SM)
     */
    uint64_t *a55_reset_vecs;

    /*
     * Link array set from board init, pointing to instances of the
     * HW modules that should be reinitialized on reboot of the
     * A55 platform.
     */
    DeviceState **a55_platform;
};

#endif /* IMX95_SRC_H */
