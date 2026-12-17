/*
 * i.MX 95 CCM IP block emulation code
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * Based on hw/misc/imx8mp_ccm.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/log.h"

#include "hw/misc/imx95_ccm.h"
#include "migration/vmstate.h"
#include "qapi/error.h"
#include "trace.h"

#define CLOCK_ROOT_INDEX(offset)   ((offset) / 0x80)
#define CLOCK_ROOT_BITOP(offset)   ((offset) % 0x80)

#define GPR_INDEX(offset)   ((offset) >> 4)
#define GPR_BITOP(offset)   ((offset) & (hwaddr)0xF)

#define OSCPLL_LPCG_INDEX(offset)   ((offset) / 0x40)
#define OSCPLL_LPCG_REG(offset)     (((offset) % 0x40) >> 2)

#define CCM_AUTHEN_RESET        (0xFFFF0000)
#define CCM_STATUS1_RESET       (0x0000FFFF)
#define OSCPLL_DIRECT_RESET     (0x00000001)
#define LPCG_DIRECT_RESET       (0x000F0001)
#define CCM_DIRECT_ON           BIT(0)
#define CCM_STATUS0_ON          BIT(0)

static void imx95_ccm_reset_hold(Object *obj, ResetType type)
{
    IMX95CCMState *s = IMX95_CCM(obj);
    int i;

    memset(s->clk_root, 0, sizeof(s->clk_root));
    memset(s->gpr, 0, sizeof(s->gpr));
    memset(s->oscpll, 0, sizeof(s->oscpll));
    memset(s->lpcg, 0, sizeof(s->lpcg));

    for (i = 0; i < IMX95_CCM_CLK_ROOTS_MAX; i++) {
        s->clk_root[IMX95_CLOCK_ROOT_AUTHEN][i] = CCM_AUTHEN_RESET;
    }

    /* Odd columns hold the GPR AUTHEN registers */
    for (i = 1; i < IMX95_CCM_GPR_MAX; i += 2) {
        s->gpr[IMX95_GPR_SHARED][i] = CCM_AUTHEN_RESET;
        s->gpr[IMX95_GPR_PRIVATE][i] = CCM_AUTHEN_RESET;
    }

    for (i = 0; i < IMX95_CCM_OSCPLL_MAX; i++) {
        s->oscpll[IMX95_OSCPLL_DIRECT][i] = OSCPLL_DIRECT_RESET;
        s->oscpll[IMX95_OSCPLL_STATUS0][i] = CCM_STATUS0_ON;
        s->oscpll[IMX95_OSCPLL_STATUS1][i] = CCM_STATUS1_RESET;
        s->oscpll[IMX95_OSCPLL_AUTHEN][i] = CCM_AUTHEN_RESET;
    }

    for (i = 0; i < IMX95_CCM_LPCG_MAX; i++) {
        s->lpcg[IMX95_LPCG_DIRECT][i] = LPCG_DIRECT_RESET;
        s->lpcg[IMX95_LPCG_STATUS0][i] = CCM_STATUS0_ON;
        s->lpcg[IMX95_LPCG_STATUS1][i] = CCM_STATUS1_RESET;
        s->lpcg[IMX95_LPCG_AUTHEN][i] = CCM_AUTHEN_RESET;
    }
}

enum {
    CLOCK_ROOT_BITOP_NONE   = 0x00,
    CLOCK_ROOT_BITOP_SET    = 0x04,
    CLOCK_ROOT_BITOP_CLR    = 0x08,
    CLOCK_ROOT_BITOP_TOG    = 0x0C,
    CLOCK_ROOT_BITOP_STATUS = 0x20,
    CLOCK_ROOT_BITOP_AUTHEN = 0x30
};

enum {
    GPR_BITOP_NONE   = 0x00,
    GPR_BITOP_SET    = 0x04,
    GPR_BITOP_CLR    = 0x08,
    GPR_BITOP_TOG    = 0x0C,
};

static const char *clk_root_regs[] = {
    [CLOCK_ROOT_BITOP_NONE]    = "CTRL",
    [CLOCK_ROOT_BITOP_SET]     = "CTRL SET",
    [CLOCK_ROOT_BITOP_CLR]     = "CTRL CLR",
    [CLOCK_ROOT_BITOP_TOG]     = "CTRL TOG",
    [CLOCK_ROOT_BITOP_STATUS]  = "STATUS",
    [CLOCK_ROOT_BITOP_AUTHEN]  = "AUTHEN",
};

