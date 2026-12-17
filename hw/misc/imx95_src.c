/*
 * i.MX95 System Reset Controller
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/misc/imx95_src.h"
#include "migration/vmstate.h"
#include "hw/core/qdev-properties.h"
#include "qapi/error.h"
#include "qemu/bitops.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "target/arm/arm-powerctl.h"
#include "target/arm/cpu-qom.h"
#include "exec/cpu-common.h"
#include "hw/core/cpu.h"
#include "system/address-spaces.h"
#include "trace.h"

#define STARTUP_EL      (3)

#define SRC_BLOCK_SIZE  (0x400)
#define SRC_PD_OFFSET(pd)  (((pd) + 1) * SRC_BLOCK_SIZE)

static const hwaddr imx95_src_mem_offset[MAX_MEM] = {
    [AON_MEM]                = 0x900,
    [CAMERA_MEM]             = 0x1100,
    [CORTEX_A55_CORE0_MEM]   = 0x1900,
    [CORTEX_A55_CORE1_MEM]   = 0x1D00,
    [CORTEX_A55_CORE2_MEM]   = 0x2100,
    [CORTEX_A55_CORE3_MEM]   = 0x2500,
    [CORTEX_A55_CORE4_MEM]   = 0x2900,
    [CORTEX_A55_CORE5_MEM]   = 0x2D00,
    [CORTEX_A55_PLATFORM_MEM0] = 0x3100,
    [CORTEX_A55_PLATFORM_MEM1] = 0x3120,
    [DRAM_MEM]               = 0x3500,
    [DISPLAY_MEM]            = 0x3900,
    [GPU_MEM]                = 0x3D00,
    [HSIO_MEM]               = 0x4100,
    [CORTEX_M7_MEM]          = 0x4900,
    [NETC_MEM]               = 0x4D00,
    [NOC_MEM0]               = 0x5100,
    [NOC_MEM1]               = 0x5120,
    [NPU_MEM]                = 0x5500,
    [VPU_MEM]                = 0x5900,
    [WAKEUP_MEM]             = 0x5D00,
};

static const VMStateDescription vmstate_imx95_src = {
    .name = TYPE_IMX95_SRC,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(gp_regs, IMX95SRCState, GEN_REGS_MAX),
        VMSTATE_UINT32_2DARRAY(pd_regs, IMX95SRCState,
                               MAX_DOMAINS, PR_REGS_MAX),
        VMSTATE_UINT32_2DARRAY(mem_regs, IMX95SRCState,
                               MAX_MEM, MEM_REGS_MAX),
        VMSTATE_END_OF_LIST()
    },
};

static int find_first_cpu(const char *type)
{
    CPUState *cpu = NULL;

    CPU_FOREACH(cpu) {
        if (!g_strcmp0(object_get_typename(OBJECT(cpu)), type)) {
            return cpu->cpu_index;
        }
    }

    return cpu_get_free_index();
}

static void imx95_src_reset_mem(DeviceState *dev)
{
    IMX95SRCState *s = IMX95_SRC(dev);

    memset(s->mem_regs, 0, sizeof(s->mem_regs));
}

static void imx95_src_reset_gpr(DeviceState *dev)
{
    IMX95SRCState *s = IMX95_SRC(dev);

    memset(s->gp_regs, 0, sizeof(s->gp_regs));
    s->gp_regs[AUTHEN_CTRL] = 0xFFFF0000;
    s->gp_regs[RESET_EVENT_SSAR_ACK_CTRL] = 0x00002EE0;
}

static void imx95_src_reset_pd(DeviceState *dev, enum IMX95PowerDomain pd)
{
    IMX95SRCState *s = IMX95_SRC(dev);
    uint32_t *regs;

    regs = s->pd_regs[pd];
    memset(regs, 0, sizeof(s->pd_regs[0]));

    regs[PD_AUTHEN_CTRL]   = 0xFFFF0000;
    regs[PD_LPM_SETTING0]  = 0x00000003;
    regs[PD_LPM_SETTING1]  = 0x33333333;
    regs[PD_LPM_SETTING2]  = 0x33333333;
    regs[PD_SLICE_SW_CTRL] = 0x7F000003;
    regs[PD_SSAR_ACK_CTRL] = 0x00002EE0;
    regs[PD_PSW_ACK_CTRL0] = 0x10A000A0;
    regs[PD_PSW_ACK_CTRL1] = 0x00010001;

    /* As if after a Power Down */
    regs[PD_FUNC_STAT] = (~(uint32_t)FUNC_STAT_RST_STAT);

    if (pd == DRAM_DOMAIN) {
        /* Power up DRAM by default */
        regs[PD_FUNC_STAT] = FUNC_STAT_RST_STAT;
    }
}

