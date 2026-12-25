/*
 * QTest for what the Qualcomm DSP machines have in common: the console and
 * the virtio-mmio transports.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "libqtest.h"
#include "libqtest-single.h"
#include "hw/hexagon/hexagon.h"
#include "hw/hexagon/machine_cfg_sm8975_nsp.h.inc"

#define QCOM_DSP_UART_BASE 0x37000000
#define QCOM_DSP_VIRTIO_BASE 0x37010000
#define QCOM_DSP_VIRTIO_STRIDE 0x1000
#define QCOM_DSP_VIRTIO_COUNT 8

#define PL011_UARTPERIPHID0 0xfe0
#define PL011_PERIPHID0 0x11

#define VIRTIO_MMIO_MAGIC_VALUE 0x000
#define VIRTIO_MMIO_DEVICE_ID 0x008
#define VIRTIO_MAGIC 0x74726976 /* "virt" */

static const char *const qcom_dsp_machines[] = {
    "qcs6490-cdsp",
    "sa8775p-cdsp",
    "sc8480xp-nsp0",
    "sa8797p-nsp0",
    "sm8975-nsp",
    "sar2230p-adsp",
};

static void test_console(const void *machine)
{
    g_autofree char *args = g_strdup_printf("-machine %s",
                                            (const char *)machine);

    qtest_start(args);
    g_assert_cmphex(readl(QCOM_DSP_UART_BASE + PL011_UARTPERIPHID0), ==,
                    PL011_PERIPHID0);
    qtest_end();
}

static void test_virtio_slots(const void *machine)
{
    g_autofree char *args = g_strdup_printf("-machine %s",
                                            (const char *)machine);

    qtest_start(args);
    for (int i = 0; i < QCOM_DSP_VIRTIO_COUNT; i++) {
        uint64_t base = QCOM_DSP_VIRTIO_BASE + i * QCOM_DSP_VIRTIO_STRIDE;

        g_assert_cmphex(readl(base + VIRTIO_MMIO_MAGIC_VALUE), ==,
                        VIRTIO_MAGIC);
        /* No backend is attached, so the transport is empty. */
        g_assert_cmpuint(readl(base + VIRTIO_MMIO_DEVICE_ID), ==, 0);
    }
    qtest_end();
}

/* A drive is attached to a virtio transport without any -device. */
static void test_default_drive(const void *machine)
{
    g_autofree char *args = g_strdup_printf(
        "-machine %s -drive if=virtio,file=null-co://,format=raw",
        (const char *)machine);
    int found = 0;

    qtest_start(args);
    for (int i = 0; i < QCOM_DSP_VIRTIO_COUNT; i++) {
        uint64_t base = QCOM_DSP_VIRTIO_BASE + i * QCOM_DSP_VIRTIO_STRIDE;

        /* virtio-blk is device ID 2 */
        found += readl(base + VIRTIO_MMIO_DEVICE_ID) == 2;
    }
    g_assert_cmpint(found, ==, 1);
    qtest_end();
}

static void test_tcm(const void *unused)
{
    uint64_t base = (uint64_t)sm8975_nsp.cfgtable.l2tcm_base << 16;

    qtest_start("-machine sm8975-nsp");
    writel(base, 0xdeadbeef);
    writel(base + sm8975_nsp.l2tcm_size - 4, 0xcafef00d);
    g_assert_cmphex(readl(base), ==, 0xdeadbeef);
    g_assert_cmphex(readl(base + sm8975_nsp.l2tcm_size - 4), ==, 0xcafef00d);
    qtest_end();
}

typedef struct TcsrCase {
    const char *machine;
    uint64_t mutex_base;
    uint64_t soc_hw_version;
    uint32_t version;
    uint32_t owner_mask;
} TcsrCase;

/* Where the TCSR has its mutexes, and its SoC version, in each SoC */
static const TcsrCase tcsr_cases[] = {
    { "qcs6490-cdsp", 0x01f40000, 0x01fc8000, 0x60180100, 0xff },
    { "sa8775p-cdsp", 0x01f40000, 0x01fc8000, 0x60190200, 0xff },
    { "sc8480xp-nsp0", 0x01f40000, 0x01fc8000, 0xa0190200, 0xffff },
    { "sa8797p-nsp0", 0x01f40000, 0x01fc8000, 0xa0170201, 0xffff },
    { "sm8975-nsp", 0x03ad3000, 0x03ad1000, 0xa0230200, 0xffff },
    { "sar2230p-adsp", 0x01f40000, 0x01fc8000, 0xa01f0100, 0xffff },
};

static void test_tcsr(const void *data)
{
    const TcsrCase *c = data;
    g_autofree char *args = g_strdup_printf("-machine %s", c->machine);
    uint64_t lock = c->mutex_base + 3 * 0x1000;

    qtest_start(args);
    g_assert_cmphex(readl(c->soc_hw_version), ==, c->version);
    /* A mutex is taken by a write of an owner if it is free */
    g_assert_cmphex(readl(lock), ==, 0);
    writel(lock, 3);
    writel(lock, 2);
    g_assert_cmphex(readl(lock), ==, 3);
    writel(lock, 0);
    g_assert_cmphex(readl(lock), ==, 0);
    /* The owner has 8 or 16 bits */
    writel(lock, 0x1ff);
    g_assert_cmphex(readl(lock), ==, 0x1ff & c->owner_mask);
    qtest_end();
}

