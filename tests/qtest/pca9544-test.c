/*
 * QTest testcase for the PCA9544 4-channel I2C mux with interrupt logic
 *
 * Copyright (c) 2026 9elements
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "libqtest-single.h"
#include "libqos/qgraph.h"
#include "libqos/i2c.h"

#define PCA9544_TEST_ID   "pca9544-test"
#define PCA9544_TEST_ADDR 0x70
#define PCA9544_TEST_PATH "/machine/peripheral/" PCA9544_TEST_ID

/* INTn and INT are active low: level 0 is asserted. */
#define INT_ASSERTED   0
#define INT_RELEASED   1

/*
 * The mux has no register pointer; reads return the control byte and writes use
 * the last byte received.
 */
static uint8_t pca9544_get(QI2CDevice *dev)
{
    uint8_t val;

    qi2c_recv(dev, &val, 1);
    return val;
}

static void pca9544_set(QI2CDevice *dev, uint8_t val)
{
    qi2c_send(dev, &val, 1);
}

static void pca9544_set_int(unsigned chan, int level)
{
    qtest_set_irq_in(global_qtest, PCA9544_TEST_PATH, "interrupt", chan, level);
}

static void test_channel_select(void *obj, void *data, QGuestAllocator *alloc)
{
    QI2CDevice *dev = (QI2CDevice *)obj;

    g_assert_cmphex(pca9544_get(dev), ==, 0x00);

    pca9544_set(dev, 0x05); /* channel 1 */
    g_assert_cmphex(pca9544_get(dev), ==, 0x05);

    pca9544_set(dev, 0x07); /* channel 3 */
    g_assert_cmphex(pca9544_get(dev), ==, 0x07);

    pca9544_set(dev, 0xff); /* RO + reserved bits must read back as zero */
    g_assert_cmphex(pca9544_get(dev), ==, 0x07);

    pca9544_set(dev, 0x00);
    g_assert_cmphex(pca9544_get(dev), ==, 0x00);
}

static void test_last_byte_wins(void *obj, void *data, QGuestAllocator *alloc)
{
    QI2CDevice *dev = (QI2CDevice *)obj;

    uint8_t buf[] = { 0x04, 0x05, 0x07 };

    qi2c_send(dev, buf, sizeof(buf));
    g_assert_cmphex(pca9544_get(dev), ==, 0x07);
}

/*
 * The interrupt status is reported in the upper nibble (INT3..INT0).
 */
static void test_interrupt_status(void *obj, void *data, QGuestAllocator *alloc)
{
    QI2CDevice *dev = (QI2CDevice *)obj;

    pca9544_set_int(1, INT_ASSERTED);
    g_assert_cmphex(pca9544_get(dev), ==, 0x20);

    pca9544_set(dev, 0x04);
    pca9544_set_int(3, INT_ASSERTED);
    g_assert_cmphex(pca9544_get(dev), ==, 0xa4); /* INT3 | INT1 | channel 0 */

    pca9544_set_int(1, INT_RELEASED);
    g_assert_cmphex(pca9544_get(dev), ==, 0x84); /* INT3 | channel 0 */
}

/* The INT output is pulled low while any channel interrupt is active. */
static void test_interrupt_output(void *obj, void *data, QGuestAllocator *alloc)
{
    qtest_irq_intercept_out_named(global_qtest, PCA9544_TEST_PATH,
                                  "interrupt-out");

    /*
     * Interception starts with no recorded level, so drive an idle input
     * first to make the mux publish the released state of its output.
     */
    pca9544_set_int(0, INT_RELEASED);
    g_assert_true(get_irq(0));

    pca9544_set_int(0, INT_ASSERTED);
    g_assert_false(get_irq(0));

    pca9544_set_int(2, INT_ASSERTED);
    g_assert_false(get_irq(0));

    pca9544_set_int(0, INT_RELEASED);
    g_assert_false(get_irq(0));
    pca9544_set_int(2, INT_RELEASED);
    g_assert_true(get_irq(0));
}

static void pca9544_register_nodes(void)
{
    QOSGraphEdgeOptions opts = {
        .extra_device_opts = "id=" PCA9544_TEST_ID ",address=0x70"
    };
    add_qi2c_address(&opts, &(QI2CAddress) { PCA9544_TEST_ADDR });

    qos_node_create_driver("pca9544", i2c_device_create);
    qos_node_consumes("pca9544", "i2c-bus", &opts);

    qos_add_test("channel-select", "pca9544", test_channel_select, NULL);
    qos_add_test("last-byte-wins", "pca9544", test_last_byte_wins, NULL);
    qos_add_test("interrupt-status", "pca9544", test_interrupt_status, NULL);
    qos_add_test("interrupt-output", "pca9544", test_interrupt_output, NULL);
}
libqos_init(pca9544_register_nodes);