static void imx95_src_reset_hold(Object *obj, ResetType type)
{
    DeviceState *dev = DEVICE(obj);
    enum IMX95PowerDomain pd;

    imx95_src_reset_gpr(dev);
    imx95_src_reset_mem(dev);
    for (pd = ANA_DOMAIN; pd < MAX_DOMAINS; pd++) {
        imx95_src_reset_pd(dev, pd);
    }
}

static void imx95_src_power_domain(IMX95SRCState *s, enum IMX95PowerDomain pd,
                                   bool power_down)
{
    CPUState *cpu_state = NULL;
    MemTxResult res;
    uint64_t addr = 0;
    uint32_t i;
    int cpu = -1;
    int ret = 0;

    trace_imx95_src_pwr_dom(pd, power_down ? "DOWN" : "UP");

    switch (pd) {
    case CORTEX_A55_PLATFORM_DOMAIN:
        if (power_down) {
            break;
        }

        for (i = 0; i < s->a55_platform_obj_n; i++) {
            resettable_reset(OBJECT(s->a55_platform[i]), RESET_TYPE_COLD);
        }
        break;
    case CORTEX_A55_CORE0_DOMAIN ... CORTEX_A55_CORE5_DOMAIN:
        cpu = pd - CORTEX_A55_CORE0_DOMAIN;
        addr = address_space_ldq_le(&address_space_memory,
                                    s->a55_reset_vecs[cpu],
                                    MEMTXATTRS_UNSPECIFIED, &res);
        if (res != MEMTX_OK) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "%s: cannot read reset vector at 0x%" PRIx64 "\n",
                          __func__, s->a55_reset_vecs[cpu]);
            return;
        }
        cpu += s->first_a55_idx;
        break;
    case CORTEX_M7_DOMAIN:
        cpu = s->m7_idx;
        break;
    default:
       break;
    }

    cpu_state = qemu_get_cpu(cpu);

    if (cpu_state) {
        addr <<= 2;

        trace_imx95_src_pwr_cpu(cpu, power_down ? "DOWN" : "UP", addr);

        cpu = object_property_get_uint(OBJECT(cpu_state),
                                       "mp-affinity", NULL);

        if (power_down) {
            ret = arm_set_cpu_off(cpu);
        } else {
            ret = arm_set_cpu_on(cpu, addr, 0, STARTUP_EL, true);
        }

        if (ret) {
            return;
        }
    }

    /* Mark power up/down completed */
    if (power_down) {
        s->pd_regs[pd][PD_FUNC_STAT] &= ~FUNC_STAT_RST_STAT;
        s->pd_regs[pd][PD_FUNC_STAT] |= FUNC_STAT_PSW_STAT  |
                                     FUNC_STAT_ISO_STAT  |
                                     FUNC_STAT_SSAR_STAT |
                                     FUNC_STAT_A55_HDSK_STAT |
                                     FUNC_STAT_MEM_STAT  |
                                     FUNC_STAT_SYSMAN_STAT;
    } else {
        s->pd_regs[pd][PD_FUNC_STAT] = FUNC_STAT_RST_STAT;
    }
}

static uint64_t imx95_src_gpr_read(void *opaque, hwaddr offset,
                                   unsigned size)
{
    IMX95SRCState *s = IMX95_SRC(opaque);
    unsigned int reg = offset >> 2;
    uint32_t value = s->gp_regs[reg];

    trace_imx95_src_read_gpr(offset, value);

    return value;
}

static void imx95_src_gpr_write(void *opaque, hwaddr offset, uint64_t value,
                                unsigned size)
{
    IMX95SRCState *s = IMX95_SRC(opaque);
    unsigned int reg = offset >> 2;

    trace_imx95_src_write_gpr(offset, value);

    s->gp_regs[reg] = value;
}

static uint64_t imx95_src_pd_read(void *opaque, hwaddr offset, unsigned size)
{
    IMX95SRCBlock *blk = opaque;
    unsigned int reg = offset >> 2;
    uint32_t value = blk->src->pd_regs[blk->index][reg];

    trace_imx95_src_read(blk->index, offset, value);

    return value;
}

static void imx95_src_pd_write(void *opaque, hwaddr offset, uint64_t value,
                               unsigned size)
{
    IMX95SRCBlock *blk = opaque;
    IMX95SRCState *s = blk->src;
    unsigned int reg = offset >> 2;
    uint32_t *pd_regs = s->pd_regs[blk->index];

    trace_imx95_src_write_pd(blk->index, offset, value);

    switch (reg) {
    case PD_SLICE_SW_CTRL:
        uint64_t pdn = (value ^ SLICE_SW_CTRL_PDN_SOFT);
        if (pdn && !(pd_regs[PD_AUTHEN_CTRL] & AUTHEN_CTRL_LPM_MODE)) {
            pd_regs[reg] = value;
            imx95_src_power_domain(s, blk->index, value &
                                   SLICE_SW_CTRL_PDN_SOFT);
            return;
        }
        break;
    default:
        break;
    }

    pd_regs[reg] = value;
}

