/*
 * QTest testcase for the CTU CAN FD PCI device (ctucan_pci)
 *
 * Both cores of the device are connected to one can-bus object, so core 0
 * sends and core 1 receives without a host CAN interface. The tests check
 * a plain transfer and the choice among several Ready TXT buffers: the
 * highest priority goes first, a buffer with priority 0 is sent as well,
 * and buffers of equal priority go out in the order of their index.
 *
 * Copyright (c) 2026 Yashaswin Sharma Puranik
 *     <puranikyashaswinsharma@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "libqtest.h"
#include "libqos/pci.h"
#include "libqos/pci-pc.h"

/* The same guard as in hw/net/can/ctucan_core.h. */
#if !HOST_BIG_ENDIAN
#define __LITTLE_ENDIAN_BITFIELD 1
#endif
#include "hw/net/can/ctu_can_fd_frame.h"
#include "hw/net/can/ctu_can_fd_regs.h"

/*
 * The bus id must differ from the link names "canbus0" and "canbus1",
 * else QEMU cannot resolve the second link without ambiguity.
 */
#define CTUCAN_QEMU_ARGS        "-object can-bus,id=qcan0 "             \
                                "-device ctucan_pci,addr=04.0,"         \
                                "canbus0=qcan0,canbus1=qcan0"

/* Slot of the device and the BAR that holds the cores (ctucan_pci.c). */
#define CTUCAN_DEVFN            QPCI_DEVFN(4, 0)
#define CTUCAN_CORES_BAR        1
/* Distance between two cores inside that BAR (CTUCAN_PCI_BYTES_PER_CORE). */
#define CTUCAN_CORE_SPAN        0x4000

#define CTUCAN_TX_CORE          0
#define CTUCAN_RX_CORE          1

#define CTUCAN_TXBUF_NUM        4
#define CTUCAN_TXBUF_SPAN       (CTU_CAN_FD_TXTB2_DATA_1 - \
                                 CTU_CAN_FD_TXTB1_DATA_1)

/* The frame sent from TXT buffer n has the standard identifier ID_BASE + n. */
#define CTUCAN_ID_BASE          0x100

/* RWCNT does not count FRAME_FORM_W: identifier and two timestamps. */
#define CTUCAN_EMPTY_FRAME_RWCNT 3

typedef struct CtuCanTest {
    QTestState *qts;
    QPCIBus *pcibus;
    QPCIDevice *dev;
    QPCIBar bar;
} CtuCanTest;

static uint32_t ctucan_read(CtuCanTest *t, int core, uint32_t reg)
{
    return qpci_io_readl(t->dev, t->bar, core * CTUCAN_CORE_SPAN + reg);
}

static void ctucan_write(CtuCanTest *t, int core, uint32_t reg, uint32_t val)
{
    qpci_io_writel(t->dev, t->bar, core * CTUCAN_CORE_SPAN + reg, val);
}

static void ctucan_enable_core(CtuCanTest *t, int core)
{
    union ctu_can_fd_mode_settings mode;

    /* A core that is not enabled drops every frame from the bus. */
    mode.u32 = 0;
    mode.s.fde = 1;
    mode.s.ena = 1;
    ctucan_write(t, core, CTU_CAN_FD_MODE, mode.u32);
}

static void ctucan_start(CtuCanTest *t)
{
    union ctu_can_fd_device_id_version idver;

    t->qts = qtest_init(CTUCAN_QEMU_ARGS);
    t->pcibus = qpci_new_pc(t->qts, NULL);
    t->dev = qpci_device_find(t->pcibus, CTUCAN_DEVFN);
    g_assert_nonnull(t->dev);
    qpci_device_enable(t->dev);
    t->bar = qpci_iomap(t->dev, CTUCAN_CORES_BAR, NULL);

    idver.u32 = ctucan_read(t, CTUCAN_TX_CORE, CTU_CAN_FD_DEVICE_ID);
    g_assert_cmphex(idver.s.device_id, ==, CTU_CAN_FD_ID);

    ctucan_enable_core(t, CTUCAN_TX_CORE);
    ctucan_enable_core(t, CTUCAN_RX_CORE);
}

static void ctucan_stop(CtuCanTest *t)
{
    g_free(t->dev);
    qpci_free_pc(t->pcibus);
    qtest_quit(t->qts);
}

static uint32_t ctucan_txbuf_base(unsigned buf)
{
    return CTU_CAN_FD_TXTB1_DATA_1 + buf * CTUCAN_TXBUF_SPAN;
}