static const char *oscpll_lpcg_regs[IMX95_OSCPLL_MAX_REGS] = {
    [IMX95_OSCPLL_DIRECT]      = "DIRECT",
    [IMX95_OSCPLL_LPM_STATUS0] = "LPM_STATUS0",
    [IMX95_OSCPLL_LPM_STATUS1] = "LPM_STATUS1",
    [IMX95_OSCPLL_LPM0]        = "LPM0",
    [IMX95_OSCPLL_LPM1]        = "LPM1",
    [IMX95_OSCPLL_LPM_CUR]     = "LPM_CUR",
    [IMX95_OSCPLL_STATUS0]     = "STATUS0",
    [IMX95_OSCPLL_STATUS1]     = "STATUS1",
    [IMX95_OSCPLL_AUTHEN]      = "AUTHEN",
};

static uint64_t imx95_clk_root_read(void *opaque, hwaddr offset,
                                    unsigned size)
{
    IMX95CCMState *s = IMX95_CCM(opaque);
    const uint32_t bitop = CLOCK_ROOT_BITOP(offset);
    const uint32_t index = CLOCK_ROOT_INDEX(offset);
    uint64_t value = 0;

    switch (bitop) {
    case CLOCK_ROOT_BITOP_NONE:
    case CLOCK_ROOT_BITOP_SET:
    case CLOCK_ROOT_BITOP_CLR:
    case CLOCK_ROOT_BITOP_TOG:
        value = s->clk_root[IMX95_CLOCK_ROOT_CONTROL][index];
        break;
    case CLOCK_ROOT_BITOP_STATUS:
        value = s->clk_root[IMX95_CLOCK_ROOT_STATUS][index];
        break;
    case CLOCK_ROOT_BITOP_AUTHEN:
        value = s->clk_root[IMX95_CLOCK_ROOT_AUTHEN][index];
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }

    trace_imx95_ccm_clk_root_read(index, clk_root_regs[bitop], value);

    return value;
}

static void imx95_clk_root_write(void *opaque, hwaddr offset,
                                 uint64_t value, unsigned size)
{
    IMX95CCMState *s = IMX95_CCM(opaque);
    const uint32_t bitop = CLOCK_ROOT_BITOP(offset);
    const uint32_t index = CLOCK_ROOT_INDEX(offset);

    switch (bitop) {
    case CLOCK_ROOT_BITOP_NONE:
        s->clk_root[IMX95_CLOCK_ROOT_CONTROL][index] = value;
        break;
    case CLOCK_ROOT_BITOP_SET:
        s->clk_root[IMX95_CLOCK_ROOT_CONTROL][index] |= value;
        break;
    case CLOCK_ROOT_BITOP_CLR:
        s->clk_root[IMX95_CLOCK_ROOT_CONTROL][index] &= ~value;
        break;
    case CLOCK_ROOT_BITOP_TOG:
        s->clk_root[IMX95_CLOCK_ROOT_CONTROL][index] ^= value;
        break;
    case CLOCK_ROOT_BITOP_STATUS:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: write to read-only offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return;
    case CLOCK_ROOT_BITOP_AUTHEN:
        s->clk_root[IMX95_CLOCK_ROOT_AUTHEN][index] = value;
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return;
    }

    trace_imx95_ccm_clk_root_write(index, clk_root_regs[bitop], value);
}

static uint64_t imx95_gpr_read(void *opaque, hwaddr offset, unsigned size)
{
    IMX95CCMState *s = IMX95_CCM(opaque);
    const uint32_t row = offset / GPR_PRIVATE_BASE_OFFSET;
    const uint32_t col = GPR_INDEX(offset % GPR_PRIVATE_BASE_OFFSET);
    uint64_t value;

    if (col >= IMX95_CCM_GPR_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }

    value = s->gpr[row][col];

    trace_imx95_ccm_gpr_read(row == IMX95_GPR_PRIVATE ? "PRIVATE" : "SHARED",
                             col / 2, col % 2 ? "_AUTHEN" : "", value);

    return value;
}

static void imx95_gpr_write(void *opaque, hwaddr offset,
                            uint64_t value, unsigned size)
{
    IMX95CCMState *s = IMX95_CCM(opaque);
    const uint32_t row = offset / GPR_PRIVATE_BASE_OFFSET;
    const uint32_t col = GPR_INDEX(offset % GPR_PRIVATE_BASE_OFFSET);
    const uint32_t bitop = GPR_BITOP(offset);

    if (col >= IMX95_CCM_GPR_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %" HWADDR_PRIx "\n",
                      __func__, offset);
        return;
    }

    switch (bitop) {
    case GPR_BITOP_NONE:
        s->gpr[row][col] = value;
        break;
    case GPR_BITOP_SET:
        s->gpr[row][col] |= value;
        break;
    case GPR_BITOP_CLR:
        s->gpr[row][col] &= ~value;
        break;
    case GPR_BITOP_TOG:
        s->gpr[row][col] ^= value;
        break;
    }

    trace_imx95_ccm_gpr_write(row == IMX95_GPR_PRIVATE ? "PRIVATE" : "SHARED",
                              col / 2, col % 2 ? "_AUTHEN" : "", value);
}

