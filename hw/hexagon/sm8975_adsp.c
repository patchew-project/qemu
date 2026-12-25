/*
 * SM8975 and SM8950 LPASS ADSP.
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

#include "machine_cfg_sm8975_adsp.h.inc"

#define TYPE_SM8975_ADSP_MACHINE MACHINE_TYPE_NAME("sm8975-adsp")
#define TYPE_SM8950_ADSP_MACHINE MACHINE_TYPE_NAME("sm8950-adsp")

/* QDSP6SS clock controller: the PLL, and the root clock generator after it */
#define ADSP_Q6_CC_BASE       0x07040000UL

/* QDSP6SS public registers, whose boot parameters locate the device tree */
#define ADSP_QDSP6SS_PUB_BASE 0x07000000UL
#define ADSP_DEVTREE_BASE     0xa1380000UL
#define ADSP_CHIP_VERSION     0x00000100

/* TCSR, in another layout than most SoCs have */
#define ADSP_TCSR_BASE        0x03a20000UL
#define ADSP_TCSR_MUTEX_BASE  0xb3000
#define ADSP_TCSR_VERSION_OFF 0xb1000
#define ADSP_TCSR_WONCE_BASE  0xb2000

/* LPASS TCM, which the firmware has a pool of */
#define ADSP_LPI_TCM_BASE     0x06600000UL
#define ADSP_LPI_TCM_SIZE     0x00300000UL

/* LLCC memory of the island, above 4 GiB */
#define ADSP_LLCC_ISLAND_BASE 0xcff800000ULL

/* What differs between the SoCs that have this LPASS */
typedef struct Sm8975AdspVariant {
    const char *soc;
    hwaddr island_size;
    hwaddr devtree_size;
    uint32_t chip_family_id;
    uint32_t soc_hw_version;
    uint32_t qdsp6ss_version;
} Sm8975AdspVariant;

/* LPASS blocks without a model */
static const QcomDspRegion sm8975_adsp_lpass_regions[] = {
    /*
     * QDSP6SS, around the blocks of it that have a model: the public
     * registers, clock controller, L2VIC and QTimer
     */
    { "qdsp6ss", ADSP_QDSP6SS_PUB_BASE + QCOM_QDSP6SS_PUB_SIZE,
      0x00040000 - QCOM_QDSP6SS_PUB_SIZE },
    { "qdsp6ss", 0x07050000, 0x00040000 },
    { "audio", 0x07200000, 0x00300000 },
    { "mcc-lpass-aon-cc", 0x07500000, 0x00038000 },
    { "lpmla-cc", 0x07540000, 0x0000c000 },
    { "mcc-lpass-reg", 0x075e0000, 0x00010000 },
    { "stm", 0x07900000, 0x00100000 },
    { "lpass-rscc", 0x07a00000, 0x00017000 },
    { "lpi-tcm-reg", 0x07a6a000 },
    { "ssc-io-macro", 0x07d00000, 0x00100000 },
    { "aon-mx-cc", 0x07f00000, 0x00010000 },
    { "lpass-tlmm-csr", 0x07f60000, 0x00020000 },
    { "ssc-lpass-core", 0x08000000, 0x00800000 },
    { "core-gdsc", 0x08f00000, 0x0000e000 },
};

/* The rest of the SoC that the DSP can reach */
static const QcomDspRegion sm8975_adsp_soc_regions[] = {
    { "clk-ctl", 0x00100000, 0x00200000 },
    { "ipc-router-top", 0x01100000, 0x00400000 },
    /* The core top CSR, around the TCSR in it */
    { "core-top-csr", 0x03b20000, 0x000e0000 },
    { "aoss", 0x0b000000, 0x04000000 },
    { "tlmm", 0x0f000000, 0x01000000 },
    { "qdss-soc-dbg", 0x10000000, 0x04000000 },
    { "qdss-stm", 0x16000000, 0x01000000 },
    { "tmess", 0x20000000, 0x02300000 },
    { "ddr-ss", 0x30000000, 0x05000000 },
};

/*
 * QTimers of the LPASS: the access control block, its frames, and the L2VIC
 * line of the first frame, if it has one
 */
static const struct {
    hwaddr base;
    unsigned int frames;
    int irqs[1];
    unsigned int num_irqs;
} sm8975_adsp_qtimers[] = {
    { 0x07a1c000, 2, { 218 }, 1 },
    { 0x07a20000, 2, { 0 }, 0 },
    { 0x07a24000, 1, { 206 }, 1 },
};