/* Write an empty standard frame with identifier ID_BASE + buf into a buffer. */
static void ctucan_fill_txbuf(CtuCanTest *t, unsigned buf)
{
    union ctu_can_fd_frame_form_w form;
    union ctu_can_fd_identifier_w ident;
    uint32_t base = ctucan_txbuf_base(buf);

    form.u32 = 0;
    form.s.dlc = 0;
    form.s.rwcnt = CTUCAN_EMPTY_FRAME_RWCNT;
    ident.u32 = 0;
    ident.s.identifier_base = CTUCAN_ID_BASE + buf;

    ctucan_write(t, CTUCAN_TX_CORE, base + CTU_CAN_FD_FRAME_FORM_W, form.u32);
    ctucan_write(t, CTUCAN_TX_CORE, base + CTU_CAN_FD_IDENTIFIER_W,
                 ident.u32);
}

/* prio[n] is the priority of TXT buffer n (TXTnP, a higher value wins). */
static void ctucan_set_priorities(CtuCanTest *t, const unsigned *prio)
{
    union ctu_can_fd_tx_priority p;

    p.u32 = 0;
    p.s.txt1p = prio[0];
    p.s.txt2p = prio[1];
    p.s.txt3p = prio[2];
    p.s.txt4p = prio[3];
    ctucan_write(t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_PRIORITY, p.u32);
}

/*
 * Set the buffers in "mask" (bit n is buffer n) to Ready with one write,
 * so that all of them are Ready when the core picks the first one.
 * The model sends all Ready buffers inside that write.
 *
 * This is a simplification of the current model. A real device needs time
 * to transfer a frame over the bus, so a buffer stays TXT_RDY for a while
 * and the frame reaches the other core later. If the model is extended to
 * emulate this time, the callers must wait before they check the result.
 * See the comments marked "Bus time" below.
 */
static void ctucan_make_ready(CtuCanTest *t, unsigned mask)
{
    union ctu_can_fd_tx_command cmd;
    union ctu_can_fd_tx_command first;
    unsigned i;

    cmd.u32 = 0;
    cmd.s.txcr = 1;
    first.u32 = 0;
    first.s.txb1 = 1;
    for (i = 0; i < CTUCAN_TXBUF_NUM; i++) {
        if (mask & (1u << i)) {
            cmd.u32 |= first.u32 << i;
        }
    }
    ctucan_write(t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_COMMAND, cmd.u32);
}

/* The four bits of buffer n in TX_STATUS (TX1S to TX4S). */
static unsigned ctucan_txbuf_state(CtuCanTest *t, unsigned buf)
{
    uint32_t status = ctucan_read(t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_STATUS);

    return extract32(status, buf * 4, 4);
}

static unsigned ctucan_rx_frame_count(CtuCanTest *t)
{
    union ctu_can_fd_rx_status_rx_settings rx;

    rx.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_STATUS);
    return rx.s.rxfrc;
}

/* Take one empty frame out of the RX FIFO of core 1, return its id. */
static unsigned ctucan_pop_empty_frame(CtuCanTest *t)
{
    union ctu_can_fd_frame_form_w form;
    union ctu_can_fd_identifier_w ident;
    unsigned i;

    form.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    ident.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    g_assert_cmpuint(form.s.dlc, ==, 0);
    g_assert_cmpuint(form.s.rwcnt, ==, CTUCAN_EMPTY_FRAME_RWCNT);
    g_assert_cmpuint(form.s.ide, ==, 0);

    /* The rest of the frame: the two timestamp words. */
    for (i = 0; i < form.s.rwcnt - 1; i++) {
        ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    }
    return ident.s.identifier_base;
}

/*
 * Fill all four TXT buffers, set their priorities, make the buffers in
 * "mask" Ready at once, and check that core 1 received exactly "count"
 * frames from the buffers listed in "order", in that order.
 */
static void ctucan_test_order(const unsigned *prio, unsigned mask,
                              const unsigned *order, unsigned count)
{
    CtuCanTest t;
    unsigned i;

    ctucan_start(&t);
    for (i = 0; i < CTUCAN_TXBUF_NUM; i++) {
        ctucan_fill_txbuf(&t, i);
    }
    ctucan_set_priorities(&t, prio);
    ctucan_make_ready(&t, mask);

    /*
     * Bus time: the checks below read the state right after the write.
     * With a model that emulates the time on the bus, the test must first
     * wait here for the RX interrupt of core 1, or for RBNEI in its
     * INT_STAT, with a timeout, and advance the clock of QEMU meanwhile.
     */

    /*
     * Every Ready buffer was sent and is now TX OK.
     *
     * Bus time: with such a model a buffer can still be TXT_RDY here. The
     * test must then wait again, with a timeout and a clock advance, until
     * the buffer is TXT_TOK.
     */
    g_assert_cmpuint(ctucan_read(&t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_FR_CTR),
                     ==, count);
    for (i = 0; i < CTUCAN_TXBUF_NUM; i++) {
        if (mask & (1u << i)) {
            g_assert_cmpuint(ctucan_txbuf_state(&t, i), ==, TXT_TOK);
        }
    }

    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, count);
    g_assert_cmpuint(ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_FR_CTR),
                     ==, count);
    for (i = 0; i < count; i++) {
        g_assert_cmphex(ctucan_pop_empty_frame(&t), ==,
                        CTUCAN_ID_BASE + order[i]);
    }
    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, 0);

    ctucan_stop(&t);
}

