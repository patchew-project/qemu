/*
 * QTest testcase for the CTU CAN FD PCI device (ctucan_pci)
 *
 * Both cores of the device are connected to one can-bus object, so core 0
 * sends and core 1 receives without a host CAN interface. The tests check
 * a plain transfer, a CAN FD transfer, the choice among several Ready TXT
 * buffers, the reuse of a TXT buffer, the RX FIFO when it gets full and
 * the INTx pin that the two cores share.
 *
 * Copyright (c) 2026 Yashaswin Sharma Puranik
 *     <puranikyashaswinsharma@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "qemu/host-utils.h"
#include "libqtest.h"
#include "libqos/pci.h"
#include "libqos/pci-pc.h"
#include "standard-headers/linux/pci_regs.h"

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

/* INT_MASK_CLR and INT_STAT have 12 bits. */
#define CTUCAN_INT_ALL          0xfff

/* The frame sent from TXT buffer n has the standard identifier ID_BASE + n. */
#define CTUCAN_ID_BASE          0x100

/* RWCNT does not count FRAME_FORM_W: identifier and two timestamps. */
#define CTUCAN_EMPTY_FRAME_RWCNT 3
/* Words that an empty frame takes in the RX FIFO, FRAME_FORM_W included. */
#define CTUCAN_EMPTY_FRAME_WORDS (CTUCAN_EMPTY_FRAME_RWCNT + 1)

/* Data words of a CAN FD frame with 64 data bytes. */
#define CTUCAN_FD_DATA_WORDS    16

/*
 * The test moves the virtual clock in steps of 10 us. Each frame that it
 * waits for may take 100 ms of virtual time. A frame with 8 data bytes
 * takes about 13 ms at 10 kbit/s.
 */
#define CTUCAN_WAIT_STEP_NS     10000
#define CTUCAN_WAIT_FRAME_NS    (100 * 1000 * 1000)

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
    union ctu_can_fd_int_mask_clr mask_clr;
    union ctu_can_fd_mode_settings mode;

    /* Do not depend on the reset value of INT_MASK. */
    mask_clr.u32 = 0;
    mask_clr.s.int_mask_clr = CTUCAN_INT_ALL;
    ctucan_write(t, core, CTU_CAN_FD_INT_MASK_CLR, mask_clr.u32);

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

/*
 * Write an empty standard frame with identifier ID_BASE + buf into a
 * buffer. RWCNT has no meaning in a TXT buffer, so it stays 0.
 */
static void ctucan_fill_txbuf(CtuCanTest *t, unsigned buf)
{
    union ctu_can_fd_frame_form_w form;
    union ctu_can_fd_identifier_w ident;
    uint32_t base = ctucan_txbuf_base(buf);

    form.u32 = 0;
    form.s.dlc = 0;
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
 * Write TX_COMMAND for the buffers in "mask" (bit n is buffer n), with one
 * write. "cmd" holds the command bit, one of TXCE, TXCR and TXCA.
 */
static void ctucan_txbuf_command(CtuCanTest *t, unsigned mask,
                                 union ctu_can_fd_tx_command cmd)
{
    union ctu_can_fd_tx_command first;
    unsigned i;

    first.u32 = 0;
    first.s.txb1 = 1;
    for (i = 0; i < CTUCAN_TXBUF_NUM; i++) {
        if (mask & (1u << i)) {
            cmd.u32 |= first.u32 << i;
        }
    }
    ctucan_write(t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_COMMAND, cmd.u32);
}

/*
 * Set the buffers in "mask" to Ready with one write. With separate writes
 * the core would not have all of them Ready when it picks the first one.
 *
 * The model sends all Ready buffers inside that write, so a frame takes no
 * bus time. A real device needs time for it. The callers wait for the
 * result with the ctucan_wait_*() functions below, so that their checks
 * also hold when the model takes time on the bus.
 */
static void ctucan_make_ready(CtuCanTest *t, unsigned mask)
{
    union ctu_can_fd_tx_command cmd;

    cmd.u32 = 0;
    cmd.s.txcr = 1;
    ctucan_txbuf_command(t, mask, cmd);
}

static uint32_t ctucan_tx_status(CtuCanTest *t)
{
    return ctucan_read(t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_STATUS);
}

/* The four bits of buffer n in TX_STATUS (TX1S to TX4S). */
static unsigned ctucan_txbuf_state(CtuCanTest *t, unsigned buf)
{
    return extract32(ctucan_tx_status(t), buf * 4, 4);
}

static unsigned ctucan_rx_frame_count(CtuCanTest *t)
{
    union ctu_can_fd_rx_status_rx_settings rx;

    rx.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_STATUS);
    return rx.s.rxfrc;
}

static void ctucan_skip_timestamps(CtuCanTest *t)
{
    ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
}

