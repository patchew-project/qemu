/*
 * Kendryte K230 System Control Boot (SYSCTL_BOOT) model
 *
 * Copyright (c) 2026 Junze Cao <caojunze424@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_K230_SYSCTL_BOOT_H
#define HW_MISC_K230_SYSCTL_BOOT_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_K230_SYSCTL_BOOT "riscv.k230.sysctl-boot"
OBJECT_DECLARE_SIMPLE_TYPE(K230SysctlBootState, K230_SYSCTL_BOOT)

/*
 * PLL0..PLL3 occupy 0x91102000..0x9110203f and belong to the CMU.
 * SYSCTL_BOOT registers start at offset 0x40 (0x91102040).
 */
#define K230_SYSCTL_BOOT_REG_OFFSET 0x40
#define K230_SYSCTL_BOOT_MMIO_SIZE  (0x1000 - K230_SYSCTL_BOOT_REG_OFFSET)

/*
 * K230 TRM Table 1-1: BOOT[1:0] hardware strapping modes exposed via
 * SOC_BOOT_CTL (offset 0x040) bits [1:0].
 */
typedef enum K230BootMode {
    K230_BOOT_MODE_NOR  = 0, /* SPI NorFlash */
    K230_BOOT_MODE_NAND = 1, /* SPI NandFlash */
    K230_BOOT_MODE_EMMC = 2, /* eMMC (SDIO0) */
    K230_BOOT_MODE_SD   = 3, /* SD Card (SDIO1) */
} K230BootMode;

struct K230SysctlBootState {
    /*< private >*/
    SysBusDevice parent_obj;

    /*< public >*/
    MemoryRegion mmio;

    /* Hardware strapping properties */
    uint32_t boot_mode;
    bool otp_bypass;

    /* Boot & global reset/sleep control registers */
    uint32_t soc_boot_ctl;    /* 0x040 */
    uint32_t soc_glb_rst;     /* 0x060 */
    uint32_t soc_rst_tim;     /* 0x064 */
    uint32_t soc_slp_tim;     /* 0x068 */
    uint32_t soc_slp_ctl;     /* 0x06c */
    uint32_t clk_stable_tim;  /* 0x070 */
    uint32_t cpu_wakeup_tim;  /* 0x074 */
    uint32_t soc_wakup_src;   /* 0x078 */
    uint32_t cpu_wakeup_cfg;  /* 0x07c */
    uint32_t timer_pause_ctl; /* 0x080 */

    /* Global power-domain interrupt status/enable registers (0x090..0x0b8) */
    uint32_t int0_raw;        /* 0x090 */
    uint32_t int0_en;         /* 0x094 */
    uint32_t int1_raw;        /* 0x0a0 */
    uint32_t int1_en;         /* 0x0a4 */
    uint32_t int2_raw;        /* 0x0b0 */
    uint32_t int2_en;         /* 0x0b4 */

    /* CPU hart reset vectors & sleep mask (0x100..0x118) */
    uint32_t cpu0_hart_rstvec; /* 0x100 */
    uint32_t cpu1_hart_rstvec; /* 0x104 */
    uint32_t soc_sleep_mask;   /* 0x118 */
};

#endif /* HW_MISC_K230_SYSCTL_BOOT_H */
