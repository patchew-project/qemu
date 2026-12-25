/*
 * Qualcomm QDSP6SS clock blocks
 *
 * Firmware brings the DSP's PLLs up by programming them, releasing reset,
 * selecting the RUN mode and then polling for lock; it then asks the root
 * clock generator to switch over to the new clock by setting UPDATE and
 * waiting for the hardware to clear it.  Neither the frequencies nor the
 * clock tree matter to the model: these devices only complete those
 * handshakes, and otherwise hold whatever is written to them.  The clock
 * controller of the newer DSPs has the PLL and the root clock generator of the
 * core in one window.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/resettable.h"
#include "hw/core/sysbus.h"
#include "hw/misc/qcom-qdsp6ss-clk.h"
#include "migration/vmstate.h"
#include "qemu/log.h"
#include "qom/object.h"

#define QCOM_CLK_REGS_SIZE 0x1000
#define QCOM_CLK_NUM_REGS (QCOM_CLK_REGS_SIZE / 4)

/* Lucid PLL registers */
#define PLL_MODE            0x00
#define PLL_OPMODE          0x38

#define PLL_MODE_OUTCTRL    BIT(0)
#define PLL_MODE_BYPASSNL   BIT(1)
#define PLL_MODE_RESET_N    BIT(2)
#define PLL_MODE_ACTIVE     BIT(30)
#define PLL_MODE_LOCK_DET   BIT(31)

#define PLL_OPMODE_MASK     0x7
#define PLL_OPMODE_RUN      0x1

/* RCG registers */
#define RCG_CMD             0x20
#define RCG_CFG             0x24

#define RCG_CMD_UPDATE      BIT(0)
#define RCG_CMD_ROOT_EN     BIT(1)
#define RCG_CMD_DIRTY_CFG   BIT(4)
#define RCG_CMD_ROOT_OFF    BIT(31)

typedef struct QcomClkRegsState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    uint32_t regs[QCOM_CLK_NUM_REGS];
} QcomClkRegsState;

#define TYPE_QCOM_CLK_REGS "qcom-clk-regs"
OBJECT_DECLARE_SIMPLE_TYPE(QcomClkRegsState, QCOM_CLK_REGS)

static uint64_t qcom_clk_read(void *opaque, hwaddr offset, unsigned size)
{
    QcomClkRegsState *s = opaque;

    return s->regs[offset / 4];
}

static void qcom_lucid_pll_write(void *opaque, hwaddr offset, uint64_t value,
                                 unsigned size)
{
    QcomClkRegsState *s = opaque;

    s->regs[offset / 4] = value;
    if (offset == PLL_MODE || offset == PLL_OPMODE) {
        uint32_t mode = s->regs[PLL_MODE / 4];
        uint32_t opmode = s->regs[PLL_OPMODE / 4];

        /* The PLL locks once it is out of reset and running */
        if ((mode & PLL_MODE_RESET_N) &&
            (opmode & PLL_OPMODE_MASK) == PLL_OPMODE_RUN) {
            mode |= PLL_MODE_LOCK_DET | PLL_MODE_ACTIVE;
        } else {
            mode &= ~(PLL_MODE_LOCK_DET | PLL_MODE_ACTIVE);
        }
        s->regs[PLL_MODE / 4] = mode;
    }
}

/* Writing the configuration makes it pending until the next update */
static void qcom_rcg_regs_write(uint32_t *regs, hwaddr offset, uint64_t value)
{
    uint32_t cmd = regs[RCG_CMD / 4];

    regs[offset / 4] = value;
    if (offset == RCG_CFG) {
        regs[RCG_CMD / 4] = cmd | RCG_CMD_DIRTY_CFG;
    } else if (offset == RCG_CMD) {
        /* The update completes at once; the root is on if it was enabled */
        if (value & RCG_CMD_UPDATE) {
            cmd &= ~RCG_CMD_DIRTY_CFG;
        }
        value &= ~(RCG_CMD_UPDATE | RCG_CMD_DIRTY_CFG | RCG_CMD_ROOT_OFF);
        value |= cmd & RCG_CMD_DIRTY_CFG;
        if (!(value & RCG_CMD_ROOT_EN)) {
            value |= RCG_CMD_ROOT_OFF;
        }
        regs[RCG_CMD / 4] = value;
    }
}

static void qcom_rcg_write(void *opaque, hwaddr offset, uint64_t value,
                           unsigned size)
{
    QcomClkRegsState *s = opaque;

    qcom_rcg_regs_write(s->regs, offset, value);
}