/* Take one empty frame out of the RX FIFO of core 1, return its id. */
static unsigned ctucan_pop_empty_frame(CtuCanTest *t)
{
    union ctu_can_fd_frame_form_w form;
    union ctu_can_fd_identifier_w ident;

    form.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    ident.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    g_assert_cmpuint(form.s.dlc, ==, 0);
    g_assert_cmpuint(form.s.rwcnt, ==, CTUCAN_EMPTY_FRAME_RWCNT);
    g_assert_cmpuint(form.s.ide, ==, 0);
    ctucan_skip_timestamps(t);
    return ident.s.identifier_base;
}

typedef enum CtuCanPoll {
    CTUCAN_PENDING,
    CTUCAN_DONE,
    CTUCAN_FAILED,
} CtuCanPoll;

typedef CtuCanPoll (*CtuCanCond)(CtuCanTest *t, unsigned arg);

/*
 * Sample "cond", and while it is pending, move the virtual clock by one
 * step and sample again. Give up after "frames" times CTUCAN_WAIT_FRAME_NS.
 * The sample after the last step counts. The clock moves only when the
 * test moves it. Return true when "cond" is done, and false when it
 * failed or the budget is used up.
 */
static bool ctucan_wait(CtuCanTest *t, CtuCanCond cond, unsigned arg,
                        unsigned frames)
{
    int64_t budget = (int64_t)frames * CTUCAN_WAIT_FRAME_NS;
    int64_t spent = 0;
    CtuCanPoll poll;

    for (;;) {
        poll = cond(t, arg);
        if (poll != CTUCAN_PENDING) {
            return poll == CTUCAN_DONE;
        }
        if (spent >= budget) {
            return false;
        }
        qtest_clock_step(t->qts, CTUCAN_WAIT_STEP_NS);
        spent += CTUCAN_WAIT_STEP_NS;
    }
}

/* Stop the test with the line of the caller and the thing it waited for. */
#define ctucan_assert_wait(ok, what, ...)                               \
    do {                                                                \
        if (!(ok)) {                                                    \
            g_error("%s:%d: ctucan: gave up waiting for " what,         \
                    __FILE__, __LINE__, ## __VA_ARGS__);                \
        }                                                               \
    } while (0)

/*
 * Done when every buffer in "mask" is TX OK. Failed at once when one of
 * them is in Error or Aborted, because it will not become TX OK.
 */
static CtuCanPoll ctucan_txbufs_sent(CtuCanTest *t, unsigned mask)
{
    uint32_t status = ctucan_tx_status(t);
    CtuCanPoll poll = CTUCAN_DONE;
    unsigned st;
    unsigned i;

    for (i = 0; i < CTUCAN_TXBUF_NUM; i++) {
        if (!(mask & (1u << i))) {
            continue;
        }
        st = extract32(status, i * 4, 4);
        if (st == TXT_ERR || st == TXT_ABT) {
            g_printerr("ctucan: TXT buffer %u is in state %u, "
                       "TX_STATUS is 0x%08x\n", i, st, status);
            return CTUCAN_FAILED;
        }
        if (st != TXT_TOK) {
            poll = CTUCAN_PENDING;
        }
    }
    return poll;
}

static CtuCanPoll ctucan_rx_has_frames(CtuCanTest *t, unsigned count)
{
    return ctucan_rx_frame_count(t) >= count ? CTUCAN_DONE : CTUCAN_PENDING;
}

static CtuCanPoll ctucan_rx_has_overrun(CtuCanTest *t, unsigned unused)
{
    union ctu_can_fd_status status;

    status.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_STATUS);
    return status.s.dor ? CTUCAN_DONE : CTUCAN_PENDING;
}

/* Wait until every TXT buffer in "mask" is TX OK. */
static bool ctucan_wait_txbufs(CtuCanTest *t, unsigned mask)
{
    return ctucan_wait(t, ctucan_txbufs_sent, mask, ctpop32(mask));
}

/* Wait until core 1 holds "count" frames in its RX FIFO. */
static bool ctucan_wait_rx_frames(CtuCanTest *t, unsigned count)
{
    unsigned have = ctucan_rx_frame_count(t);

    return ctucan_wait(t, ctucan_rx_has_frames, count,
                       count > have ? count - have : 0);
}

/* Wait until core 1 reports that it dropped a frame (STATUS[DOR]). */
static bool ctucan_wait_rx_overrun(CtuCanTest *t)
{
    return ctucan_wait(t, ctucan_rx_has_overrun, 0, 1);
}

/* INT_STAT of core 1 holds RBNEI as long as the FIFO has a frame. */
static void ctucan_assert_rbnei(CtuCanTest *t)
{
    union ctu_can_fd_int_stat int_stat;

    int_stat.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_INT_STAT);
    g_assert_cmpuint(int_stat.s.rbnei, ==, 1);
}