static void sm8975_adsp_init_devices(MachineState *ms)
{
    const Sm8975AdspVariant *variant =
        QCOM_DSP_MACHINE_GET_CLASS(ms)->info->variant;
    MemoryRegion *sysmem = get_system_memory();
    MemoryRegion *island = g_new(MemoryRegion, 1);
    MemoryRegion *lpi_tcm = g_new(MemoryRegion, 1);
    const QcomDspTcsr tcsr = {
        .base = ADSP_TCSR_BASE,
        .soc_hw_version = variant->soc_hw_version,
        .mutex_base = ADSP_TCSR_MUTEX_BASE,
        .soc_hw_version_offset = ADSP_TCSR_VERSION_OFF,
        .tz_wonce_base = ADSP_TCSR_WONCE_BASE,
    };
    const QcomDspQdsp6ssPub pub = {
        .base = ADSP_QDSP6SS_PUB_BASE,
        .version = variant->qdsp6ss_version,
        .devtree_base = ADSP_DEVTREE_BASE,
        .devtree_size = variant->devtree_size,
        .chip_family_id = variant->chip_family_id,
        .chip_version = ADSP_CHIP_VERSION,
    };

    qcom_dsp_add_regions(ms, sm8975_adsp_lpass_regions,
                         ARRAY_SIZE(sm8975_adsp_lpass_regions));
    qcom_dsp_add_regions(ms, sm8975_adsp_soc_regions,
                         ARRAY_SIZE(sm8975_adsp_soc_regions));
    for (unsigned int i = 0; i < ARRAY_SIZE(sm8975_adsp_qtimers); i++) {
        qcom_dsp_add_qtimer(ms, sm8975_adsp_qtimers[i].base,
                            sm8975_adsp_qtimers[i].frames,
                            sm8975_adsp_qtimers[i].irqs,
                            sm8975_adsp_qtimers[i].num_irqs);
    }
    qcom_dsp_add_core_regions(ms);

    qcom_soc_add_qup_geni_ports(variant->soc, 0x00880000, 5, 0x4000);
    qcom_soc_add_qup_geni_ports(variant->soc, 0x00a80000, 8, 0x4000);
    qcom_soc_add_qup_geni_ports(variant->soc, 0x01980000, 6, 0x4000);
    qcom_soc_add_qup_geni_ports(variant->soc, 0x01a80000, 5, 0x4000);

    qcom_dsp_add_device(TYPE_QCOM_Q6_CC, ADSP_Q6_CC_BASE);

    qcom_dsp_add_tcsr(&tcsr);
    qcom_dsp_add_rng_ee();
    qcom_dsp_add_qdsp6ss_pub(&pub);

    memory_region_init_ram(island, NULL, "llcc-island", variant->island_size,
                           &error_fatal);
    memory_region_add_subregion(sysmem, ADSP_LLCC_ISLAND_BASE, island);

    memory_region_init_ram(lpi_tcm, NULL, "lpass-lpi-tcm", ADSP_LPI_TCM_SIZE,
                           &error_fatal);
    memory_region_add_subregion(sysmem, ADSP_LPI_TCM_BASE, lpi_tcm);
}

static const Sm8975AdspVariant sm8975_adsp_variant = {
    .soc = "sm8975",
    .island_size = 0x007c0000,
    .devtree_size = 0x2c000,
    .chip_family_id = 0x00aa0000,
    .soc_hw_version = 0xa0230200,
    .qdsp6ss_version = 0x10020000,
};

static const Sm8975AdspVariant sm8950_adsp_variant = {
    .soc = "sm8950",
    .island_size = 0x005c0000,
    .devtree_size = 0x30000,
    .chip_family_id = 0x00ad0000,
    .soc_hw_version = 0xa02a0100,
    .qdsp6ss_version = 0x10050000,
};

static const QcomDspMachineInfo sm8975_adsp_info = {
    .desc = "SM8975 LPASS ADSP",
    .cpu_type = HEXAGON_CPU_TYPE_NAME("v83"),
    .cpus = 6,
    .rev = v83m_1_rev,
    .cfg = &sm8975_adsp,
    .kernel_addr = 0xa0000000,
    .variant = &sm8975_adsp_variant,
    .init_devices = sm8975_adsp_init_devices,
};

static const QcomDspMachineInfo sm8950_adsp_info = {
    .desc = "SM8950 LPASS ADSP",
    .cpu_type = HEXAGON_CPU_TYPE_NAME("v83"),
    .cpus = 6,
    .rev = v83m_1_rev,
    .cfg = &sm8975_adsp,
    .kernel_addr = 0xa0000000,
    .variant = &sm8950_adsp_variant,
    .init_devices = sm8975_adsp_init_devices,
};

static const TypeInfo sm8975_adsp_types[] = {
    {
        .name = TYPE_SM8975_ADSP_MACHINE,
        .parent = TYPE_QCOM_DSP_MACHINE,
        .class_init = qcom_dsp_class_init,
        .class_data = &sm8975_adsp_info,
    }, {
        .name = TYPE_SM8950_ADSP_MACHINE,
        .parent = TYPE_QCOM_DSP_MACHINE,
        .class_init = qcom_dsp_class_init,
        .class_data = &sm8950_adsp_info,
    },
};

DEFINE_TYPES(sm8975_adsp_types)