static uint64_t imx95_oscpll_read(void *opaque, hwaddr offset,
                                  unsigned size)
{
    IMX95CCMState *s = IMX95_CCM(opaque);
    const uint32_t reg = OSCPLL_LPCG_REG(offset);
    const uint32_t index = OSCPLL_LPCG_INDEX(offset);
    uint64_t value;

    if (reg >= IMX95_OSCPLL_MAX_REGS || index >= IMX95_CCM_OSCPLL_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }

    value = s->oscpll[reg][index];

    trace_imx95_ccm_oscpll_read(index, oscpll_lpcg_regs[reg], value);

    return value;
}

static void imx95_oscpll_write(void *opaque, hwaddr offset,
                               uint64_t value, unsigned size)
{
    IMX95CCMState *s = IMX95_CCM(opaque);
    const uint32_t reg = OSCPLL_LPCG_REG(offset);
    const uint32_t index = OSCPLL_LPCG_INDEX(offset);

    if (reg >= IMX95_OSCPLL_MAX_REGS || index >= IMX95_CCM_OSCPLL_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %" HWADDR_PRIx "\n",
                      __func__, offset);
        return;
    }

    switch (reg) {
    case IMX95_OSCPLL_DIRECT:
    case IMX95_OSCPLL_LPM0:
    case IMX95_OSCPLL_LPM1:
    case IMX95_OSCPLL_AUTHEN:
        s->oscpll[reg][index] = value;
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: Write to read-only %s at 0x%" HWADDR_PRIx "\n",
                      __func__, oscpll_lpcg_regs[reg], offset);
        break;
    }

    trace_imx95_ccm_oscpll_write(index, oscpll_lpcg_regs[reg], value);
}

static uint64_t imx95_lpcg_read(void *opaque, hwaddr offset,
                                unsigned size)
{
    IMX95CCMState *s = IMX95_CCM(opaque);
    const uint32_t reg = OSCPLL_LPCG_REG(offset);
    const uint32_t index = OSCPLL_LPCG_INDEX(offset);
    uint64_t value;

    if (reg >= IMX95_LPCG_MAX_REGS || index >= IMX95_CCM_LPCG_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }

    value = s->lpcg[reg][index];

    trace_imx95_ccm_lpcg_read(index, oscpll_lpcg_regs[reg], value);

    return value;
}

static void imx95_lpcg_write(void *opaque, hwaddr offset,
                             uint64_t value, unsigned size)
{
    IMX95CCMState *s = IMX95_CCM(opaque);
    const uint32_t reg = OSCPLL_LPCG_REG(offset);
    const uint32_t index = OSCPLL_LPCG_INDEX(offset);

    if (reg >= IMX95_LPCG_MAX_REGS || index >= IMX95_CCM_LPCG_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %" HWADDR_PRIx "\n",
                      __func__, offset);
        return;
    }

    trace_imx95_ccm_lpcg_write(index, oscpll_lpcg_regs[reg], value);

    switch (reg) {
    case IMX95_LPCG_DIRECT:
        s->lpcg[reg][index] = value;
        if (value & CCM_DIRECT_ON) {
            s->lpcg[IMX95_LPCG_STATUS0][index] |= CCM_STATUS0_ON;
        } else {
            s->lpcg[IMX95_LPCG_STATUS0][index] &= ~CCM_STATUS0_ON;
        }
        break;
    case IMX95_LPCG_LPM0:
    case IMX95_LPCG_LPM1:
    case IMX95_LPCG_LPM_CUR:
    case IMX95_LPCG_AUTHEN:
        s->lpcg[reg][index] = value;
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: write to read-only %s at 0x%" HWADDR_PRIx "\n",
                      __func__, oscpll_lpcg_regs[reg], offset);
        break;
    }
}

#define IMX95_CCM_VALID_ACCESS \
    .valid = {                 \
        .min_access_size = 4,  \
        .max_access_size = 4,  \
        .unaligned = false,    \
    }

