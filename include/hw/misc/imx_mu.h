/*
 * i.MX Messaging Unit (Mailbox)
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef IMX_MU_H
#define IMX_MU_H

#include "hw/core/sysbus.h"
#include "chardev/char-fe.h"
#include "qom/object.h"
#include "qemu/fifo32.h"

#define TYPE_IMX_MU "imx.mu"
OBJECT_DECLARE_SIMPLE_TYPE(IMXMUState, IMX_MU)

#define SHMEM_BYTES            (0x400)
#define SHMEM_PAYLOAD_BYTES    (0x400 - 7 * 4)
#define IMX_MU_xTR_MAX (4)
#define IMX_MU_xRR_MAX (4)

#define IMX_MU_CCR0_NMI BIT(0)
#define IMX_MU_CSSR0_NMIC BIT(0)

#define IMX_MU_CR_MUR   BIT(0)
#define IMX_MU_CR_MURIE BIT(1)

#define IMX_MU_SR_MURS  BIT(0)

#define IMX_MU_GCR_GIRn (0xf)
#define IMX_MU_GSR_GIRn (0xf)

#define IMX_MU_TSR_TEn  (0xf)
#define IMX_MU_RSR_RFn  (0xf)

enum imx_mu_xcr {
    IMX_MU_CR,
    IMX_MU_GIER,
    IMX_MU_GCR,
    IMX_MU_TCR,
    IMX_MU_RCR,
    IMX_MU_xCR_MAX
};

enum imx_mu_xsr {
    IMX_MU_SR,
    IMX_MU_GSR,
    IMX_MU_TSR,
    IMX_MU_RSR,
    IMX_MU_xSR_MAX
};

enum imx_mu_side {
    IMX_MU_SIDE_A,
    IMX_MU_SIDE_B,
    IMX_MU_N_SIDES
};

struct IMXMUState {
    /*< private >*/
    SysBusDevice parent_obj;

    /*< public >*/

    /* Container memory */
    MemoryRegion iomem[IMX_MU_N_SIDES];

    MemoryRegion reg_mem[IMX_MU_N_SIDES];

    /* 0x1000 shared between MUA and MUB */
    MemoryRegion shmem[IMX_MU_N_SIDES];

    struct mu_regs {
        uint32_t VER;
        uint32_t PAR;
        uint32_t CCR0;
        uint32_t CIER0;
        uint32_t CSSR0;
        uint32_t CSR0;
        uint32_t FCR;
        uint32_t FSR;
        uint32_t xTR[IMX_MU_xTR_MAX];
        uint32_t xRR[IMX_MU_xRR_MAX];
        uint32_t xSR[IMX_MU_xSR_MAX];
        uint32_t xCR[IMX_MU_xCR_MAX];
        uint32_t xBUF;
    } regs[IMX_MU_N_SIDES];

    uint8_t byte_shmem[SHMEM_BYTES];

    qemu_irq irq[IMX_MU_N_SIDES];
};

#endif
