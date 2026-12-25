/*
 * Qualcomm QDSP6SS public control registers
 *
 * The host writes the BOOT_PARAMS, which the DSP's boot code reads to find
 * its device tree.  The sequencers are always settled, and the registers that
 * firmware configures hold what is written.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/resettable.h"
#include "hw/core/sysbus.h"
#include "hw/misc/qcom-qdsp6ss-pub.h"
#include "migration/vmstate.h"
#include "qemu/log.h"
#include "qom/object.h"

#define PUB_NUM_REGS        (QCOM_QDSP6SS_PUB_SIZE / 4)

#define PUB_VERSION         0x000
#define PUB_BOOT_PARAMS     0x060
#define PUB_BOOT_CMD        0x404
#define PUB_BOOT_STATUS     0x408

#define PUB_BOOT_CMD_START  BIT(0)

/* Branch clocks: CLK_OFF follows CLK_ENABLE */
#define PUB_VEC_VU_CBCR     0x6b0
#define PUB_VEC_CORE_CBCR   0x6c0
#define PUB_CBCR_CLK_ENABLE BIT(0)
#define PUB_CBCR_CLK_OFF    BIT(31)

typedef struct QcomQdsp6ssPubReg {
    uint32_t offset;
    uint32_t reset;
    bool read_only;
} QcomQdsp6ssPubReg;

/* Registers that do not reset to zero, and read-only status registers */
static const QcomQdsp6ssPubReg pub_regs[] = {
    { PUB_VERSION, 0x00000000, true },
    { 0x01c, 0x00000003 },
    { 0x100, 0x00000000, true },
    { 0x104, 0x00000000, true },
    { 0x108, 0x00000000, true },
    { 0x10c, 0x00000000, true },
    { 0x110, 0x00000000, true },
    { 0x11c, 0x00000000, true },
    { 0x120, 0x00000000, true },
    { 0x408, 0x00000000, true },
    { 0x410, 0x00000002 },
    { 0x430, 0x007f007f },
    { 0x438, 0x001f001f, true },
    { 0x490, 0x0000003f, true },
    { 0x494, 0x0000003f, true },
    { 0x498, 0x00000000, true },
    { 0x49c, 0x0000003c, true },
    { 0x520, 0x00000003 },
    { 0x528, 0x00000000, true },
    { 0x530, 0x00030003 },
    { 0x538, 0x00000000, true },
    { 0x540, 0x00ff00ff },
    { 0x548, 0x00000000, true },
    { 0x550, 0x00030003 },
    { 0x558, 0x00000000, true },
    { 0x5a0, 0x00000001 },
    { 0x5a8, 0x00000000, true },
    { 0x5b0, 0x00000003 },
    { 0x5b8, 0x00000003, true },
    { PUB_VEC_VU_CBCR, 0x80000000 },
    { PUB_VEC_CORE_CBCR, 0x80000002 },
    { 0x800, 0x00000001 },
    { 0x804, 0x00000001, true },
    { 0x808, 0x00000001 },
    { 0x80c, 0x00000001, true },
    { 0x818, 0x00000001 },
    { 0x81c, 0x00000001, true },
    { 0x820, 0x00000001 },
    { 0x824, 0x00000003 },
    { 0x830, 0x00000000, true },
    { 0x838, 0x00000001 },
    { 0x83c, 0x00000001, true },
    { 0x840, 0x00000001 },
    { 0x844, 0x00000002 },
    { 0x2024, 0x00000014, true },
    { 0x2410, 0x00000001 },
    { 0x2418, 0x00000000, true },
};

/* Enable registers, and the status that follows each */
static const struct {
    hwaddr ctl;
    hwaddr status;
} pub_ctl_status[] = {
    { 0x800, 0x804 },   /* DPM_CTL, DPM_STOP_STATUS */
    { 0x808, 0x80c },   /* HMX_DPM_CTL, HMX_DPM_STOP_STATUS */
    { 0x818, 0x81c },   /* LMH_CTL, LMH_STATUS */
    { 0x838, 0x83c },   /* HMX_LMH_CTL, HMX_LMH_STATUS */
};

/*
 * MEM_CMD applies MEM_CFG to the cores (bit 0) and the peripherals (bit 1) of
 * the memories, and MEM_STATUS shows the banks that are on.
 */
#define PUB_MEM_CFG             0x430
#define PUB_MEM_CMD             0x434
#define PUB_MEM_STATUS          0x438
#define PUB_MEM_CMD_CORE        BIT(0)
#define PUB_MEM_CMD_PERIPH      BIT(1)
#define PUB_MEM_CORE_MASK       0x0000001f
#define PUB_MEM_PERIPH_MASK     0x001f0000

typedef struct QcomQdsp6ssPubState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    uint32_t regs[PUB_NUM_REGS];
    uint32_t boot_params[QCOM_QDSP6SS_PUB_NUM_BOOT_PARAMS];
    uint32_t version;
} QcomQdsp6ssPubState;

OBJECT_DECLARE_SIMPLE_TYPE(QcomQdsp6ssPubState, QCOM_QDSP6SS_PUB)

static bool pub_reg_is_read_only(hwaddr offset)
{
    for (int i = 0; i < ARRAY_SIZE(pub_regs); i++) {
        if (pub_regs[i].offset == offset) {
            return pub_regs[i].read_only;
        }
    }
    return false;
}

