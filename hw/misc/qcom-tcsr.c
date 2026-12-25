/*
 * Qualcomm TCSR
 *
 * A mutex is free when it reads as 0, and a write of a non-zero owner takes
 * it if it is free.  Writing 0 releases it.  The other registers read as 0
 * and ignore writes.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/resettable.h"
#include "hw/core/sysbus.h"
#include "hw/misc/qcom-tcsr.h"
#include "migration/vmstate.h"
#include "qemu/bitops.h"
#include "qemu/log.h"

static int tcsr_mutex_index(QcomTcsrState *s, hwaddr offset)
{
    hwaddr rel = offset - s->mutex_base;

    if (offset < s->mutex_base ||
        rel >= QCOM_TCSR_NUM_MUTEXES * QCOM_TCSR_MUTEX_STRIDE ||
        rel % QCOM_TCSR_MUTEX_STRIDE) {
        return -1;
    }
    return rel / QCOM_TCSR_MUTEX_STRIDE;
}

static bool tcsr_is_tz_wonce(QcomTcsrState *s, hwaddr offset)
{
    return offset >= s->tz_wonce_base &&
           offset < s->tz_wonce_base + QCOM_TCSR_NUM_TZ_WONCE * 4;
}

static uint64_t qcom_tcsr_read(void *opaque, hwaddr offset, unsigned size)
{
    QcomTcsrState *s = opaque;
    int mutex = tcsr_mutex_index(s, offset);

    if (mutex >= 0) {
        return s->mutex[mutex];
    }
    if (tcsr_is_tz_wonce(s, offset)) {
        return s->tz_wonce[(offset - s->tz_wonce_base) / 4];
    }
    if (offset == s->soc_hw_version_offset) {
        return s->soc_hw_version;
    }
    if (offset == s->soc_hw_version_offset + QCOM_TCSR_SW_WONCE_OFFSET) {
        return s->sw_wonce_version;
    }
    qemu_log_mask(LOG_UNIMP, "%s: read of unmodelled register 0x%"
                  HWADDR_PRIx "\n", TYPE_QCOM_TCSR, offset);
    return 0;
}

static void qcom_tcsr_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    QcomTcsrState *s = opaque;
    int mutex = tcsr_mutex_index(s, offset);

    if (mutex >= 0) {
        value &= MAKE_64BIT_MASK(0, s->mutex_owner_bits);
        if (!value || !s->mutex[mutex]) {
            s->mutex[mutex] = value;
        }
    } else if (tcsr_is_tz_wonce(s, offset)) {
        /* Written once by the boot code, which the machine plays */
        return;
    } else if (offset == s->soc_hw_version_offset +
                          QCOM_TCSR_SW_WONCE_OFFSET) {
        if (!s->sw_wonce_version_locked) {
            s->sw_wonce_version = value;
            s->sw_wonce_version_locked = true;
        }
    } else {
        qemu_log_mask(LOG_UNIMP, "%s: write of 0x%" PRIx64 " to unmodelled "
                      "register 0x%" HWADDR_PRIx " ignored\n", TYPE_QCOM_TCSR,
                      value, offset);
    }
}

