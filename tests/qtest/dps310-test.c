/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * QTest testcase for the Infineon DPS310 pressure and temperature sensor
 *
 * Copyright (c) 2026 Vaibhav Chahar <vaibhav.chahar26@gmail.com>
 */

#include "qemu/osdep.h"
#include "libqos/qgraph.h"
#include "libqos/i2c.h"

#define DPS310_ADDR         0x76
#define DPS310_RDY_ALL      0xf0 /* COEF_RDY | SENSOR_RDY | TMP_RDY | PRS_RDY */

#define DPS310_PRS_B2       0x00
#define DPS310_PRS_B1       0x01
#define DPS310_PRS_B0       0x02
#define DPS310_TMP_B2       0x03
#define DPS310_TMP_B1       0x04
#define DPS310_TMP_B0       0x05
#define DPS310_PRS_CFG      0x06
#define DPS310_TMP_CFG      0x07
#define DPS310_MEAS_CFG     0x08
#define DPS310_CFG_REG      0x09
#define DPS310_RESET        0x0c
#define DPS310_COEF_BASE    0x10
#define DPS310_COEF_SRC     0x28
#define DPS310_UNDOC_REG    0x32

#define DPS310_RESET_MAGIC  0x09 /* BIT(0) | BIT(3) */

/* verify default values of registers at startup */
static void test_defaults(void *obj, void *data, QGuestAllocator *alloc)
{
    QI2CDevice *i2cdev = (QI2CDevice *)obj;

    g_assert_cmphex(i2c_get8(i2cdev, DPS310_MEAS_CFG), ==, DPS310_RDY_ALL);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_CFG_REG), ==, 0x00);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_TMP_CFG), ==, 0x80);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_PRS_CFG), ==, 0x00);
}

static void rw_regs_test(void *obj, void *data, QGuestAllocator *alloc)
{
    QI2CDevice *i2cdev = (QI2CDevice *)obj;

    i2c_set8(i2cdev, DPS310_CFG_REG, 0x33);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_CFG_REG), ==, 0x33);

    i2c_set8(i2cdev, DPS310_TMP_CFG, 0x44);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_TMP_CFG), ==, 0x44);

    i2c_set8(i2cdev, DPS310_MEAS_CFG, 0x55);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_MEAS_CFG), ==, 0x55);

    i2c_set8(i2cdev, DPS310_PRS_CFG, 0x66);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_PRS_CFG), ==, 0x66);
}

static void test_reset(void *obj, void *data, QGuestAllocator *alloc)
{
    QI2CDevice *i2cdev = (QI2CDevice *)obj;

    /* pass values to registers */
    i2c_set8(i2cdev, DPS310_CFG_REG, 0x33);
    i2c_set8(i2cdev, DPS310_TMP_CFG, 0x44);
    i2c_set8(i2cdev, DPS310_MEAS_CFG, 0x55);
    i2c_set8(i2cdev, DPS310_PRS_CFG, 0x66);

    /*
     * pass any non-magic value to reset reg and confirm values of reg
     * remain same
     */
    i2c_set8(i2cdev, DPS310_RESET, 0x01);

    g_assert_cmphex(i2c_get8(i2cdev, DPS310_CFG_REG), ==, 0x33);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_TMP_CFG), ==, 0x44);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_MEAS_CFG), ==, 0x55);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_PRS_CFG), ==, 0x66);

    /* Pass magic value to reset reg */
    i2c_set8(i2cdev, DPS310_RESET, DPS310_RESET_MAGIC);

    /* confirm that it reset the registers to default values */
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_CFG_REG), ==, 0x00);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_TMP_CFG), ==, 0x80);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_MEAS_CFG), ==, DPS310_RDY_ALL);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_PRS_CFG), ==, 0x00);
}