/*
 * Fill all four TXT buffers, set their priorities, make the buffers in
 * "mask" Ready at once, and check that core 1 received exactly "count"
 * frames from the buffers listed in "order", in that order. The buffers
 * outside the mask must stay Empty.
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
    ctucan_assert_wait(ctucan_wait_txbufs(&t, mask),
                       "TX OK of the buffers in mask 0x%x", mask);
    ctucan_assert_wait(ctucan_wait_rx_frames(&t, count),
                       "%u frames in the RX FIFO of core 1", count);
    ctucan_assert_rbnei(&t);

    /* Every Ready buffer was sent, and no other one was. */
    g_assert_cmpuint(ctucan_read(&t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_FR_CTR),
                     ==, count);
    for (i = 0; i < CTUCAN_TXBUF_NUM; i++) {
        g_assert_cmpuint(ctucan_txbuf_state(&t, i), ==,
                         (mask & (1u << i)) ? TXT_TOK : TXT_ETY);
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

    ctucan_set_priorities(&t, prio);
    ctucan_make_ready(&t, 1u << 0);

    ctucan_assert_wait(ctucan_wait_txbufs(&t, 1u << 0),
                       "TX OK of buffer 0");
    ctucan_assert_wait(ctucan_wait_rx_frames(&t, 1),
                       "one frame in the RX FIFO of core 1");
    ctucan_assert_rbnei(&t);

    g_assert_cmpuint(ctucan_read(&t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_FR_CTR),
                     ==, 1);
    g_assert_cmpuint(ctucan_txbuf_state(&t, 0), ==, TXT_TOK);
    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, 1);

    /* The core computes RWCNT: identifier, two timestamps, two data words. */
    form.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    g_assert_cmpuint(form.s.dlc, ==, 8);
    g_assert_cmpuint(form.s.ide, ==, 1);
    g_assert_cmpuint(form.s.rtr, ==, 0);
    g_assert_cmpuint(form.s.fdf, ==, 0);
    g_assert_cmpuint(form.s.brs, ==, 0);
    g_assert_cmpuint(form.s.rwcnt, ==,
                     CTUCAN_EMPTY_FRAME_RWCNT + ARRAY_SIZE(data));
    ident.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    g_assert_cmphex(ident.s.identifier_base, ==, 0x123);
    g_assert_cmphex(ident.s.identifier_ext, ==, 0x2345);

    ctucan_skip_timestamps(&t);
    for (i = 0; i < ARRAY_SIZE(data); i++) {
        g_assert_cmphex(ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA),
                        ==, data[i]);
    }
    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, 0);

    ctucan_stop(&t);
}

/* One Ready buffer with priority 0 is sent. */
static void test_tx_prio0_single(void)
{
    const unsigned prio[] = { 0, 0, 0, 0 };
    const unsigned order[] = { 1 };

    ctucan_test_order(prio, 1u << 1, order, ARRAY_SIZE(order));
}

/* All four buffers Ready with priority 0: they go in the order of index. */
static void test_tx_prio0_index_order(void)
{
    const unsigned prio[] = { 0, 0, 0, 0 };
    const unsigned order[] = { 0, 1, 2, 3 };

    ctucan_test_order(prio, 0xf, order, ARRAY_SIZE(order));
}

/* All four buffers Ready with different priorities: the highest first. */
static void test_tx_prio_order(void)
{
    const unsigned prio[] = { 1, 4, 7, 2 };
    const unsigned order[] = { 2, 1, 3, 0 };

    ctucan_test_order(prio, 0xf, order, ARRAY_SIZE(order));
}

/*
 * All four buffers Ready with priorities 3, 7, 3 and 0: the 7 goes first,
 * then the two buffers with priority 3 by index, then the 0.
 */
static void test_tx_prio_order_with_prio0(void)
{
    const unsigned prio[] = { 3, 7, 3, 0 };
    const unsigned order[] = { 1, 0, 2, 3 };

    ctucan_test_order(prio, 0xf, order, ARRAY_SIZE(order));
}

/*
 * Buffers 1 and 3 are Ready. The buffers 0 and 2 have the highest priority
 * but are not Ready, so they are skipped and stay Empty. Buffers 1 and 3
 * have equal priority, so buffer 1 goes first although buffer 2 lies
 * between them.
 */
static void test_tx_prio_skip_not_ready(void)
{
    const unsigned prio[] = { 7, 4, 7, 4 };
    const unsigned order[] = { 1, 3 };

    ctucan_test_order(prio, 0xa, order, ARRAY_SIZE(order));
}

/*
 * Priorities 2, 6, 6 and 2: the index decides only between equal
 * priorities. Buffer 0 has the lowest index but not the highest priority.
 */
static void test_tx_prio_equal_pairs(void)
{
    const unsigned prio[] = { 2, 6, 6, 2 };
    const unsigned order[] = { 1, 2, 0, 3 };

    ctucan_test_order(prio, 0xf, order, ARRAY_SIZE(order));
}

