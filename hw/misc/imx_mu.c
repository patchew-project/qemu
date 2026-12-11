/*
 * i.MX Messaging Unit (Mailbox)
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/misc/imx_mu.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-properties-system.h"
#include "target/arm/arm-powerctl.h"
#include "migration/vmstate.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/fifo32.h"
#include "trace.h"

#define MU_REG_N_BYTES (4)
#define MU_REG(addr, reg_name, side) \
        [addr / MU_REG_N_BYTES] = &s->regs[side].reg_name

#define GET_OTHER_SIDE(curr_side) (IMX_MU_N_SIDES - curr_side - 1)

struct scmi_shared_mem {
    uint32_t reserved;
#define CHAN_FREE BIT(0)
#define CHAN_BUSY (0)
    uint32_t channel_status;
    uint32_t reserved_2[2];
    uint32_t flags;
    uint32_t length;
    uint32_t msg_header;
    uint32_t msg_payload[SHMEM_PAYLOAD_BYTES / 4];
};

static const VMStateDescription vmstate_imx_mu = {
    .name = TYPE_IMX_MU,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_END_OF_LIST()
    },
};

static void generate_irq(IMXMUState *s, enum imx_mu_side side)
{
    enum imx_mu_side other_side = GET_OTHER_SIDE(side);

    /* Keep only the enabled irqs for this side */
    s->regs[other_side].xCR[IMX_MU_GCR] &= s->regs[side].xCR[IMX_MU_GIER];
    s->regs[side].xSR[IMX_MU_RSR] &= s->regs[side].xCR[IMX_MU_RCR];
    s->regs[side].xSR[IMX_MU_TSR] &= s->regs[side].xCR[IMX_MU_TCR];

    /* Mark the pending interrupts */
    s->regs[side].xSR[IMX_MU_GSR] = s->regs[other_side].xCR[IMX_MU_GCR];

    /* No irqs pending */
    if (!s->regs[side].xSR[IMX_MU_GSR] &&
        !(s->regs[side].xSR[IMX_MU_RSR] & IMX_MU_RSR_RFn) &&
        !(s->regs[side].xSR[IMX_MU_TSR] & IMX_MU_TSR_TEn) &&
        !(s->regs[other_side].CCR0 & IMX_MU_CCR0_NMI)) {
        return;
    }

    trace_imx_mu_irq_raise(side ? "B" : "A");
    qemu_set_irq(s->irq[side], 1);
}

static void lower_irq(IMXMUState *s, enum imx_mu_side side)
{
    enum imx_mu_side other_side = GET_OTHER_SIDE(side);

    /* Clear interrupt request from the other side */
    s->regs[other_side].xCR[IMX_MU_GCR] &= ~(s->regs[side].xSR[IMX_MU_GSR]);

    /* GSR mirrors the other side's GCR */
    s->regs[side].xSR[IMX_MU_GSR] = s->regs[other_side].xCR[IMX_MU_GCR];

    /* There are still irqs pending on this side */
    if (s->regs[side].xSR[IMX_MU_GSR] ||
        s->regs[side].xSR[IMX_MU_RSR] ||
        s->regs[side].xSR[IMX_MU_TSR] ||
        (s->regs[other_side].CCR0 & IMX_MU_CCR0_NMI)) {
        return;
    }

    trace_imx_mu_irq_lower(side ? "B" : "A");
    qemu_set_irq(s->irq[side], 0);
}

static void imx_mu_regs_reset_side(IMXMUState *s, enum imx_mu_side side)
{
    int i;

    s->regs[side].VER = 0x0309000F;
    s->regs[side].PAR = 0x03040404;

    for (i = 0; i < IMX_MU_xTR_MAX; i++) {
        s->regs[side].xTR[i] = 0x0;
    }

    for (i = 0; i < IMX_MU_xRR_MAX; i++) {
        s->regs[side].xRR[i] = 0x0;
    }

    s->regs[side].xSR[IMX_MU_SR] = 0x0;
    s->regs[side].CCR0 = 0x14;
    s->regs[side].CIER0 = 0x0;
    s->regs[side].CSSR0 = 0x0;
    s->regs[side].CSR0 = 0x0;
    s->regs[side].xSR[IMX_MU_GSR] = 0x0;
    s->regs[side].xSR[IMX_MU_TSR] = 0xF;
    s->regs[side].xSR[IMX_MU_RSR] = 0x0;
    s->regs[side].xCR[IMX_MU_CR] = 0x0;
    s->regs[side].xCR[IMX_MU_GIER] = 0x0;
    s->regs[side].xCR[IMX_MU_GCR] = 0x0;
    s->regs[side].xCR[IMX_MU_TCR] = 0x0;
    s->regs[side].xCR[IMX_MU_RCR] = 0x0;
}

static void imx_mu_regs_reset(IMXMUState *s)
{
    int i;

    for (i = IMX_MU_SIDE_A; i < IMX_MU_N_SIDES; i++) {
        imx_mu_regs_reset_side(s, i);
    }

    memset(s->byte_shmem, 0x0, sizeof(s->byte_shmem));
}