static uint64_t qcom_qdsp6ss_pub_read(void *opaque, hwaddr offset,
                                      unsigned size)
{
    QcomQdsp6ssPubState *s = opaque;

    return s->regs[offset / 4];
}

static void qcom_qdsp6ss_pub_write(void *opaque, hwaddr offset,
                                   uint64_t value, unsigned size)
{
    QcomQdsp6ssPubState *s = opaque;

    if (pub_reg_is_read_only(offset)) {
        qemu_log_mask(LOG_GUEST_ERROR, "qcom-qdsp6ss-pub: write of 0x%" PRIx64
                      " to read-only offset 0x%" HWADDR_PRIx "\n", value,
                      offset);
        return;
    }
    s->regs[offset / 4] = value;

    if (offset == PUB_VEC_VU_CBCR || offset == PUB_VEC_CORE_CBCR) {
        /* The clock is off until it is enabled, and off again if it is not */
        s->regs[offset / 4] &= ~PUB_CBCR_CLK_OFF;
        if (!(value & PUB_CBCR_CLK_ENABLE)) {
            s->regs[offset / 4] |= PUB_CBCR_CLK_OFF;
        }
    }

    for (int i = 0; i < ARRAY_SIZE(pub_ctl_status); i++) {
        if (offset == pub_ctl_status[i].ctl) {
            s->regs[pub_ctl_status[i].status / 4] = value & 1;
        }
    }
    if (offset == PUB_MEM_CMD) {
        uint32_t mask = 0;

        if (value & PUB_MEM_CMD_CORE) {
            mask |= PUB_MEM_CORE_MASK;
        }
        if (value & PUB_MEM_CMD_PERIPH) {
            mask |= PUB_MEM_PERIPH_MASK;
        }
        s->regs[PUB_MEM_STATUS / 4] &= ~mask;
        s->regs[PUB_MEM_STATUS / 4] |= s->regs[PUB_MEM_CFG / 4] & mask;
    }
    if (offset == PUB_BOOT_CMD) {
        /* The boot sequence completes at once */
        s->regs[PUB_BOOT_STATUS / 4] = value & PUB_BOOT_CMD_START;
    }
}

static const MemoryRegionOps qcom_qdsp6ss_pub_ops = {
    .read = qcom_qdsp6ss_pub_read,
    .write = qcom_qdsp6ss_pub_write,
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

static void qcom_qdsp6ss_pub_reset_hold(Object *obj, ResetType type)
{
    QcomQdsp6ssPubState *s = QCOM_QDSP6SS_PUB(obj);

    memset(s->regs, 0, sizeof(s->regs));
    for (int i = 0; i < ARRAY_SIZE(pub_regs); i++) {
        s->regs[pub_regs[i].offset / 4] = pub_regs[i].reset;
    }
    s->regs[PUB_VERSION / 4] = s->version;
    for (int i = 0; i < QCOM_QDSP6SS_PUB_NUM_BOOT_PARAMS; i++) {
        s->regs[PUB_BOOT_PARAMS / 4 + i] = s->boot_params[i];
    }
}

static void qcom_qdsp6ss_pub_realize(DeviceState *dev, Error **errp)
{
    QcomQdsp6ssPubState *s = QCOM_QDSP6SS_PUB(dev);

    memory_region_init_io(&s->iomem, OBJECT(dev), &qcom_qdsp6ss_pub_ops, s,
                          TYPE_QCOM_QDSP6SS_PUB, QCOM_QDSP6SS_PUB_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
}

static const Property qcom_qdsp6ss_pub_properties[] = {
    /* The hardware version differs between the SoCs: the machine sets it */
    DEFINE_PROP_UINT32("version", QcomQdsp6ssPubState, version, 0),
    DEFINE_PROP_UINT32("boot-params0", QcomQdsp6ssPubState, boot_params[0], 0),
    DEFINE_PROP_UINT32("boot-params1", QcomQdsp6ssPubState, boot_params[1], 0),
    DEFINE_PROP_UINT32("boot-params2", QcomQdsp6ssPubState, boot_params[2], 0),
    DEFINE_PROP_UINT32("boot-params3", QcomQdsp6ssPubState, boot_params[3], 0),
    DEFINE_PROP_UINT32("boot-params4", QcomQdsp6ssPubState, boot_params[4], 0),
    DEFINE_PROP_UINT32("boot-params5", QcomQdsp6ssPubState, boot_params[5], 0),
};

static const VMStateDescription vmstate_qcom_qdsp6ss_pub = {
    .name = "qcom-qdsp6ss-pub",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(regs, QcomQdsp6ssPubState, PUB_NUM_REGS),
        VMSTATE_END_OF_LIST()
    }
};

static void qcom_qdsp6ss_pub_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = qcom_qdsp6ss_pub_realize;
    dc->vmsd = &vmstate_qcom_qdsp6ss_pub;
    dc->desc = "Qualcomm QDSP6SS public control registers";
    device_class_set_props(dc, qcom_qdsp6ss_pub_properties);
    RESETTABLE_CLASS(oc)->phases.hold = qcom_qdsp6ss_pub_reset_hold;
}

static const TypeInfo qcom_qdsp6ss_pub_info = {
    .name = TYPE_QCOM_QDSP6SS_PUB,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(QcomQdsp6ssPubState),
    .class_init = qcom_qdsp6ss_pub_class_init,
};

static void qcom_qdsp6ss_pub_register_types(void)
{
    type_register_static(&qcom_qdsp6ss_pub_info);
}

type_init(qcom_qdsp6ss_pub_register_types)