/* One frame of CAN FD with 64 data bytes and the bit rate switch. */
static void test_tx_rx_fd(void)
{
    const unsigned prio[] = { 1, 0, 0, 0 };
    uint32_t data[CTUCAN_FD_DATA_WORDS];
    union ctu_can_fd_frame_form_w form;
    union ctu_can_fd_identifier_w ident;
    uint32_t base = ctucan_txbuf_base(0);
    CtuCanTest t;
    unsigned i;

    /* The bytes of the data are 0, 1, 2 and so on up to 63. */
    for (i = 0; i < ARRAY_SIZE(data); i++) {
        data[i] = 0x03020100 + i * 0x04040404;
    }

    ctucan_start(&t);

    form.u32 = 0;
    form.s.dlc = 15;
    form.s.fdf = 1;
    form.s.brs = 1;
    ident.u32 = 0;
    ident.s.identifier_base = 0x5a5;
    ctucan_write(&t, CTUCAN_TX_CORE, base + CTU_CAN_FD_FRAME_FORM_W,
                 form.u32);
    ctucan_write(&t, CTUCAN_TX_CORE, base + CTU_CAN_FD_IDENTIFIER_W,
                 ident.u32);
    for (i = 0; i < ARRAY_SIZE(data); i++) {
        ctucan_write(&t, CTUCAN_TX_CORE,
                     base + CTU_CAN_FD_DATA_1_4_W + i * 4, data[i]);
    }

    ctucan_set_priorities(&t, prio);
    ctucan_make_ready(&t, 1u << 0);
    ctucan_assert_wait(ctucan_wait_txbufs(&t, 1u << 0),
                       "TX OK of buffer 0");
    ctucan_assert_wait(ctucan_wait_rx_frames(&t, 1),
                       "one frame in the RX FIFO of core 1");
    ctucan_assert_rbnei(&t);

    g_assert_cmpuint(ctucan_read(&t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_FR_CTR),
                     ==, 1);
    g_assert_cmpuint(ctucan_txbuf_state(&t, 0), ==, TXT_TOK);
    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, 1);

    /* The core computes RWCNT. The datasheet gives 19 for 64 bytes. */
    form.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    g_assert_cmpuint(form.s.dlc, ==, 15);
    g_assert_cmpuint(form.s.ide, ==, 0);
    g_assert_cmpuint(form.s.fdf, ==, 1);
    g_assert_cmpuint(form.s.brs, ==, 1);
    g_assert_cmpuint(form.s.rwcnt, ==,
                     CTUCAN_EMPTY_FRAME_RWCNT + ARRAY_SIZE(data));
    ident.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA);
    g_assert_cmphex(ident.s.identifier_base, ==, 0x5a5);

    ctucan_skip_timestamps(&t);
    for (i = 0; i < ARRAY_SIZE(data); i++) {
        g_assert_cmphex(ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_DATA),
                        ==, data[i]);
    }
    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, 0);

    ctucan_stop(&t);
}

/*
 * A TXT buffer that sent a frame can send it again. The command "abort"
 * leaves a TX OK buffer as it is, "empty" makes it Empty, and "set ready"
 * sends the same frame a second time.
 */
static void test_txbuf_reuse(void)
{
    const unsigned prio[] = { 1, 0, 0, 0 };
    union ctu_can_fd_tx_command cmd;
    CtuCanTest t;

    ctucan_start(&t);
    ctucan_fill_txbuf(&t, 0);
    ctucan_set_priorities(&t, prio);
    ctucan_make_ready(&t, 1u << 0);
    ctucan_assert_wait(ctucan_wait_txbufs(&t, 1u << 0),
                       "TX OK of buffer 0, first frame");
    ctucan_assert_wait(ctucan_wait_rx_frames(&t, 1),
                       "one frame in the RX FIFO of core 1");
    g_assert_cmpuint(ctucan_txbuf_state(&t, 0), ==, TXT_TOK);

    /*
     * As far as I read the RTL, a TX OK buffer has no abort branch
     * (txt_buffer/txt_buffer_fsm.vhd:336-345 at tag v2.7), so TXCA changes
     * nothing here.
     */
    cmd.u32 = 0;
    cmd.s.txca = 1;
    ctucan_txbuf_command(&t, 1u << 0, cmd);
    g_assert_cmpuint(ctucan_txbuf_state(&t, 0), ==, TXT_TOK);

    cmd.u32 = 0;
    cmd.s.txce = 1;
    ctucan_txbuf_command(&t, 1u << 0, cmd);
    g_assert_cmpuint(ctucan_txbuf_state(&t, 0), ==, TXT_ETY);

    /*
     * Buffer 0 was TX OK before this send. The second frame in the RX
     * FIFO shows that the buffer sent again.
     */
    ctucan_make_ready(&t, 1u << 0);
    ctucan_assert_wait(ctucan_wait_txbufs(&t, 1u << 0),
                       "TX OK of buffer 0, second frame");
    ctucan_assert_wait(ctucan_wait_rx_frames(&t, 2),
                       "two frames in the RX FIFO of core 1");
    g_assert_cmpuint(ctucan_read(&t, CTUCAN_TX_CORE, CTU_CAN_FD_TX_FR_CTR),
                     ==, 2);
    g_assert_cmpuint(ctucan_txbuf_state(&t, 0), ==, TXT_TOK);

    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, 2);
    g_assert_cmphex(ctucan_pop_empty_frame(&t), ==, CTUCAN_ID_BASE);
    g_assert_cmphex(ctucan_pop_empty_frame(&t), ==, CTUCAN_ID_BASE);
    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, 0);

    ctucan_stop(&t);
}