static void imx_mu_reset(IMXMUState *s)
{
    imx_mu_regs_reset(s);

    ((struct scmi_shared_mem *)s->byte_shmem)->channel_status = CHAN_FREE;
}

static void imx_mu_reset_at_boot(DeviceState *dev)
{
    IMXMUState *s = IMX_MU(dev);

    imx_mu_reset(s);
}

static uint64_t imx_mu_reg_read_common(void *opaque, hwaddr offset,
                                       unsigned size, enum imx_mu_side side)
{
    IMXMUState *s = (IMXMUState *)opaque;
    enum imx_mu_side other_side = GET_OTHER_SIDE(side);
    uint64_t value = 0;
    const uint32_t *ptr;

    const uint32_t * const imx95_mu_offset_map[] = {
        MU_REG(0x0,    VER, side),
        MU_REG(0x4,    PAR, side),
        MU_REG(0x8,    xCR[IMX_MU_CR], side),
        MU_REG(0xC,    xSR[IMX_MU_SR], side),
        MU_REG(0x10,   CCR0,  side),
        MU_REG(0x14,   CIER0, side),
        MU_REG(0x18,   CSSR0, side),
        MU_REG(0x1C,   CSR0,  side),
        MU_REG(0x100,  FCR,   side),
        MU_REG(0x104,  FSR,   side),
        MU_REG(0x110,  xCR[IMX_MU_GIER], side),
        MU_REG(0x114,  xCR[IMX_MU_GCR],  side),
        MU_REG(0x118,  xSR[IMX_MU_GSR],  side),
        MU_REG(0x120,  xCR[IMX_MU_TCR],  side),
        MU_REG(0x124,  xSR[IMX_MU_TSR],  side),
        MU_REG(0x128,  xCR[IMX_MU_RCR],  side),
        MU_REG(0x12C,  xSR[IMX_MU_RSR],  side),
        MU_REG(0x200,  xTR[0], side),
        MU_REG(0x204,  xTR[1], side),
        MU_REG(0x208,  xTR[2], side),
        MU_REG(0x20C,  xTR[3], side),
        MU_REG(0x280,  xRR[0], side),
        MU_REG(0x284,  xRR[1], side),
        MU_REG(0x288,  xRR[2], side),
        MU_REG(0x28C,  xRR[3], side),
        MU_REG(0x8000, xBUF,   side),
    };

    ptr = imx95_mu_offset_map[offset >> 2];

    if (ptr) {
        value = *ptr;
    }

    /* RRn registers */
    if ((offset & 0xfff0) == 0x280) {
        uint8_t idx = (offset & 0xf) >> 2;

        s->regs[other_side].xSR[IMX_MU_TSR] |= BIT(idx);
        s->regs[side].xSR[IMX_MU_RSR] &= ~BIT(idx);
        generate_irq(s, other_side);
    }

    trace_imx_mu_reg_read(side ? "B" : "A", offset, value);

    return value;
}

static void imx_mu_reg_write_common(void *opaque, hwaddr offset,
                                    uint64_t value, unsigned size,
                                    enum imx_mu_side side)
{
    IMXMUState *s = (IMXMUState *)opaque;
    enum imx_mu_side other_side = GET_OTHER_SIDE(side);

    uint32_t *ptr;
    uint32_t * const imx95_mu_offset_map[] = {
        MU_REG(0x8,    xCR[IMX_MU_CR], side),
        MU_REG(0xC,    xSR[IMX_MU_SR], side),
        MU_REG(0x10,   CCR0,  side),
        MU_REG(0x14,   CIER0, side),
        MU_REG(0x18,   CSSR0, side),
        MU_REG(0x100,  FCR,   side),
        MU_REG(0x110,  xCR[IMX_MU_GIER], side),
        MU_REG(0x114,  xCR[IMX_MU_GCR],  side),
        MU_REG(0x118,  xSR[IMX_MU_GSR],  side),
        MU_REG(0x120,  xCR[IMX_MU_TCR],  side),
        MU_REG(0x128,  xCR[IMX_MU_RCR],  side),
        MU_REG(0x200,  xTR[0], side),
        MU_REG(0x204,  xTR[1], side),
        MU_REG(0x208,  xTR[2], side),
        MU_REG(0x20C,  xTR[3], side),
        MU_REG(0x8000, xBUF,   side),
    };

    trace_imx_mu_reg_write(side ? "B" : "A", offset, value);

    ptr = imx95_mu_offset_map[offset >> 2];

    if (!ptr) {
        return;
    }

    *ptr = value & UINT32_MAX;

    s->regs[other_side].FSR = s->regs[side].FCR;

    /* Check for reset */
    if (s->regs[side].xCR[IMX_MU_CR] & IMX_MU_CR_MUR) {
        imx_mu_reset(s);
        return;
    }

    /* TRn registers */
    if ((offset & 0xff00) == 0x200) {
        uint8_t idx = (offset & 0xf) >> 2;
        s->regs[other_side].xRR[idx] = s->regs[side].xTR[idx];

        s->regs[side].xSR[IMX_MU_TSR] &= ~BIT(idx);
        s->regs[other_side].xSR[IMX_MU_RSR] |= BIT(idx);
        generate_irq(s, other_side);
        return;
    }