static const MemoryRegionOps qcom_lucid_pll_ops = {
    .read = qcom_clk_read,
    .write = qcom_lucid_pll_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static const MemoryRegionOps qcom_rcg_ops = {
    .read = qcom_clk_read,
    .write = qcom_rcg_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static void qcom_clk_realize(DeviceState *dev, const MemoryRegionOps *ops,
                             const char *name)
{
    QcomClkRegsState *s = QCOM_CLK_REGS(dev);

    memory_region_init_io(&s->iomem, OBJECT(dev), ops, s, name,
                          QCOM_CLK_REGS_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
}

static void qcom_lucid_pll_realize(DeviceState *dev, Error **errp)
{
    qcom_clk_realize(dev, &qcom_lucid_pll_ops, TYPE_QCOM_LUCID_PLL);
}

static void qcom_rcg_realize(DeviceState *dev, Error **errp)
{
    qcom_clk_realize(dev, &qcom_rcg_ops, TYPE_QCOM_RCG);
}

static void qcom_clk_reset_hold(Object *obj, ResetType type)
{
    QcomClkRegsState *s = QCOM_CLK_REGS(obj);

    memset(s->regs, 0, sizeof(s->regs));
}

static const VMStateDescription vmstate_qcom_clk = {
    .name = "qcom-qdsp6ss-clk",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(regs, QcomClkRegsState, QCOM_CLK_NUM_REGS),
        VMSTATE_END_OF_LIST()
    }
};

static void qcom_clk_regs_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->vmsd = &vmstate_qcom_clk;
    RESETTABLE_CLASS(oc)->phases.hold = qcom_clk_reset_hold;
}

static void qcom_lucid_pll_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = qcom_lucid_pll_realize;
    dc->desc = "Qualcomm Lucid alpha PLL";
}

static void qcom_rcg_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = qcom_rcg_realize;
    dc->desc = "Qualcomm root clock generator";
}

/*
 * The clock controller of a QDSP6SS that has the PLL and the root clock
 * generator of its core in one window: the PLL is at the start of it, and the
 * root clock generator and its branch clocks are 0x8000 after.  The PLL is of
 * the Lucid OLE or Taycan type, which have the same MODE, OPMODE and STATE
 * registers.
 */
#define Q6_CC_SIZE              0x10000
#define Q6_CC_PLL_OFFSET        0x0000
#define Q6_CC_RCG_OFFSET        0x8000

/* The PLL has its operating mode in the second register, and a state */
#define OLE_PLL_MODE                0x00
#define OLE_PLL_OPMODE              0x04
#define OLE_PLL_STATE               0x08

#define OLE_PLL_MODE_RESET_N        BIT(2)
#define OLE_PLL_MODE_PCAL_NOT_DONE  BIT(8)
#define OLE_PLL_MODE_ACK_LATCH      BIT(13)
#define OLE_PLL_MODE_LATCH_INPUT    BIT(14)
#define OLE_PLL_MODE_ENABLE_STATUS  BIT(29)
#define OLE_PLL_MODE_LOCK_DET_FINE  BIT(30)
#define OLE_PLL_MODE_LOCK_DET       BIT(31)

#define OLE_PLL_OPMODE_MASK         0x7
#define OLE_PLL_OPMODE_RUN          0x1

#define OLE_PLL_RESET_MODE          0x00000100
#define OLE_PLL_RESET_STATE         0x00000004

/* The branch clock of the core, in the registers of the RCG */
#define Q6_CC_CORE_CBCR             0x40

#define CBCR_CLK_ENABLE             BIT(0)
#define CBCR_CLK_OFF                BIT(31)

typedef struct QcomQ6CcState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    uint32_t pll[QCOM_CLK_NUM_REGS];
    uint32_t rcg[QCOM_CLK_NUM_REGS];
} QcomQ6CcState;

OBJECT_DECLARE_SIMPLE_TYPE(QcomQ6CcState, QCOM_Q6_CC)

static void qcom_q6_cc_pll_update(uint32_t *pll)
{
    uint32_t mode = pll[OLE_PLL_MODE / 4];
    uint32_t opmode = pll[OLE_PLL_OPMODE / 4];
    uint32_t locked = OLE_PLL_MODE_LOCK_DET | OLE_PLL_MODE_LOCK_DET_FINE |
                      OLE_PLL_MODE_ENABLE_STATUS;

    /* Taking the PLL out of reset calibrates it at once */
    if (mode & OLE_PLL_MODE_RESET_N) {
        mode &= ~OLE_PLL_MODE_PCAL_NOT_DONE;
    } else {
        mode |= OLE_PLL_MODE_PCAL_NOT_DONE;
    }
    if ((mode & OLE_PLL_MODE_RESET_N) &&
        (opmode & OLE_PLL_OPMODE_MASK) == OLE_PLL_OPMODE_RUN) {
        mode |= locked;
    } else {
        mode &= ~locked;
    }
    /* Latching the new inputs is acknowledged at once */
    if (mode & OLE_PLL_MODE_LATCH_INPUT) {
        mode |= OLE_PLL_MODE_ACK_LATCH;
    } else {
        mode &= ~OLE_PLL_MODE_ACK_LATCH;
    }
    pll[OLE_PLL_MODE / 4] = mode;
}

static bool qcom_q6_cc_in(hwaddr offset, hwaddr base)
{
    return offset >= base && offset < base + QCOM_CLK_REGS_SIZE;
}

