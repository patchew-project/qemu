/*
 * SA8797 HPASS ADSP1.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/boards.h"
#include "hw/hexagon/hexagon.h"
#include "hw/hexagon/qcom_dsp.h"
#include "hw/misc/qcom-qdsp6ss-clk.h"
#include "hw/misc/qcom-qdsp6ss-pub.h"
#include "system/address-spaces.h"
#include "target/hexagon/cpu.h"

#include "machine_cfg_sa8797_adsp1.h.inc"

#define TYPE_SA8797_ADSP1_MACHINE MACHINE_TYPE_NAME("sa8797-adsp1")

/* QDSP6SS public registers, whose boot parameters locate the device tree */
#define ADSP1_QDSP6SS_PUB_BASE 0x06000000UL

static const QcomDspQdsp6ssPub sa8797_adsp1_pub = {
    .base = ADSP1_QDSP6SS_PUB_BASE,
    .version = 0x50000000,
    .devtree_base = 0x9df80000,
    .devtree_size = 0x10000,
    /* Chip family and version, which select a device tree */
    .chip_family_id = 0x009c0000,
    .chip_version = 0x00000100,
};

/* TCSR, in the core top CSR block */
static const QcomDspTcsr sa8797_adsp1_tcsr = {
    .base = 0x01f00000,
    .soc_hw_version = 0xa0170201,
};

/* QDSP6SS clock controller: the PLL, and the root clock generator after it */
#define ADSP1_Q6_CC_BASE       0x06040000UL

/* HPASS QTimer, with two frames, of which the first has an interrupt */
#define ADSP1_HPASS_QTIMER_BASE 0x05680000UL
static const int sa8797_adsp1_qtimer_irqs[] = { 78 };

/* HPASS TCM, which the firmware has a pool of */
#define ADSP1_HPASS_TCM_BASE   0x04800000UL
#define ADSP1_HPASS_TCM_SIZE   0x00080000UL

/* Blocks without a model that the device tree has nodes for */
static const QcomDspRegion sa8797_adsp1_regions[] = {
    { "gcc", 0x00100000, 0x00200000 },
    { "hpass-lpmla-cc", 0x04d80000, 0x0000c000 },
    { "hpass-audio-hm", 0x04f00000, 0x00400000 },
    { "hpass-rscc", 0x05300000, 0x00036000 },
    { "hpass-lpass-stm", 0x05400000, 0x00100000 },
    { "hpass-cc", 0x05500000, 0x00058000 },
    /* HPASS 1 QDSP6SS, after the clock controller that has a model */
    { "hpass-1-qdsp6ss", 0x06050000, 0x00040000 },
    { "ne-gcc", 0x08900000, 0x00100000 },
    { "se-gcc", 0x08a00000, 0x00100000 },
    { "nw-gcc", 0x08b00000, 0x00100000 },
    { "ipc-router", 0x09000000, 0x00400000 },
    { "pinctrl", 0x0f000000, 0x01000000 },
    { "qdss", 0x10000000, 0x04000000 },
    { "stm-trace", 0x16000000, 0x01000000 },
};

static void sa8797_adsp1_init_devices(MachineState *ms)
{
    MemoryRegion *sysmem = get_system_memory();
    MemoryRegion *tcm = g_new(MemoryRegion, 1);

    qcom_dsp_add_regions(ms, sa8797_adsp1_regions,
                         ARRAY_SIZE(sa8797_adsp1_regions));
    qcom_dsp_add_core_regions(ms);

    qcom_dsp_add_qtimer(ms, ADSP1_HPASS_QTIMER_BASE, 2,
                        sa8797_adsp1_qtimer_irqs,
                        ARRAY_SIZE(sa8797_adsp1_qtimer_irqs));

    qcom_dsp_add_device(TYPE_QCOM_Q6_CC, ADSP1_Q6_CC_BASE);

    qcom_dsp_add_tcsr(&sa8797_adsp1_tcsr);
    qcom_dsp_add_rng_ee();
    qcom_dsp_add_qdsp6ss_pub(&sa8797_adsp1_pub);

    memory_region_init_ram(tcm, NULL, "hpass-tcm", ADSP1_HPASS_TCM_SIZE,
                           &error_fatal);
    memory_region_add_subregion(sysmem, ADSP1_HPASS_TCM_BASE, tcm);
}

static const QcomDspMachineInfo sa8797_adsp1_info = {
    .desc = "SA8797 HPASS ADSP1",
    .cpu_type = HEXAGON_CPU_TYPE_NAME("v81"),
    .cpus = 12,
    .rev = v81dgb_1_rev,
    .cfg = &sa8797_adsp1,
    .kernel_addr = 0xa0000000,
    .init_devices = sa8797_adsp1_init_devices,
};

static const TypeInfo sa8797_adsp1_types[] = {
    {
        .name = TYPE_SA8797_ADSP1_MACHINE,
        .parent = TYPE_QCOM_DSP_MACHINE,
        .class_init = qcom_dsp_class_init,
        .class_data = &sa8797_adsp1_info,
    },
};

DEFINE_TYPES(sa8797_adsp1_types)