    /* Setting GIPn clears the interrupt */
    if (s->regs[side].xSR[IMX_MU_GSR] & IMX_MU_GSR_GIRn) {
        lower_irq(s, side);
        return;
    }

    /* Raise interrupt */
    if (s->regs[side].xCR[IMX_MU_GCR] & IMX_MU_GCR_GIRn) {
        generate_irq(s, other_side);
        return;
    }

    /* Clear NMI on current side */
    if (s->regs[side].CSSR0 & IMX_MU_CSSR0_NMIC) {
        s->regs[other_side].CCR0 &= ~IMX_MU_CCR0_NMI;
        s->regs[side].CSSR0 &= ~IMX_MU_CSSR0_NMIC;
        lower_irq(s, side);
        return;
    }

    /* Issue NMI to other side */
    if (s->regs[side].CCR0 & IMX_MU_CCR0_NMI) {
        generate_irq(s, other_side);
        return;
    }
}


static uint64_t imx_mu_a_reg_read(void *opaque, hwaddr offset,
                                  unsigned size)
{
    return imx_mu_reg_read_common(opaque, offset, size, IMX_MU_SIDE_A);
}

static uint64_t imx_mu_b_reg_read(void *opaque, hwaddr offset,
                                  unsigned size)
{
    return imx_mu_reg_read_common(opaque, offset, size, IMX_MU_SIDE_B);
}

static void imx_mu_a_reg_write(void *opaque, hwaddr offset,
                               uint64_t value, unsigned size)
{
    imx_mu_reg_write_common(opaque, offset, value, size, IMX_MU_SIDE_A);
}

static void imx_mu_b_reg_write(void *opaque, hwaddr offset,
                               uint64_t value, unsigned size)
{
    imx_mu_reg_write_common(opaque, offset, value, size, IMX_MU_SIDE_B);
}

static uint64_t imx_mu_shmem_read(void *opaque, hwaddr offset,
                                  unsigned size)
{
    IMXMUState *s = (IMXMUState *)opaque;
    uint32_t value = 0;

    value = *((uint32_t *)&s->byte_shmem[offset]);

    trace_imx_mu_shmem_read(offset, value);

    return value;
}

static void imx_mu_shmem_write(void *opaque, hwaddr offset,
                               uint64_t value, unsigned size)
{
    IMXMUState *s = (IMXMUState *)opaque;
    trace_imx_mu_shmem_write(offset, value);

    *((uint32_t *)&s->byte_shmem[offset]) = value & UINT32_MAX;
}

static const struct MemoryRegionOps imx_mu_ops[] = {
    {
        .read = imx_mu_a_reg_read,
        .write = imx_mu_a_reg_write,
        .endianness = DEVICE_LITTLE_ENDIAN,
    },
    {
        .read = imx_mu_b_reg_read,
        .write = imx_mu_b_reg_write,
        .endianness = DEVICE_LITTLE_ENDIAN,
    },
    {
        .read = imx_mu_shmem_read,
        .write = imx_mu_shmem_write,
        .endianness = DEVICE_LITTLE_ENDIAN,
    },
};

static void imx_mu_init(Object *obj)
{
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);
    IMXMUState *s = IMX_MU(obj);
    int i;

    for (i = IMX_MU_SIDE_A; i < IMX_MU_N_SIDES; i++) {
        memory_region_init(&s->iomem[i], obj, TYPE_IMX_MU, 0x1400);
        memory_region_init_io(&s->reg_mem[i], obj, &imx_mu_ops[i], s,
                              TYPE_IMX_MU, 0x1000);
        memory_region_init_io(&s->shmem[i], obj, &imx_mu_ops[2], s,
                              TYPE_IMX_MU, 0x400);

        memory_region_add_subregion(&s->iomem[i], 0x0, &s->reg_mem[i]);
        memory_region_add_subregion(&s->iomem[i], 0x1000, &s->shmem[i]);
        sysbus_init_mmio(sbd, &s->iomem[i]);
    }

    /* Setup irqs for both MU sides */
    for (i = IMX_MU_SIDE_A; i < IMX_MU_N_SIDES; i++) {
        sysbus_init_irq(sbd, &s->irq[i]);
        sysbus_connect_irq(sbd, i, s->irq[i]);
    }
}

static void imx_mu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->vmsd = &vmstate_imx_mu;
    device_class_set_legacy_reset(dc, imx_mu_reset_at_boot);
    set_bit(DEVICE_CATEGORY_MISC, dc->categories);
    dc->desc = "i.MX series Messaging Unit";
}

static const TypeInfo imx_mu_info = {
    .name           = TYPE_IMX_MU,
    .parent         = TYPE_SYS_BUS_DEVICE,
    .instance_size  = sizeof(IMXMUState),
    .instance_init  = imx_mu_init,
    .class_init     = imx_mu_class_init,
};

static void imx_mu_register_types(void)
{
    type_register_static(&imx_mu_info);
}

type_init(imx_mu_register_types)