static uint64_t qcom_q6_cc_read(void *opaque, hwaddr offset, unsigned size)
{
    QcomQ6CcState *s = opaque;

    if (qcom_q6_cc_in(offset, Q6_CC_PLL_OFFSET)) {
        return s->pll[(offset - Q6_CC_PLL_OFFSET) / 4];
    }
    if (qcom_q6_cc_in(offset, Q6_CC_RCG_OFFSET)) {
        return s->rcg[(offset - Q6_CC_RCG_OFFSET) / 4];
    }
    qemu_log_mask(LOG_UNIMP, "%s: read of unmodelled register 0x%"
                  HWADDR_PRIx "\n", TYPE_QCOM_Q6_CC, offset);
    return 0;
}

static void qcom_q6_cc_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    QcomQ6CcState *s = opaque;

    if (qcom_q6_cc_in(offset, Q6_CC_PLL_OFFSET)) {
        hwaddr reg = offset - Q6_CC_PLL_OFFSET;

        if (reg == OLE_PLL_STATE) {
            /* The state of the PLL is read only */
            qemu_log_mask(LOG_GUEST_ERROR, "%s: write of 0x%" PRIx64 " to "
                          "the read-only PLL state register\n",
                          TYPE_QCOM_Q6_CC, value);
            return;
        }
        s->pll[reg / 4] = value;
        if (reg == OLE_PLL_MODE || reg == OLE_PLL_OPMODE) {
            qcom_q6_cc_pll_update(s->pll);
        }
    } else if (qcom_q6_cc_in(offset, Q6_CC_RCG_OFFSET)) {
        hwaddr reg = offset - Q6_CC_RCG_OFFSET;

        qcom_rcg_regs_write(s->rcg, reg, value);
        if (reg == Q6_CC_CORE_CBCR) {
            /* The clock is off until it is enabled, and off again if not */
            s->rcg[reg / 4] &= ~CBCR_CLK_OFF;
            if (!(value & CBCR_CLK_ENABLE)) {
                s->rcg[reg / 4] |= CBCR_CLK_OFF;
            }
        }
    } else {
        qemu_log_mask(LOG_UNIMP, "%s: write of 0x%" PRIx64 " to unmodelled "
                      "register 0x%" HWADDR_PRIx " ignored\n",
                      TYPE_QCOM_Q6_CC, value, offset);
    }
}

static const MemoryRegionOps qcom_q6_cc_ops = {
    .read = qcom_q6_cc_read,
    .write = qcom_q6_cc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static void qcom_q6_cc_realize(DeviceState *dev, Error **errp)
{
    QcomQ6CcState *s = QCOM_Q6_CC(dev);

    memory_region_init_io(&s->iomem, OBJECT(dev), &qcom_q6_cc_ops, s,
                          TYPE_QCOM_Q6_CC, Q6_CC_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
}

static void qcom_q6_cc_reset_hold(Object *obj, ResetType type)
{
    QcomQ6CcState *s = QCOM_Q6_CC(obj);

    memset(s->pll, 0, sizeof(s->pll));
    memset(s->rcg, 0, sizeof(s->rcg));
    s->pll[OLE_PLL_MODE / 4] = OLE_PLL_RESET_MODE;
    s->pll[OLE_PLL_STATE / 4] = OLE_PLL_RESET_STATE;
    /* The core runs on its clock */
    s->rcg[Q6_CC_CORE_CBCR / 4] = CBCR_CLK_ENABLE;
}

static const VMStateDescription vmstate_qcom_q6_cc = {
    .name = "qcom-q6-cc",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(pll, QcomQ6CcState, QCOM_CLK_NUM_REGS),
        VMSTATE_UINT32_ARRAY(rcg, QcomQ6CcState, QCOM_CLK_NUM_REGS),
        VMSTATE_END_OF_LIST()
    }
};

static void qcom_q6_cc_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = qcom_q6_cc_realize;
    dc->vmsd = &vmstate_qcom_q6_cc;
    dc->desc = "Qualcomm QDSP6SS clock controller";
    RESETTABLE_CLASS(oc)->phases.hold = qcom_q6_cc_reset_hold;
}

static const TypeInfo qcom_qdsp6ss_clk_types[] = {
    {
        .name = TYPE_QCOM_CLK_REGS,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(QcomClkRegsState),
        .class_init = qcom_clk_regs_class_init,
        .abstract = true,
    },
    {
        .name = TYPE_QCOM_LUCID_PLL,
        .parent = TYPE_QCOM_CLK_REGS,
        .class_init = qcom_lucid_pll_class_init,
    },
    {
        .name = TYPE_QCOM_RCG,
        .parent = TYPE_QCOM_CLK_REGS,
        .class_init = qcom_rcg_class_init,
    },
    {
        .name = TYPE_QCOM_Q6_CC,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(QcomQ6CcState),
        .class_init = qcom_q6_cc_class_init,
    },
};

DEFINE_TYPES(qcom_qdsp6ss_clk_types)