/* Registers of the QDSP6SS public control registers */
#define PUB_VERSION 0x000
#define PUB_BOOT_PARAMS 0x060
#define PUB_BOOT_CMD 0x404
#define PUB_BOOT_STATUS 0x408
#define PUB_MEM_CFG 0x430
#define PUB_MEM_CMD 0x434
#define PUB_MEM_STATUS 0x438
#define PUB_VEC_VU_CBCR 0x6b0
#define PUB_DPM_CTL 0x800
#define PUB_DPM_STOP_STATUS 0x804

typedef struct PubCase {
    const char *machine;
    uint64_t base;
    uint32_t version;
    uint32_t devtree_base;
    uint32_t chip_family_id;
    uint32_t devtree_size;
} PubCase;

/* The QDSP6SS public registers, which tell the boot code where its tree is */
static const PubCase pub_cases[] = {
    { "sar2230p-adsp", 0x06c00000, 0x40020000, 0x9e000000, 0x00a30000,
      0x20000 },
};

static void test_qdsp6ss_pub(const void *data)
{
    const PubCase *c = data;
    g_autofree char *args = g_strdup_printf("-machine %s", c->machine);
    uint64_t base = c->base;

    qtest_start(args);

    g_assert_cmphex(readl(base + PUB_VERSION), ==, c->version);
    /* VERSION is read only */
    writel(base + PUB_VERSION, 0);
    g_assert_cmphex(readl(base + PUB_VERSION), ==, c->version);

    g_assert_cmphex(readl(base + PUB_BOOT_PARAMS + 0), ==, c->devtree_base);
    g_assert_cmphex(readl(base + PUB_BOOT_PARAMS + 8), ==, c->chip_family_id);
    g_assert_cmphex(readl(base + PUB_BOOT_PARAMS + 12), ==, 0x100);
    g_assert_cmphex(readl(base + PUB_BOOT_PARAMS + 20), ==, c->devtree_size);

    /* The boot sequence completes at once, and its status is read only */
    g_assert_cmphex(readl(base + PUB_BOOT_STATUS), ==, 0);
    writel(base + PUB_BOOT_CMD, 1);
    g_assert_cmphex(readl(base + PUB_BOOT_STATUS), ==, 1);
    writel(base + PUB_BOOT_STATUS, 0);
    g_assert_cmphex(readl(base + PUB_BOOT_STATUS), ==, 1);
    writel(base + PUB_BOOT_CMD, 0);
    g_assert_cmphex(readl(base + PUB_BOOT_STATUS), ==, 0);

    /* The clock is off until it is enabled */
    g_assert_cmphex(readl(base + PUB_VEC_VU_CBCR), ==, 0x80000000);
    writel(base + PUB_VEC_VU_CBCR, 1);
    g_assert_cmphex(readl(base + PUB_VEC_VU_CBCR), ==, 1);
    writel(base + PUB_VEC_VU_CBCR, 0);
    g_assert_cmphex(readl(base + PUB_VEC_VU_CBCR), ==, 0x80000000);

    /* The status of an enable register follows it */
    g_assert_cmphex(readl(base + PUB_DPM_STOP_STATUS), ==, 1);
    writel(base + PUB_DPM_CTL, 0);
    g_assert_cmphex(readl(base + PUB_DPM_STOP_STATUS), ==, 0);

    /* MEM_CMD applies MEM_CFG to the cores and the peripherals */
    g_assert_cmphex(readl(base + PUB_MEM_STATUS), ==, 0x001f001f);
    writel(base + PUB_MEM_CFG, 0);
    writel(base + PUB_MEM_CMD, 1);
    g_assert_cmphex(readl(base + PUB_MEM_STATUS), ==, 0x001f0000);
    writel(base + PUB_MEM_CMD, 2);
    g_assert_cmphex(readl(base + PUB_MEM_STATUS), ==, 0);

    qtest_end();
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    for (size_t i = 0; i < ARRAY_SIZE(qcom_dsp_machines); i++) {
        const char *name = qcom_dsp_machines[i];
        g_autofree char *console_path =
            g_strdup_printf("/qcom-dsp/%s/console", name);
        g_autofree char *slots_path =
            g_strdup_printf("/qcom-dsp/%s/virtio-slots", name);
        g_autofree char *drive_path =
            g_strdup_printf("/qcom-dsp/%s/default-drive", name);

        qtest_add_data_func(console_path, name, test_console);
        qtest_add_data_func(slots_path, name, test_virtio_slots);
        qtest_add_data_func(drive_path, name, test_default_drive);
    }

    qtest_add_data_func("/qcom-dsp/sm8975-nsp/tcm", NULL, test_tcm);

    for (int i = 0; i < ARRAY_SIZE(tcsr_cases); i++) {
        g_autofree char *path = g_strdup_printf("/qcom-dsp/%s/tcsr",
                                                tcsr_cases[i].machine);

        qtest_add_data_func(path, &tcsr_cases[i], test_tcsr);
    }

    for (int i = 0; i < ARRAY_SIZE(pub_cases); i++) {
        g_autofree char *path = g_strdup_printf("/qcom-dsp/%s/qdsp6ss-pub",
                                                pub_cases[i].machine);

        qtest_add_data_func(path, &pub_cases[i], test_qdsp6ss_pub);
    }

    return g_test_run();
}