static const struct MemoryRegionOps imx95_ccm_ops[] = {
    {
        .read = imx95_clk_root_read,
        .write = imx95_clk_root_write,
        .endianness = DEVICE_LITTLE_ENDIAN,
        .impl = {
            .min_access_size = 4,
            .max_access_size = 4,
            .unaligned = false,
        },
        IMX95_CCM_VALID_ACCESS,
    },
    {
        .read = imx95_gpr_read,
        .write = imx95_gpr_write,
        .endianness = DEVICE_LITTLE_ENDIAN,
        .impl = {
            .min_access_size = 4,
            .max_access_size = 4,
            .unaligned = false,
        },
        IMX95_CCM_VALID_ACCESS,
    },
    {
        .read = imx95_oscpll_read,
        .write = imx95_oscpll_write,
        .endianness = DEVICE_LITTLE_ENDIAN,
        .impl = {
            .min_access_size = 4,
            .max_access_size = 4,
            .unaligned = false,
        },
        IMX95_CCM_VALID_ACCESS,
    },
    {
        .read = imx95_lpcg_read,
        .write = imx95_lpcg_write,
        .endianness = DEVICE_LITTLE_ENDIAN,
        .impl = {
            .min_access_size = 4,
            .max_access_size = 4,
            .unaligned = false,
        },
        IMX95_CCM_VALID_ACCESS,
    },
};

static void imx95_ccm_init(Object *obj)
{
    SysBusDevice *sd = SYS_BUS_DEVICE(obj);
    IMX95CCMState *s = IMX95_CCM(obj);
    int i;

    struct {
        MemoryRegion *region;
        hwaddr offset;
        uint64_t size;
        const char *name;
    } imx95_ccm_mem_regs[] = {
        { &s->clk_root_mem, 0x0,
          IMX95_CCM_CLK_ROOTS_MEM_SIZE, TYPE_IMX95_CCM ".clkroot" },
        { &s->gpr_mem, 0x4800,
          IMX95_CCM_GPR_MEM_SIZE, TYPE_IMX95_CCM ".gpr" },
        { &s->oscpll_mem, 0x5000,
          IMX95_CCM_OSCPLL_MEM_SIZE, TYPE_IMX95_CCM ".oscpll" },
        { &s->lpcg_mem, 0x8000,
          IMX95_CCM_LPCG_MEM_SIZE, TYPE_IMX95_CCM ".lpcg" },
    };

    memory_region_init(&s->iomem, obj, TYPE_IMX95_CCM, IMX95_CCM_MEM_SIZE);

    for (i = 0; i < ARRAY_SIZE(imx95_ccm_mem_regs); i++) {
        memory_region_init_io(imx95_ccm_mem_regs[i].region,
                              obj,
                              &imx95_ccm_ops[i],
                              s,
                              imx95_ccm_mem_regs[i].name,
                              imx95_ccm_mem_regs[i].size);
        memory_region_add_subregion(&s->iomem, imx95_ccm_mem_regs[i].offset,
                                    imx95_ccm_mem_regs[i].region);
    }

    sysbus_init_mmio(sd, &s->iomem);
}

static const VMStateDescription imx95_ccm_vmstate = {
    .name = TYPE_IMX95_CCM,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_2DARRAY(clk_root, IMX95CCMState,
                               IMX95_CLOCK_ROOT_MAX_REGS,
                               IMX95_CCM_CLK_ROOTS_MAX),
        VMSTATE_UINT32_2DARRAY(gpr, IMX95CCMState,
                               IMX95_GPR_MAX_REGS,
                               IMX95_CCM_GPR_MAX),
        VMSTATE_UINT32_2DARRAY(oscpll, IMX95CCMState,
                               IMX95_OSCPLL_MAX_REGS,
                               IMX95_CCM_OSCPLL_MAX),
        VMSTATE_UINT32_2DARRAY(lpcg, IMX95CCMState,
                               IMX95_LPCG_MAX_REGS,
                               IMX95_CCM_LPCG_MAX),
        VMSTATE_END_OF_LIST()
    },
};

static void imx95_ccm_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = imx95_ccm_reset_hold;
    dc->vmsd  = &imx95_ccm_vmstate;
    dc->desc  = "i.MX 95 Clock Control Module";
}

static const TypeInfo imx95_ccm_types[] = {
    {
        .name          = TYPE_IMX95_CCM,
        .parent        = TYPE_IMX_CCM,
        .instance_size = sizeof(IMX95CCMState),
        .instance_init = imx95_ccm_init,
        .class_init    = imx95_ccm_class_init,
    },
};

DEFINE_TYPES(imx95_ccm_types);