static const MemoryRegionOps qcom_tcsr_ops = {
    .read = qcom_tcsr_read,
    .write = qcom_tcsr_write,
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

static void qcom_tcsr_reset_hold(Object *obj, ResetType type)
{
    QcomTcsrState *s = QCOM_TCSR(obj);

    /* SW_WONCE_SOC_HW_VERSION starts as the hardware version */
    s->sw_wonce_version = s->soc_hw_version;
    s->sw_wonce_version_locked = false;
    memset(s->mutex, 0, sizeof(s->mutex));
    memset(s->tz_wonce, 0, sizeof(s->tz_wonce));
    for (int i = 0; i < ARRAY_SIZE(s->tz_wonce_init); i++) {
        s->tz_wonce[i] = s->tz_wonce_init[i];
    }
}

/* Whether the @size bytes of registers at @offset are in the window */
static bool tcsr_regs_fit(uint32_t offset, uint64_t size)
{
    return QEMU_IS_ALIGNED(offset, 4) && offset + size <= QCOM_TCSR_SIZE;
}

static void qcom_tcsr_realize(DeviceState *dev, Error **errp)
{
    QcomTcsrState *s = QCOM_TCSR(dev);

    if (s->mutex_owner_bits != 8 && s->mutex_owner_bits != 16) {
        error_setg(errp, "mutex-owner-bits must be 8 or 16");
        return;
    }
    if (!tcsr_regs_fit(s->mutex_base,
                       (QCOM_TCSR_NUM_MUTEXES - 1) * QCOM_TCSR_MUTEX_STRIDE +
                       4)) {
        error_setg(errp, "mutex-base 0x%" PRIx32 " is not a 4-byte aligned "
                   "offset with the mutexes in the window", s->mutex_base);
        return;
    }
    if (!tcsr_regs_fit(s->tz_wonce_base, QCOM_TCSR_NUM_TZ_WONCE * 4)) {
        error_setg(errp, "tz-wonce-base 0x%" PRIx32 " is not a 4-byte "
                   "aligned offset with the registers in the window",
                   s->tz_wonce_base);
        return;
    }
    if (!tcsr_regs_fit(s->soc_hw_version_offset,
                       QCOM_TCSR_SW_WONCE_OFFSET + 4)) {
        error_setg(errp, "soc-hw-version-offset 0x%" PRIx32 " is not a "
                   "4-byte aligned offset with the registers in the window",
                   s->soc_hw_version_offset);
        return;
    }
    memory_region_init_io(&s->iomem, OBJECT(dev), &qcom_tcsr_ops, s,
                          TYPE_QCOM_TCSR, QCOM_TCSR_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
}

static const Property qcom_tcsr_properties[] = {
    /* SOC_HW_VERSION: the family, the device, and the major and minor */
    DEFINE_PROP_UINT32("soc-hw-version", QcomTcsrState, soc_hw_version,
                       0),
    DEFINE_PROP_UINT32("mutex-owner-bits", QcomTcsrState, mutex_owner_bits,
                       16),
    DEFINE_PROP_UINT32("mutex-base", QcomTcsrState, mutex_base,
                       QCOM_TCSR_MUTEX_BASE),
    DEFINE_PROP_UINT32("soc-hw-version-offset", QcomTcsrState,
                       soc_hw_version_offset, QCOM_TCSR_SOC_HW_VERSION),
    DEFINE_PROP_UINT32("tz-wonce-base", QcomTcsrState, tz_wonce_base,
                       QCOM_TCSR_TZ_WONCE_BASE),
    DEFINE_PROP_UINT32("tz-wonce0", QcomTcsrState, tz_wonce_init[0], 0),
    DEFINE_PROP_UINT32("tz-wonce1", QcomTcsrState, tz_wonce_init[1], 0),
};

static const VMStateDescription vmstate_qcom_tcsr = {
    .name = "qcom-tcsr",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(sw_wonce_version, QcomTcsrState),
        VMSTATE_BOOL(sw_wonce_version_locked, QcomTcsrState),
        VMSTATE_UINT32_ARRAY(tz_wonce, QcomTcsrState,
                             QCOM_TCSR_NUM_TZ_WONCE),
        VMSTATE_UINT32_ARRAY(mutex, QcomTcsrState, QCOM_TCSR_NUM_MUTEXES),
        VMSTATE_END_OF_LIST()
    }
};

static void qcom_tcsr_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = qcom_tcsr_realize;
    dc->vmsd = &vmstate_qcom_tcsr;
    dc->desc = "Qualcomm TCSR";
    device_class_set_props(dc, qcom_tcsr_properties);
    RESETTABLE_CLASS(oc)->phases.hold = qcom_tcsr_reset_hold;
}

static const TypeInfo qcom_tcsr_info = {
    .name = TYPE_QCOM_TCSR,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(QcomTcsrState),
    .class_init = qcom_tcsr_class_init,
};

static void qcom_tcsr_register_types(void)
{
    type_register_static(&qcom_tcsr_info);
}

type_init(qcom_tcsr_register_types)
