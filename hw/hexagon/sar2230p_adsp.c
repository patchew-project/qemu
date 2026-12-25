/*
 * SAR2230P LPASS ADSP.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/boards.h"
#include "hw/hexagon/hexagon.h"
#include "hw/hexagon/qcom_dsp.h"
#include "hw/misc/qcom-qdsp6ss-pub.h"
#include "system/address-spaces.h"
#include "target/hexagon/cpu.h"

#include "machine_cfg_sar2230p_adsp.h.inc"

#define TYPE_SAR2230P_ADSP_MACHINE MACHINE_TYPE_NAME("sar2230p-adsp")

/* QDSP6SS public registers, whose boot parameters locate the device tree */
#define ADSP_QDSP6SS_PUB_BASE 0x06c00000UL

static const QcomDspQdsp6ssPub sar2230p_adsp_pub = {
    .base = ADSP_QDSP6SS_PUB_BASE,
    .version = 0x40020000,
    .devtree_base = 0x9e000000,
    .devtree_size = 0x20000,
    /* Chip family and version, which select a device tree */
    .chip_family_id = 0x00a30000,
    .chip_version = 0x00000100,
};

/* TCSR, in the core top CSR block */
static const QcomDspTcsr sar2230p_adsp_tcsr = {
    .base = 0x01f00000,
    .soc_hw_version = 0xa01f0100,
    .smem_targ_info = 0x81eff2f0,   /* in the SMEM at 0x81d00000 */
};

/* Memory that the firmware has pools of */
static const struct {
    const char *name;
    hwaddr base;
    hwaddr size;
} sar2230p_adsp_rams[] = {
    { "lpass-tcm", 0x06000000, 0x00700000 },
    { "llcc-island0", 0xcfc000000ULL, 0x00400000 },
    { "llcc-island1", 0xdfc400000ULL, 0x00a00000 },
};

/* Blocks without a model */
static const QcomDspRegion sar2230p_adsp_regions[] = {
    { "gcc", 0x00100000, 0x00200000 },
    { "ipcc", 0x00400000, 0x00040000 },
    /* QDSP6SS, after the public registers that have a model */
    { "qdsp6ss", ADSP_QDSP6SS_PUB_BASE + QCOM_QDSP6SS_PUB_SIZE,
      0x00040000 - QCOM_QDSP6SS_PUB_SIZE },
    { "audio-cc", 0x06e00000, 0x002ee000 },
    { "aon-cc", 0x07208000, 0x00038000 },
    { "crm", 0x07610000, 0x00010000 },
    { "lpass-aon-mx-cc-ahb2phy", 0x07b06000, 0x400 },
    { "aon-mx-cc", 0x07b08000, 0x00008000 },
    { "core-gdsc", 0x08200000, 0x00040000 },
};

static void sar2230p_adsp_init_devices(MachineState *ms)
{
    MemoryRegion *sysmem = get_system_memory();

    qcom_dsp_add_regions(ms, sar2230p_adsp_regions,
                         ARRAY_SIZE(sar2230p_adsp_regions));
    qcom_dsp_add_core_regions(ms);

    qcom_dsp_add_tcsr(&sar2230p_adsp_tcsr);
    qcom_dsp_add_rng_ee();
    qcom_dsp_add_qdsp6ss_pub(&sar2230p_adsp_pub);

    for (unsigned int i = 0; i < ARRAY_SIZE(sar2230p_adsp_rams); i++) {
        MemoryRegion *ram = g_new(MemoryRegion, 1);

        memory_region_init_ram(ram, NULL, sar2230p_adsp_rams[i].name,
                               sar2230p_adsp_rams[i].size, &error_fatal);
        memory_region_add_subregion(sysmem, sar2230p_adsp_rams[i].base, ram);
    }
}

static const QcomDspMachineInfo sar2230p_adsp_info = {
    .desc = "SAR2230P LPASS ADSP",
    .cpu_type = HEXAGON_CPU_TYPE_NAME("v81"),
    .cpus = 12,
    .rev = v81_sar2230p_rev,
    .cfg = &sar2230p_adsp,
    .kernel_addr = 0xa0000000,
    .init_devices = sar2230p_adsp_init_devices,
};

static const TypeInfo sar2230p_adsp_types[] = {
    {
        .name = TYPE_SAR2230P_ADSP_MACHINE,
        .parent = TYPE_QCOM_DSP_MACHINE,
        .class_init = qcom_dsp_class_init,
        .class_data = &sar2230p_adsp_info,
    },
};

DEFINE_TYPES(sar2230p_adsp_types)