/*
 * Send one frame from TXT buffer "buf" and wait until core 1 holds
 * "total" frames. The buffer was TX OK after its last frame already, so
 * the frame in the RX FIFO is the proof that it sent again.
 */
static void ctucan_send_frame(CtuCanTest *t, unsigned buf, unsigned total)
{
    ctucan_make_ready(t, 1u << buf);
    ctucan_assert_wait(ctucan_wait_txbufs(t, 1u << buf),
                       "TX OK of buffer %u for frame %u", buf, total);
    ctucan_assert_wait(ctucan_wait_rx_frames(t, total),
                       "%u frames in the RX FIFO of core 1", total);
}

/* Read INT_STAT of core 1. */
static union ctu_can_fd_int_stat ctucan_rx_int_stat(CtuCanTest *t)
{
    union ctu_can_fd_int_stat int_stat;

    int_stat.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_INT_STAT);
    return int_stat;
}

/* Clear the RXFI bit of core 1 (a write of 1 clears the bit). */
static void ctucan_clear_rxfi(CtuCanTest *t)
{
    union ctu_can_fd_int_stat clear;

    clear.u32 = 0;
    clear.s.rxfi = 1;
    ctucan_write(t, CTUCAN_RX_CORE, CTU_CAN_FD_INT_STAT, clear.u32);
}

/*
 * Send as many empty frames from buffer 0 as fit into the RX FIFO of
 * core 1, and return their number. Only the last one fills the FIFO, so
 * only after the last one INT_STAT[RXFI] is set.
 */
static unsigned ctucan_fill_rx_fifo(CtuCanTest *t)
{
    const unsigned prio[] = { 1, 0, 0, 0 };
    union ctu_can_fd_rx_mem_info mem;
    unsigned frames;
    unsigned i;

    ctucan_fill_txbuf(t, 0);
    ctucan_set_priorities(t, prio);

    mem.u32 = ctucan_read(t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_MEM_INFO);
    g_assert_cmpuint(mem.s.rx_buff_size % CTUCAN_EMPTY_FRAME_WORDS, ==, 0);
    g_assert_cmpuint(mem.s.rx_mem_free, ==, mem.s.rx_buff_size);
    frames = mem.s.rx_buff_size / CTUCAN_EMPTY_FRAME_WORDS;
    g_assert_cmpuint(frames, >, 0);

    for (i = 0; i < frames; i++) {
        ctucan_send_frame(t, 0, i + 1);
        if (ctucan_rx_int_stat(t).s.rxfi != (i == frames - 1)) {
            g_error("ctucan: after frame %u of %u, RXFI is %u", i + 1,
                    frames, ctucan_rx_int_stat(t).s.rxfi);
        }
    }
    return frames;
}

/*
 * Fill the RX FIFO of core 1 with empty frames: the last one sets RXFI.
 * Then send one more. The frame is lost and the data overrun is reported.
 * The commands "clear data overrun" and "release receive buffer" bring
 * the core back to normal.
 */