static uint64_t imx95_src_mem_read(void *opaque, hwaddr offset, unsigned size)
{
    IMX95SRCBlock *blk = opaque;
    uint32_t value;
    unsigned int reg = offset >> 2;

    value = blk->src->mem_regs[blk->index][reg];
    trace_imx95_src_mem_read(blk->index, offset, value);

    return value;
}

static void imx95_src_mem_write(void *opaque, hwaddr offset, uint64_t value,
                                unsigned size)
{
    IMX95SRCBlock *blk = opaque;
    unsigned int reg = offset >> 2;

    blk->src->mem_regs[blk->index][reg] = value;
    trace_imx95_src_mem_write(blk->index, offset, value);
}

static const Property imx95_src_properties[] = {
    DEFINE_PROP_ARRAY("a55-reset-vecs", IMX95SRCState, a55_cores,
                      a55_reset_vecs, qdev_prop_uint64, uint64_t),
    DEFINE_PROP_LINK_ARRAY("a55-platform", IMX95SRCState, a55_platform_obj_n,
                           a55_platform, TYPE_DEVICE, DeviceState *),
};

/*
 * Our device would not work correctly if the guest was doing
 * unaligned access. This might not be a limitation on the real
 * device but in practice there is no reason for a guest to access
 * this device unaligned.
 */
#define IMX95_SRC_VALID_ACCESS \
    .valid = {                 \
        .min_access_size = 4,  \
        .max_access_size = 4,  \
        .unaligned = false,    \
    }

static const MemoryRegionOps imx95_src_gpr_ops = {
    .read = imx95_src_gpr_read,
    .write = imx95_src_gpr_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    IMX95_SRC_VALID_ACCESS,
};

static const MemoryRegionOps imx95_src_pd_ops = {
    .read = imx95_src_pd_read,
    .write = imx95_src_pd_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    IMX95_SRC_VALID_ACCESS,
};

static const MemoryRegionOps imx95_src_mem_ops = {
    .read = imx95_src_mem_read,
    .write = imx95_src_mem_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    IMX95_SRC_VALID_ACCESS,
};

static void imx95_src_realize(DeviceState *dev, Error **errp)
{
    IMX95SRCState *s = IMX95_SRC(dev);
    int i;

    if (s->a55_cores != A55_CORE_COUNT) {
        error_setg(errp, "a55-reset-vecs must have %d entries, got %u",
                   A55_CORE_COUNT, s->a55_cores);
        return;
    }

    s->first_a55_idx = find_first_cpu(ARM_CPU_TYPE_NAME("cortex-a55"));
    s->m33_idx = find_first_cpu(ARM_CPU_TYPE_NAME("cortex-m33"));
    s->m7_idx = find_first_cpu(ARM_CPU_TYPE_NAME("cortex-m7"));

    memory_region_init(&s->iomem, OBJECT(dev), TYPE_IMX95_SRC, 0x10000);

    memory_region_init_io(&s->gpr_mem, OBJECT(dev), &imx95_src_gpr_ops, s,
                          TYPE_IMX95_SRC ".gpr", GEN_REGS_MAX * 4);
    memory_region_add_subregion(&s->iomem, 0, &s->gpr_mem);

    for (i = 0; i < MAX_DOMAINS; i++) {
        g_autofree char *name = g_strdup_printf(TYPE_IMX95_SRC ".pd%d", i);

        s->pd_blk[i] = (IMX95SRCBlock) { .src = s, .index = i };
        memory_region_init_io(&s->pd_mem[i], OBJECT(dev), &imx95_src_pd_ops,
                              &s->pd_blk[i], name, PR_REGS_MAX * 4);
        memory_region_add_subregion(&s->iomem, SRC_PD_OFFSET(i),
                                    &s->pd_mem[i]);
    }

    for (i = 0; i < MAX_MEM; i++) {
        g_autofree char *name = g_strdup_printf(TYPE_IMX95_SRC ".mem%d", i);

        s->mem_blk[i] = (IMX95SRCBlock) { .src = s, .index = i };
        memory_region_init_io(&s->mem_mem[i], OBJECT(dev), &imx95_src_mem_ops,
                              &s->mem_blk[i], name, MEM_REGS_MAX * 4);
        memory_region_add_subregion(&s->iomem, imx95_src_mem_offset[i],
                                    &s->mem_mem[i]);
    }

    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
}

static void imx95_src_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = imx95_src_realize;
    rc->phases.hold = imx95_src_reset_hold;
    dc->vmsd = &vmstate_imx95_src;
    dc->desc = "i.MX95 System Reset Controller";
    device_class_set_props(dc, imx95_src_properties);
}

static const TypeInfo imx95_src_info = {
    .name          = TYPE_IMX95_SRC,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(IMX95SRCState),
    .class_init    = imx95_src_class_init,
};

static void imx95_src_register_types(void)
{
    type_register_static(&imx95_src_info);
}

type_init(imx95_src_register_types)
