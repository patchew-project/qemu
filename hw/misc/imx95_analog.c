/*
 * i.MX 95 ANALOG IP block emulation code
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * Based on hw/misc/imx8mp_analog.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/bswap.h"

#include "hw/misc/imx95_analog.h"
#include "migration/vmstate.h"

#include "trace.h"

#define OSC24_OFFSET    (0x800)
#define OSC24_DIGPROG_DEVICE_ID (0x00906020)

static const hwaddr imx95_analog_pll_offset[PLL_MAX] = {
    [PLL1_SYS]               = 0x1000,
    [PLL1_AUDIO]             = 0x1100,
    [PLL2_AUDIO]             = 0x1200,
    [PLL1_VIDEO]             = 0x1300,
    [PLL1_ARM]               = 0x1600,
    [PLL1_DRAM]              = 0x1700,
    [PLL1_HSIO]              = 0x1800,
    [PLL1_DISPLAY]           = 0x1900
};

static void imx95_analog_reset_pll_domain(DeviceState *dev,
                                          enum IMX95AnalogPLLs domain)
{
    IMX95AnalogState *s = IMX95_ANALOG(dev);
    uint32_t *pll = s->plls[domain];

    memset(pll, 0, sizeof(s->plls[domain]));

    pll[DENOMINATOR] = 0x1;
    pll[DIV]         = 0x00C80000;

    if (domain == PLL1_DRAM) {
        /*
         * On a physical board, OEI would initialize DDRC,
         * thus activating the associated PLLs.
         */
        pll[CTRL] = PLL_CTRL_POWERUP | PLL_CTRL_CLKMUX_EN;
        pll[PLL_STATUS] = PLL_STATUS_PLL_LOCK;
    }
}

static void imx95_analog_reset_hold(Object *obj, ResetType type)
{
    DeviceState *dev = DEVICE(obj);
    IMX95AnalogState *s = IMX95_ANALOG(obj);
    uint8_t *ram = memory_region_get_ram_ptr(&s->mmio.ram);
    int i;

    /* Reset memory of RAM backed devices and write the device ID */
    memset(ram, 0, memory_region_size(&s->mmio.ram));
    stl_le_p(ram + OSC24_OFFSET, OSC24_DIGPROG_DEVICE_ID);

    for (i = 0; i < PLL_MAX; i++) {
        imx95_analog_reset_pll_domain(dev, i);
    }
}

static uint64_t imx95_analog_pll_read(void *opaque, hwaddr offset,
                                      unsigned size)
{
    IMX95AnalogBlock *blk = opaque;
    IMX95AnalogState *s = blk->state;
    uint32_t n_pll = blk->index;
    uint32_t value = 0;
    enum IMX95AnalogRegisters reg = GET_ANALOG_REG(offset);

    if (reg >= ANALOG_REG_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }

    if (reg < PLL_STATUS) {
        reg &= ~TOG_MSK;
    }

    value = s->plls[n_pll][reg];

    trace_imx95_analog_pll_read(n_pll, offset, value);

    return value;
}

