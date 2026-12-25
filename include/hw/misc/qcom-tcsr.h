/*
 * Qualcomm TCSR: the SoC version, the write-once registers that the boot code
 * leaves for the firmware, and the mutexes.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_QCOM_TCSR_H
#define HW_MISC_QCOM_TCSR_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_QCOM_TCSR "qcom-tcsr"
OBJECT_DECLARE_SIMPLE_TYPE(QcomTcsrState, QCOM_TCSR)

#define QCOM_TCSR_SIZE              0x100000
#define QCOM_TCSR_NUM_TZ_WONCE      16

/*
 * Offsets from the base of the window, in the layout of most SoCs.  The
 * "mutex-base", "soc-hw-version-offset" and "tz-wonce-base" properties move
 * them.
 */
#define QCOM_TCSR_MUTEX_BASE        0x40000
#define QCOM_TCSR_MUTEX_STRIDE      0x1000
#define QCOM_TCSR_NUM_MUTEXES       32
#define QCOM_TCSR_SOC_HW_VERSION    0xc8000
/* SW_WONCE_SOC_HW_VERSION is this far after SOC_HW_VERSION */
#define QCOM_TCSR_SW_WONCE_OFFSET   0x8
#define QCOM_TCSR_TZ_WONCE_BASE     0xd4000

struct QcomTcsrState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    uint32_t soc_hw_version;
    uint32_t mutex_base;
    /* Width of the owner of a mutex: 8 bits in older SoCs, 16 in newer */
    uint32_t mutex_owner_bits;
    uint32_t soc_hw_version_offset;
    uint32_t tz_wonce_base;
    uint32_t sw_wonce_version;
    bool sw_wonce_version_locked;
    uint32_t tz_wonce[QCOM_TCSR_NUM_TZ_WONCE];
    uint32_t mutex[QCOM_TCSR_NUM_MUTEXES];
    /* First TZ_WONCE registers, as the boot code leaves them */
    uint32_t tz_wonce_init[2];
};

#endif /* HW_MISC_QCOM_TCSR_H */