static void test_rx_fifo_full_overrun(void)
{
    union ctu_can_fd_rx_mem_info mem;
    union ctu_can_fd_rx_status_rx_settings rx;
    union ctu_can_fd_status status;
    union ctu_can_fd_int_stat int_stat;
    union ctu_can_fd_command command;
    CtuCanTest t;
    unsigned frames;

    ctucan_start(&t);
    frames = ctucan_fill_rx_fifo(&t);

    /* The FIFO is full, and nothing was lost yet. */
    rx.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_STATUS);
    g_assert_cmpuint(rx.s.rxfrc, ==, frames);
    g_assert_cmpuint(rx.s.rxf, ==, 1);
    g_assert_cmpuint(rx.s.rxe, ==, 0);
    mem.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_MEM_INFO);
    g_assert_cmpuint(mem.s.rx_mem_free, ==, 0);
    status.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_STATUS);
    g_assert_cmpuint(status.s.dor, ==, 0);
    g_assert_cmpuint(status.s.rxne, ==, 1);
    int_stat = ctucan_rx_int_stat(&t);
    g_assert_cmpuint(int_stat.s.doi, ==, 0);
    g_assert_cmpuint(int_stat.s.rxfi, ==, 1);
    g_assert_cmpuint(ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_FR_CTR),
                     ==, frames);

    /* The latch of RXI holds an old frame. Clear it to see the next one. */
    int_stat.u32 = 0;
    int_stat.s.rxi = 1;
    ctucan_write(&t, CTUCAN_RX_CORE, CTU_CAN_FD_INT_STAT, int_stat.u32);
    g_assert_cmpuint(ctucan_rx_int_stat(&t).s.rxi, ==, 0);

    /*
     * One more frame does not fit. Buffer 0 is TX OK from its last frame,
     * so the wait for the receiver tells that the frame really arrived.
     */
    ctucan_make_ready(&t, 1u << 0);
    ctucan_assert_wait(ctucan_wait_txbufs(&t, 1u << 0),
                       "TX OK of buffer 0, frame that does not fit");
    ctucan_assert_wait(ctucan_wait_rx_overrun(&t),
                       "STATUS[DOR] of core 1");
    status.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_STATUS);
    g_assert_cmpuint(status.s.dor, ==, 1);
    int_stat = ctucan_rx_int_stat(&t);
    g_assert_cmpuint(int_stat.s.doi, ==, 1);
    rx.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_STATUS);
    g_assert_cmpuint(rx.s.rxfrc, ==, frames);
    /*
     * The core received the frame on the bus, so it counts the frame and
     * sets RXI (datasheet sections 2.12.1 and 3.1.47).
     */
    g_assert_cmpuint(int_stat.s.rxi, ==, 1);
    g_assert_cmpuint(ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_FR_CTR),
                     ==, frames + 1);

    /* Clearing the overrun flag does not touch the frames in the FIFO. */
    command.u32 = 0;
    command.s.cdo = 1;
    ctucan_write(&t, CTUCAN_RX_CORE, CTU_CAN_FD_COMMAND, command.u32);
    status.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_STATUS);
    g_assert_cmpuint(status.s.dor, ==, 0);
    g_assert_cmpuint(ctucan_rx_frame_count(&t), ==, frames);

    /* Releasing the buffer empties it. */
    command.u32 = 0;
    command.s.rrb = 1;
    ctucan_write(&t, CTUCAN_RX_CORE, CTU_CAN_FD_COMMAND, command.u32);
    rx.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_STATUS);
    g_assert_cmpuint(rx.s.rxfrc, ==, 0);
    g_assert_cmpuint(rx.s.rxe, ==, 1);
    g_assert_cmpuint(rx.s.rxf, ==, 0);
    status.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_STATUS);
    g_assert_cmpuint(status.s.rxne, ==, 0);
    mem.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_MEM_INFO);
    g_assert_cmpuint(mem.s.rx_mem_free, ==, mem.s.rx_buff_size);

    ctucan_stop(&t);
}

/*
 * RXFI follows the buffer. While the FIFO is full, a clear of INT_STAT
 * does not hold: the bit is 1 again (datasheet section 2.12.3). After one
 * frame is read out the FIFO is not full, and the clear holds.
 */
static void test_rx_fifo_full_level(void)
{
    union ctu_can_fd_rx_status_rx_settings rx;
    CtuCanTest t;
    unsigned frames;

    ctucan_start(&t);
    frames = ctucan_fill_rx_fifo(&t);

    ctucan_clear_rxfi(&t);
    g_assert_cmpuint(ctucan_rx_int_stat(&t).s.rxfi, ==, 1);

    g_assert_cmphex(ctucan_pop_empty_frame(&t), ==, CTUCAN_ID_BASE);
    rx.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_STATUS);
    g_assert_cmpuint(rx.s.rxfrc, ==, frames - 1);
    g_assert_cmpuint(rx.s.rxf, ==, 0);

    ctucan_clear_rxfi(&t);
    g_assert_cmpuint(ctucan_rx_int_stat(&t).s.rxfi, ==, 0);

    ctucan_stop(&t);
}

/*
 * Three free words are not enough for the smallest frame, which takes 4
 * words (datasheet section 2.10.4). The FIFO is not full then, so RXF and
 * RXFI stay 0, and the next frame is dropped with an overrun.
 *
 * The frames before it have 4 words (no data) or 5 words (4 data bytes).
 * Since 5 is 1 modulo 4, the number of words that they take, modulo 4, is
 * the number of frames with 5 words.
 */