static void imx95_analog_pll_write(void *opaque, hwaddr offset,
                                   uint64_t value, unsigned size)
{
    IMX95AnalogBlock *blk = opaque;
    IMX95AnalogState *s = blk->state;
    uint32_t n_pll = blk->index;
    enum IMX95AnalogRegisters reg = GET_ANALOG_REG(offset);
    uint32_t *pll;
    int dfs_idx = 4;
    uint64_t reg_stripped;

    if (reg >= ANALOG_REG_MAX) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %" HWADDR_PRIx "\n",
                      __func__, offset);
        return;
    }

    trace_imx95_analog_pll_write(n_pll, offset, value);

    if (reg == PLL_STATUS || reg == DFS_STATUS) {
        return;
    }

    pll = s->plls[n_pll];
    reg_stripped = reg & ~(TOG_MSK);

    switch (reg) {
    case CTRL ... CTRL_SET:
        if (value & PLL_CTRL_POWERUP) {
            pll[PLL_STATUS] |= PLL_STATUS_PLL_LOCK;
        }
        break;
    case CTRL_CLR:
        if (value & PLL_CTRL_POWERUP) {
            pll[PLL_STATUS] &= ~PLL_STATUS_PLL_LOCK;
        }
        break;
    case NUMERATOR ... NUMERATOR_SET:
        pll[PLL_STATUS] &= (~PLL_STATUS_ANA_MFN);
        pll[PLL_STATUS] |= (value & NUMERATOR_MFN);
        break;
    case DFS_CTRL_0 ... DFS_CTRL_0_SET:
        dfs_idx--;
        QEMU_FALLTHROUGH;
    case DFS_CTRL_1 ... DFS_CTRL_1_SET:
        dfs_idx--;
        QEMU_FALLTHROUGH;
    case DFS_CTRL_2 ... DFS_CTRL_2_SET:
        dfs_idx--;
        QEMU_FALLTHROUGH;
    case DFS_CTRL_3 ... DFS_CTRL_3_SET:
        dfs_idx--;
        bool dfs_en = value & DFS_CTRL_ENABLE;
        bool clkout_en = pll[reg_stripped] & (DFS_CTRL_CLKOUT_EN |
                                              DFS_CTRL_CLKOUT_DIV2_EN);
        if (dfs_en && clkout_en) {
            pll[DFS_STATUS] |= (DFS_STATUS_OK << dfs_idx);
        }
        break;
    default:
        break;
    }

    if ((reg & TOG_MSK) == TOG_MSK) {
        value = pll[reg_stripped] ^ value;
    } else if ((reg & CLR_MSK) == CLR_MSK) {
        value = pll[reg_stripped] & (~value);
    } else if ((reg & SET_MSK) == SET_MSK) {
        value = pll[reg_stripped] | value;
    }

    pll[reg_stripped] = value;
}

static const struct MemoryRegionOps imx95_analog_pll_ops = {
    .read = imx95_analog_pll_read,
    .write = imx95_analog_pll_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
        .unaligned = false,
    },
};

static void imx95_analog_realize(DeviceState *dev, Error **errp)
{
    IMX95AnalogState *s = IMX95_ANALOG(dev);
    uint32_t i;

    memory_region_init(&s->mmio.container, OBJECT(dev), TYPE_IMX95_ANALOG,
                       0x10000);

    for (i = 0; i < PLL_MAX; i++) {
        g_autofree char *name =
            g_strdup_printf(TYPE_IMX95_ANALOG ".pll%u", i);

        s->pll_blk[i] = (IMX95AnalogBlock) { .state = s, .index = i };
        memory_region_init_io(&s->mmio.pll[i], OBJECT(dev),
                              &imx95_analog_pll_ops, &s->pll_blk[i],
                              name, 0x100);
        memory_region_add_subregion(&s->mmio.container,
                                    imx95_analog_pll_offset[i],
                                    &s->mmio.pll[i]);
    }

    memory_region_init_ram(&s->mmio.ram, OBJECT(dev),
                           TYPE_IMX95_ANALOG ".ram", 0x10000, errp);
    memory_region_add_subregion_overlap(&s->mmio.container, 0,
                                        &s->mmio.ram, -1);

    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio.container);
}

static const VMStateDescription imx95_analog_vmstate = {
    .name = TYPE_IMX95_ANALOG,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_2DARRAY(plls, IMX95AnalogState, PLL_MAX, ANALOG_REG_MAX),
        VMSTATE_END_OF_LIST()
    },
};

static void imx95_analog_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = imx95_analog_reset_hold;
    dc->realize = imx95_analog_realize;
    dc->vmsd  = &imx95_analog_vmstate;
    dc->desc  = "i.MX 95 Analog Module";
}

static const TypeInfo imx95_analog_types[] = {
    {
        .name          = TYPE_IMX95_ANALOG,
        .parent        = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(IMX95AnalogState),
        .class_init    = imx95_analog_class_init,
    }
};

DEFINE_TYPES(imx95_analog_types);