static void ro_regs_test(void *obj, void *data, QGuestAllocator *alloc)
{
    QI2CDevice *i2cdev = (QI2CDevice *)obj;

    /* passing the set command should have no effect on the read-only regs */
    i2c_set8(i2cdev, DPS310_PRS_B2, 0x33);
    i2c_set8(i2cdev, DPS310_PRS_B1, 0x44);
    i2c_set8(i2cdev, DPS310_PRS_B0, 0x66);
    i2c_set8(i2cdev, DPS310_TMP_B2, 0x55);
    i2c_set8(i2cdev, DPS310_TMP_B1, 0x77);
    i2c_set8(i2cdev, DPS310_TMP_B0, 0x88);
    i2c_set8(i2cdev, DPS310_COEF_SRC, 0xcc);
    i2c_set8(i2cdev, DPS310_UNDOC_REG, 0xdd);

    g_assert_cmphex(i2c_get8(i2cdev, DPS310_PRS_B2), ==, 0xfe);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_PRS_B1), ==, 0x2f);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_PRS_B0), ==, 0xee);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_TMP_B2), ==, 0x02);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_TMP_B1), ==, 0x69);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_TMP_B0), ==, 0xa6);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_COEF_SRC), ==, 0x90);
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_UNDOC_REG), ==, 0x02);

    /*
     * makes sure that any of the 18 calibration bytes isn't overwritten,
     * also tests COEF_BASE
     */
    static const uint8_t coef_defaults[] = {
        0x0e, 0x1e, 0xdd, 0x13, 0xca, 0x5f, 0x21, 0x52,
        0xf9, 0xc6, 0x04, 0xd1, 0xdb, 0x47, 0x00, 0x5b,
        0xfb, 0x3a
    };

    for (size_t i = 0; i < sizeof(coef_defaults); i++) {
        uint8_t reg = DPS310_COEF_BASE + i;

        /* set the flipped default bit value and confirm it ignores it */
        i2c_set8(i2cdev, reg, coef_defaults[i] ^ 0xff);
        g_assert_cmphex(i2c_get8(i2cdev, reg), ==, coef_defaults[i]);
    }
}

static void oob_test(void *obj, void *data, QGuestAllocator *alloc)
{
    QI2CDevice *i2cdev = (QI2CDevice *)obj;

    /* any out of bounds write on reg are ignored and returns 0xff */
    i2c_set8(i2cdev, 0x33, 0x55);
    g_assert_cmphex(i2c_get8(i2cdev, 0x33), ==, 0xff);

    /* last reg must remain untouched */
    g_assert_cmphex(i2c_get8(i2cdev, DPS310_UNDOC_REG), ==, 0x02);
}

/* handles the default branch in dps310_read() */
static void unimp_reg_test(void *obj, void *data, QGuestAllocator *alloc)
{
    QI2CDevice *i2cdev = (QI2CDevice *)obj;

    /* across 0x00...0x32 there are 21 addresses missing from dps310_read() */
    static const uint8_t unimp_regs[] = {
        0x0a, 0x0b, DPS310_RESET, 0x0d, 0x0e, 0x0f,
        0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
        0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31
    };

    for (size_t i = 0; i < sizeof(unimp_regs); i++) {
        g_assert_cmphex(i2c_get8(i2cdev, unimp_regs[i]), ==, 0xff);
    }
}

static void dps310_register_nodes(void)
{
    QOSGraphEdgeOptions opts = {
        .extra_device_opts = "address=0x76"
    };
    add_qi2c_address(&opts, &(QI2CAddress) {DPS310_ADDR});

    qos_node_create_driver("dps310", i2c_device_create);
    qos_node_consumes("dps310", "i2c-bus", &opts);

    qos_add_test("defaults_test", "dps310", test_defaults, NULL);
    qos_add_test("rw_regs_test", "dps310", rw_regs_test, NULL);
    qos_add_test("reset_test", "dps310", test_reset, NULL);
    qos_add_test("ro_regs_test", "dps310", ro_regs_test, NULL);
    qos_add_test("oob_test", "dps310", oob_test, NULL);
    qos_add_test("unimp_reg_test", "dps310", unimp_reg_test, NULL);
}
libqos_init(dps310_register_nodes);