static void test_rx_fifo_three_words_free(void)
{
    const unsigned prio[] = { 1, 0, 0, 0 };
    const unsigned free_words = 3;
    const unsigned words4 = CTUCAN_EMPTY_FRAME_WORDS;
    const unsigned words5 = CTUCAN_EMPTY_FRAME_WORDS + 1;
    union ctu_can_fd_frame_form_w form;
    union ctu_can_fd_rx_mem_info mem;
    union ctu_can_fd_rx_status_rx_settings rx;
    union ctu_can_fd_status status;
    union ctu_can_fd_int_stat int_stat;
    uint32_t base = ctucan_txbuf_base(1);
    unsigned used, frames4, frames5, total;
    CtuCanTest t;
    unsigned i;

    ctucan_start(&t);

    /* Buffer 0 holds an empty frame, buffer 1 a frame with 4 data bytes. */
    ctucan_fill_txbuf(&t, 0);
    ctucan_fill_txbuf(&t, 1);
    form.u32 = 0;
    form.s.dlc = 4;
    ctucan_write(&t, CTUCAN_TX_CORE, base + CTU_CAN_FD_FRAME_FORM_W,
                 form.u32);
    ctucan_write(&t, CTUCAN_TX_CORE, base + CTU_CAN_FD_DATA_1_4_W, 0);
    ctucan_set_priorities(&t, prio);

    mem.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_MEM_INFO);
    g_assert_cmpuint(mem.s.rx_mem_free, ==, mem.s.rx_buff_size);
    used = mem.s.rx_buff_size - free_words;
    frames5 = used % words4;
    g_assert_cmpuint(used, >=, frames5 * words5);
    frames4 = (used - frames5 * words5) / words4;
    g_assert_cmpuint(frames4 * words4 + frames5 * words5, ==, used);
    g_assert_cmpuint(frames4, >, 0);

    total = 0;
    for (i = 0; i < frames5; i++) {
        ctucan_send_frame(&t, 1, ++total);
    }
    for (i = 0; i < frames4; i++) {
        ctucan_send_frame(&t, 0, ++total);
    }

    mem.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_MEM_INFO);
    g_assert_cmpuint(mem.s.rx_mem_free, ==, free_words);
    rx.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_STATUS);
    g_assert_cmpuint(rx.s.rxfrc, ==, total);
    g_assert_cmpuint(rx.s.rxf, ==, 0);
    g_assert_cmpuint(ctucan_rx_int_stat(&t).s.rxfi, ==, 0);
    status.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_STATUS);
    g_assert_cmpuint(status.s.dor, ==, 0);

    /* An empty frame needs 4 words and does not fit. */
    ctucan_make_ready(&t, 1u << 0);
    ctucan_assert_wait(ctucan_wait_txbufs(&t, 1u << 0),
                       "TX OK of buffer 0, frame that does not fit");
    ctucan_assert_wait(ctucan_wait_rx_overrun(&t),
                       "STATUS[DOR] of core 1");
    status.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_STATUS);
    g_assert_cmpuint(status.s.dor, ==, 1);
    int_stat = ctucan_rx_int_stat(&t);
    g_assert_cmpuint(int_stat.s.doi, ==, 1);
    g_assert_cmpuint(int_stat.s.rxfi, ==, 0);
    rx.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_STATUS);
    g_assert_cmpuint(rx.s.rxf, ==, 0);
    g_assert_cmpuint(rx.s.rxfrc, ==, total);
    mem.u32 = ctucan_read(&t, CTUCAN_RX_CORE, CTU_CAN_FD_RX_MEM_INFO);
    g_assert_cmpuint(mem.s.rx_mem_free, ==, free_words);

    ctucan_stop(&t);
}

/* Read INT_STAT of a core. */
static union ctu_can_fd_int_stat ctucan_core_int_stat(CtuCanTest *t,
                                                      int core)
{
    union ctu_can_fd_int_stat int_stat;

    int_stat.u32 = ctucan_read(t, core, CTU_CAN_FD_INT_STAT);
    return int_stat;
}

/* True while the INTx pin of the card is high (STATUS[Interrupt Status]). */
static bool ctucan_intx_high(CtuCanTest *t)
{
    return qpci_config_readw(t->dev, PCI_STATUS) & PCI_STATUS_INTERRUPT;
}

/* Enable the RBNEI interrupt of a core (INT_ENA_SET has the INT_STAT bits). */
static void ctucan_enable_rbnei(CtuCanTest *t, int core)
{
    union ctu_can_fd_int_stat rbnei;

    rbnei.u32 = 0;
    rbnei.s.rbnei = 1;
    ctucan_write(t, core, CTU_CAN_FD_INT_ENA_SET, rbnei.u32);
}

/* Write 1 to every INT_STAT bit of a core, which clears the bits. */
static void ctucan_clear_int_stat(CtuCanTest *t, int core)
{
    ctucan_write(t, core, CTU_CAN_FD_INT_STAT, CTUCAN_INT_ALL);
}