/* One frame with an extended identifier and 8 data bytes, core 0 to 1. */
static void test_tx_rx_basic(void)
{
    const unsigned prio[] = { 1, 0, 0, 0 };
    const uint32_t data[] = { 0x44332211, 0x88776655 };
    union ctu_can_fd_frame_form_w form;
    union ctu_can_fd_identifier_w ident;
    uint32_t base = ctucan_txbuf_base(0);
    CtuCanTest t;
    unsigned i;

    ctucan_start(&t);

    form.u32 = 0;
    form.s.dlc = 8;
    form.s.ide = 1;
    form.s.rwcnt = 5;
    ident.u32 = 0;
    ident.s.identifier_base = 0x123;
    ident.s.identifier_ext = 0x2345;
    ctucan_write(&t, CTUCAN_TX_CORE, base + CTU_CAN_FD_FRAME_FORM_W,
                 form.u32);
    ctucan_write(&t, CTUCAN_TX_CORE, base + CTU_CAN_FD_IDENTIFIER_W,
                 ident.u32);
    for (i = 0; i < ARRAY_SIZE(data); i++) {
        ctucan_write(&t, CTUCAN_TX_CORE,
                     base + CTU_CAN_FD_DATA_1_4_W + i * 4, data[i]);
    }

    /* TXT1P = 1 is the reset value given in the datasheet. */
    ctucan_set_priorities(&t, prio);
    ctucan_make_ready(&t, 1u << 0);

    /*
     * Bus time: as in ctucan_test_order(), a model that emulates the time
     * on the bus needs a wait for the end of the transfer here.
     */
    g_assert_cmpuint(ctucan_read(&t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_FR_CTR),
                     ==, 1);
    g_assert_cmpuint(ctucan_txbuf_state(&t, 0), ==, TXT_TOK);
    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, 1);

    form.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    g_assert_cmpuint(form.s.dlc, ==, 8);
    g_assert_cmpuint(form.s.ide, ==, 1);
    g_assert_cmpuint(form.s.fdf, ==, 0);
    g_assert_cmpuint(form.s.rwcnt, ==, 5);
    ident.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    g_assert_cmphex(ident.s.identifier_base, ==, 0x123);
    g_assert_cmphex(ident.s.identifier_ext, ==, 0x2345);

    /* Skip the two timestamp words, then compare the data. */
    ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    for (i = 0; i < ARRAY_SIZE(data); i++) {
        g_assert_cmphex(ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA),
                        ==, data[i]);
    }
    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, 0);

    ctucan_stop(&t);
}

/* One Ready buffer with priority 0 is sent. */
static void test_prio0_single(void)
{
    const unsigned prio[] = { 0, 0, 0, 0 };
    const unsigned order[] = { 1 };

    ctucan_test_order(prio, 1u << 1, order, ARRAY_SIZE(order));
}

/* All four buffers Ready with priority 0: they go in the order of index. */
static void test_prio0_index_order(void)
{
    const unsigned prio[] = { 0, 0, 0, 0 };
    const unsigned order[] = { 0, 1, 2, 3 };

    ctucan_test_order(prio, 0xf, order, ARRAY_SIZE(order));
}

/* All four buffers Ready with different priorities: the highest first. */
static void test_prio_order(void)
{
    const unsigned prio[] = { 1, 4, 7, 2 };
    const unsigned order[] = { 2, 1, 3, 0 };

    ctucan_test_order(prio, 0xf, order, ARRAY_SIZE(order));
}

/*
 * All four buffers Ready with priorities 3, 7, 3 and 0: the 7 goes first,
 * then the two buffers with priority 3 by index, then the 0.
 */
static void test_prio_order_with_prio0(void)
{
    const unsigned prio[] = { 3, 7, 3, 0 };
    const unsigned order[] = { 1, 0, 2, 3 };

    ctucan_test_order(prio, 0xf, order, ARRAY_SIZE(order));
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    qtest_add_func("/net/ctucan/tx_rx_basic", test_tx_rx_basic);
    qtest_add_func("/net/ctucan/tx_prio0_single", test_prio0_single);
    qtest_add_func("/net/ctucan/tx_prio0_index_order",
                   test_prio0_index_order);
    qtest_add_func("/net/ctucan/tx_prio_order", test_prio_order);
    qtest_add_func("/net/ctucan/tx_prio_order_with_prio0",
                   test_prio_order_with_prio0);

    return g_test_run();
}
