/*
 * QTest for what the Qualcomm DSP machines have in common: the console, the
 * virtio-mmio transports and the QUP GENI serial engines.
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

#define QUP_GENI_STATUS 0x040
#define QUP_GENI_FW_REVISION_RO 0x068
#define QUP_UART_TX_TRANS_LEN 0x270
#define QUP_GENI_M_CMD0 0x600
#define QUP_GENI_TX_FIFO 0x700
#define QUP_UART_START_TX (0x1U << 27)
#define QUP_GENI_FW_REV_UART 0x201 /* UART protocol, revision 1 */

typedef struct QupPorts {
    const char *machine;
    /* The first block of engines the machine adds */
    uint64_t base;
    unsigned int count;
    uint64_t stride;
    /* The engine added after the first one */
    uint64_t second;
} QupPorts;

static const QupPorts qup_ports[] = {
    { "sa8775p-cdsp", 0x00b80000, 1, 0x4000, 0x00880000 },
    { "sc8480xp-nsp0", 0x07980000, 15, 0x4000, 0x07984000 },
    { "sa8797p-nsp0", 0x09b86000, 5, 0x2000, 0x09b88000 },
    { "sm8975-nsp", 0x08180000, 8, 0x4000, 0x08184000 },
};

static const char *const qcom_dsp_machines[] = {
    "qcs6490-cdsp",
    "sa8775p-cdsp",
    "sc8480xp-nsp0",
    "sa8797p-nsp0",
    "sm8975-nsp",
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

static void test_qup_ports(const void *data)
{
    const QupPorts *ports = data;
    g_autofree char *args = g_strdup_printf("-machine %s", ports->machine);

    qtest_start(args);
    for (unsigned int i = 0; i < ports->count; i++) {
        uint64_t base = ports->base + i * ports->stride;

        g_assert_cmphex(readl(base + QUP_GENI_FW_REVISION_RO), ==,
                        QUP_GENI_FW_REV_UART);
        /* What follows the registers of each engine is still stubbed out */
        g_assert_cmphex(readl(base + ports->stride - 4), ==, 0);
    }
    qtest_end();
}

static void qup_send(uint64_t base, const char *word)
{
    writel(base + QUP_UART_TX_TRANS_LEN, 2);
    writel(base + QUP_GENI_M_CMD0, QUP_UART_START_TX);
    writel(base + QUP_GENI_TX_FIFO, word[0] | word[1] << 8);
    /* Once the engine has answered, its backend has what it sent */
    readl(base + QUP_GENI_STATUS);
}

static void qup_check_file(const char *path, const char *expect)
{
    g_autofree char *got = NULL;

    g_assert_true(g_file_get_contents(path, &got, NULL, NULL));
    g_assert_cmpstr(got, ==, expect);
}

/* The engines take the second and following -serial, in the order added */
static void test_qup_serial(const void *data)
{
    const QupPorts *ports = data;
    g_autofree char *dir = g_dir_make_tmp("qcom-dsp-qup-XXXXXX", NULL);
    g_autofree char *first = g_build_filename(dir, "first", NULL);
    g_autofree char *second = g_build_filename(dir, "second", NULL);
    g_autofree char *args = g_strdup_printf(
        "-machine %s -serial null -serial file:%s -serial file:%s",
        ports->machine, first, second);

    qtest_start(args);
    qup_send(ports->base, "ab");
    qup_send(ports->second, "cd");
    qtest_end();

    qup_check_file(first, "ab");
    qup_check_file(second, "cd");
    g_assert_cmpint(g_remove(first), ==, 0);
    g_assert_cmpint(g_remove(second), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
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

    for (size_t i = 0; i < ARRAY_SIZE(qup_ports); i++) {
        g_autofree char *ports_path = NULL;
        g_autofree char *serial_path = NULL;

        ports_path = g_strdup_printf("/qcom-dsp/%s/qup-ports",
                                     qup_ports[i].machine);
        qtest_add_data_func(ports_path, &qup_ports[i], test_qup_ports);
        serial_path = g_strdup_printf("/qcom-dsp/%s/qup-serial",
                                      qup_ports[i].machine);
        qtest_add_data_func(serial_path, &qup_ports[i],
                            test_qup_serial);
    }

    qtest_add_data_func("/qcom-dsp/sm8975-nsp/tcm", NULL, test_tcm);

    return g_test_run();
}