/* Send an empty frame from TXT buffer 0 of core "from". */
static void ctucan_send_empty_frame(CtuCanTest *t, int from)
{
    union ctu_can_fd_tx_command cmd;
    union ctu_can_fd_frame_form_w form;
    union ctu_can_fd_identifier_w ident;
    uint32_t base = ctucan_txbuf_base(0);

    form.u32 = 0;
    ident.u32 = 0;
    ident.s.identifier_base = CTUCAN_ID_BASE;
    ctucan_write(t, from, base + CTU_CAN_FD_FRAME_FORM_W, form.u32);
    ctucan_write(t, from, base + CTU_CAN_FD_IDENTIFIER_W, ident.u32);

    cmd.u32 = 0;
    cmd.s.txb1 = 1;
    cmd.s.txcr = 1;
    ctucan_write(t, from, CTU_CAN_FD_TX_COMMAND, cmd.u32);
}

static CtuCanPoll ctucan_core_has_rbnei(CtuCanTest *t, unsigned core)
{
    return ctucan_core_int_stat(t, core).s.rbnei ? CTUCAN_DONE
                                                 : CTUCAN_PENDING;
}

/*
 * The two cores share one INTx pin, and the card raises it while any core
 * has an enabled bit set in INT_STAT. Core "from" sends a frame to core
 * "to". Then "to" holds RBNEI and "from" holds no enabled bit. A write to
 * INT_STAT of "from" makes it update the pin from its own state, and that
 * must not lower the pin while "to" still holds RBNEI.
 */
static void ctucan_test_shared_intx(int from, int to)
{
    CtuCanTest t;
    unsigned i;

    ctucan_start(&t);
    g_assert_false(ctucan_intx_high(&t));
    ctucan_enable_rbnei(&t, from);
    ctucan_enable_rbnei(&t, to);

    ctucan_send_empty_frame(&t, from);
    ctucan_assert_wait(ctucan_wait(&t, ctucan_core_has_rbnei, to, 1),
                       "RBNEI of core %d", to);
    g_assert_cmpuint(ctucan_core_int_stat(&t, from).s.rbnei, ==, 0);
    g_assert_true(ctucan_intx_high(&t));

    ctucan_clear_int_stat(&t, from);
    g_assert_cmpuint(ctucan_core_int_stat(&t, to).s.rbnei, ==, 1);
    g_assert_true(ctucan_intx_high(&t));

    /* Take the frame out of the RX FIFO of "to". Now nothing is pending. */
    for (i = 0; i < CTUCAN_EMPTY_FRAME_WORDS; i++) {
        ctucan_read(&t, to, CTU_CAN_FD_RX_DATA);
    }
    ctucan_clear_int_stat(&t, to);
    g_assert_cmpuint(ctucan_core_int_stat(&t, to).s.rbnei, ==, 0);
    g_assert_false(ctucan_intx_high(&t));

    ctucan_stop(&t);
}

/* Core 1 holds the interrupt and core 0 updates the pin. */
static void test_shared_intx_core1_pending(void)
{
    ctucan_test_shared_intx(CTUCAN_TX_CORE, CTUCAN_RX_CORE);
}

/* Core 0 holds the interrupt and core 1 updates the pin. */
static void test_shared_intx_core0_pending(void)
{
    ctucan_test_shared_intx(CTUCAN_RX_CORE, CTUCAN_TX_CORE);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    qtest_add_func("/net/ctucan/tx_rx_basic", test_tx_rx_basic);
    qtest_add_func("/net/ctucan/tx_prio0_single", test_tx_prio0_single);
    qtest_add_func("/net/ctucan/tx_prio0_index_order",
                   test_tx_prio0_index_order);
    qtest_add_func("/net/ctucan/tx_prio_order", test_tx_prio_order);
    qtest_add_func("/net/ctucan/tx_prio_order_with_prio0",
                   test_tx_prio_order_with_prio0);
    qtest_add_func("/net/ctucan/tx_prio_skip_not_ready",
                   test_tx_prio_skip_not_ready);
    qtest_add_func("/net/ctucan/tx_prio_equal_pairs",
                   test_tx_prio_equal_pairs);
    qtest_add_func("/net/ctucan/tx_rx_fd", test_tx_rx_fd);
    qtest_add_func("/net/ctucan/txbuf_reuse", test_txbuf_reuse);
    qtest_add_func("/net/ctucan/rx_fifo_full_overrun",
                   test_rx_fifo_full_overrun);
    qtest_add_func("/net/ctucan/rx_fifo_full_level",
                   test_rx_fifo_full_level);
    qtest_add_func("/net/ctucan/rx_fifo_three_words_free",
                   test_rx_fifo_three_words_free);
    qtest_add_func("/net/ctucan/shared_intx_core1_pending",
                   test_shared_intx_core1_pending);
    qtest_add_func("/net/ctucan/shared_intx_core0_pending",
                   test_shared_intx_core0_pending);

    return g_test_run();
}
