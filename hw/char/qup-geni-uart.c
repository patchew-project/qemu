/*
 * Qualcomm QUP GENI serial engine: UART protocol
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "chardev/char.h"
#include "hw/core/irq.h"
#include "hw/misc/qup-geni-se-internal.h"
#include "migration/vmstate.h"

/* UART specific registers */
#define SE_UART_LOOPBACK_CFG            0x22c
#define SE_UART_IO_MACRO_CTRL           0x240
#define SE_UART_TX_TRANS_CFG            0x25c
#define SE_UART_TX_WORD_LEN             0x268
#define SE_UART_TX_STOP_BIT_LEN         0x26c
#define SE_UART_TX_TRANS_LEN            0x270
#define SE_UART_RX_TRANS_CFG            0x280
#define SE_UART_RX_WORD_LEN             0x28c
#define SE_UART_RX_STALE_CNT            0x294
#define SE_UART_TX_PARITY_CFG           0x2a4
#define SE_UART_RX_PARITY_CFG           0x2a8
#define SE_UART_MANUAL_RFR              0x2ac

/* UART M_CMD op codes */
#define UART_START_TX                   0x1
#define UART_ABORT                      0x2

/* UART S_CMD op codes */
#define UART_START_READ                 0x1
#define UART_ABORT_READ                 0x2

#define STALE_TIMEOUT                   160

/*
 * Chunks of TX DMA to move before yielding to the main loop, so that a large
 * transfer does not hold the BQL for its whole length.
 */
#define DMA_TX_CHUNKS_PER_RUN           64

static void qup_uart_run(QupGeniSeState *s);

/* TX DMA runs while it is armed and there is a command for the data */
static bool qup_tx_dma_running(const QupGeniSeState *s)
{
    return s->regs.dma_tx.armed && s->uart.regs.tx_enabled;
}

/* A negative result is an errno: -EAGAIN if the backend would block */
static int qup_chr_write(QupGeniSeState *s, const uint8_t *buf, int len)
{
    int ret = qemu_chr_fe_write(&s->uart.chr, buf, len);

    return ret < 0 ? -errno : ret;
}

static uint32_t qup_uart_tx_fifo_words(QupGeniSeState *s)
{
    return DIV_ROUND_UP(s->uart.regs.tx_pending_len, BYTES_PER_FIFO_WORD);
}

/*
 * The TX FIFO holds only what the backend has not accepted yet, so the
 * watermark is reached while fewer words than the threshold are queued.  It
 * is a level: it stays set while the FIFO is below it.
 */
static void qup_uart_latch_irqs(QupGeniSeState *s)
{
    QupGeniSeRegs *r = &s->regs;

    if (r->geni_tx_watermark > qup_uart_tx_fifo_words(s)) {
        r->geni_m_irq_status |= M_TX_FIFO_WATERMARK;
    } else {
        r->geni_m_irq_status &= ~M_TX_FIFO_WATERMARK;
    }
}

static void qup_tx_queue(QupGeniUartRegs *u, const uint8_t *data, size_t len)
{
    size_t n = MIN(len, UART_TX_QUEUE_BYTES - u->tx_pending_len);

    memcpy(&u->tx_pending[u->tx_pending_len], data, n);
    u->tx_pending_len += n;
    if (n < len) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "QUP GENI UART: TX FIFO overflow, %zu bytes dropped\n",
                      len - n);
    }
}

/*
 * A FIFO write cannot wait for a blocked backend while holding the BQL, so
 * keep what the backend refuses until it becomes writable again.
 */
static void qup_tx_send(QupGeniSeState *s, const uint8_t *data, size_t len)
{
    QupGeniUartRegs *u = &s->uart.regs;
    size_t sent = 0;

    if (u->tx_pending_len == 0) {
        int ret = qup_chr_write(s, data, len);

        if (ret == 0) {
            /* Without a backend nothing would ever drain the queue */
            return;
        } else if (ret > 0) {
            sent = ret;
        } else if (ret != -EAGAIN) {
            return;
        }
    }
    qup_tx_queue(u, data + sent, len - sent);
}

static void qup_tx_flush(QupGeniSeState *s)
{
    QupGeniUartRegs *u = &s->uart.regs;

    while (u->tx_pending_len > 0) {
        uint32_t len = u->tx_pending_len;
        int ret = qup_chr_write(s, u->tx_pending, len);

        if (ret > 0) {
            memmove(u->tx_pending, u->tx_pending + ret, len - ret);
            u->tx_pending_len -= ret;
        } else if (ret == -EAGAIN) {
            break;
        } else {
            u->tx_pending_len = 0;
        }
    }
    qup_uart_latch_irqs(s);
}

static void qup_clear_tx_watch(QupGeniSeState *s)
{
    Chardev *chr = qemu_chr_fe_get_driver(&s->uart.chr);
    guint tag = s->uart.tx_watch;
    GSource *src;

    s->uart.tx_watch = 0;
    if (!tag || !chr) {
        return;
    }
    /*
     * Look the source up: the backend may already have torn it down, and
     * it may be attached to a context other than the default one.
     */
    src = g_main_context_find_source_by_id(chr->gcontext, tag);
    if (src) {
        g_source_destroy(src);
    }
}

static gboolean qup_tx_ready(void *do_not_use, GIOCondition cond,
                             void *opaque);

/* Returns false if the backend cannot report writability */
static bool qup_arm_tx_watch(QupGeniSeState *s)
{
    if (!s->uart.tx_watch) {
        s->uart.tx_watch = qemu_chr_fe_add_watch(&s->uart.chr,
                                                 G_IO_OUT | G_IO_HUP,
                                                 qup_tx_ready, s);
    }
    return s->uart.tx_watch != 0;
}

static void qup_update_tx_watch(QupGeniSeState *s)
{
    QupGeniUartRegs *u = &s->uart.regs;
    bool wanted = u->tx_pending_len > 0;

    wanted = wanted ||
             (qup_tx_dma_running(s) && !(u->loopback_cfg & 1));
    if (!wanted) {
        qup_clear_tx_watch(s);
        return;
    }
    if (qup_arm_tx_watch(s)) {
        return;
    }

    /* Such a backend, for instance UDP, is lossy anyway */
    if (u->tx_pending_len > 0) {
        qemu_log_mask(LOG_UNIMP,
                      "QUP GENI UART: backend cannot report writability, "
                      "dropping %" PRIu32 " queued TX bytes\n",
                      u->tx_pending_len);
        u->tx_pending_len = 0;
        qup_uart_latch_irqs(s);
        qup_geni_se_update_irq(s);
    }
}

static gboolean qup_tx_ready(void *do_not_use, GIOCondition cond, void *opaque)
{
    QupGeniSeState *s = opaque;

    s->uart.tx_watch = 0;
    qup_tx_flush(s);
    qup_geni_se_update_irq(s);
    qup_uart_run(s);
    qup_geni_se_update_irq(s);
    qup_update_tx_watch(s);
    return G_SOURCE_REMOVE;
}

static void qup_rx_data_pushed(QupGeniSeRegs *r)
{
    if (r->geni_rx_watermark > 0 && r->rx_fifo_len >= r->geni_rx_watermark) {
        r->geni_s_irq_status |= S_RX_FIFO_WATERMARK;
    }
    if (r->rx_last_byte_cnt > 0) {
        r->geni_s_irq_status |= S_RX_FIFO_LAST;
    }
}

/*
 * Complete RX DMA on each delivery, as if the stale timeout expired.  The
 * target may be this device, so no register state is held across the access.
 */
static void qup_dma_rx_deliver(QupGeniSeState *s, const uint8_t *data,
                               size_t len)
{
    QupGeniSeDma *dma = &s->regs.dma_rx;
    hwaddr addr = qup_geni_se_dma_addr(dma);
    bool ok;

    dma->armed = false;
    len = MIN(len, dma->len);

    ok = qup_geni_se_dma_write(s, addr, data, len);
    if (ok) {
        dma->done = len;
    }
    qup_geni_se_dma_finish(dma, ok);
}

/*
 * Plan the next chunk of TX DMA.  Guest memory may map this device, so the
 * caller performs the access and then re-checks the state.
 */
static bool qup_dma_tx_plan(QupGeniSeState *s, hwaddr *addr, size_t *count)
{
    QupGeniSeRegs *r = &s->regs;
    QupGeniUartRegs *u = &s->uart.regs;
    QupGeniSeDma *dma = &r->dma_tx;
    uint32_t len = MIN(dma->len, u->tx_trans_len);
    hwaddr base;
    size_t n;

    if (!qup_tx_dma_running(s)) {
        return false;
    }
    if (dma->done >= len) {
        qup_geni_se_dma_finish(dma, true);
        if (u->tx_remaining == 0) {
            u->tx_enabled = false;
            qup_geni_se_m_cmd_done(r, M_CMD_DONE);
        }
        return false;
    }

    n = MIN(len - dma->done, DMA_CHUNK_SIZE);
    if ((u->loopback_cfg & 1) && u->rx_enabled) {
        if (!r->dma_rx.armed) {
            return false;
        }
        n = MIN(n, r->dma_rx.len);
    }
    base = qup_geni_se_dma_addr(dma);
    if (base + dma->done < base) {
        qup_geni_se_dma_finish(dma, false);
        return false;
    }
    if (n == 0) {
        return false;
    }
    *addr = base + dma->done;
    *count = n;
    return true;
}

static void qup_run_dma_tx_chunks(QupGeniSeState *s)
{
    QupGeniSeRegs *r = &s->regs;
    QupGeniUartRegs *u = &s->uart.regs;
    QupGeniSeDma *dma = &r->dma_tx;
    uint8_t buf[DMA_CHUNK_SIZE];
    uint32_t budget = DMA_TX_CHUNKS_PER_RUN;

    for (;;) {
        hwaddr addr;
        size_t count;
        size_t sent;
        bool ok;

        if (budget == 0) {
            /*
             * Resume from the main loop.  Without a source to wake us keep
             * going rather than stall the transfer.
             */
            if (qup_arm_tx_watch(s)) {
                break;
            }
            budget = DMA_TX_CHUNKS_PER_RUN;
        }
        budget--;

        if (!qup_dma_tx_plan(s, &addr, &count)) {
            break;
        }
        ok = qup_geni_se_dma_read(s, addr, buf, count);

        if (!qup_tx_dma_running(s)) {
            break;
        }
        if (!ok) {
            qup_geni_se_dma_finish(dma, false);
            break;
        }

        if (u->loopback_cfg & 1) {
            if (u->rx_enabled && r->dma_rx.armed) {
                qup_dma_rx_deliver(s, buf, count);
            }
            sent = count;
        } else {
            int ret;

            /* Bytes the FIFO could not hand to the backend go first */
            if (u->tx_pending_len > 0) {
                qup_tx_flush(s);
                if (u->tx_pending_len > 0) {
                    if (qup_arm_tx_watch(s)) {
                        break;
                    }
                    u->tx_pending_len = 0;
                    qup_uart_latch_irqs(s);
                }
            }
            ret = qup_chr_write(s, buf, count);
            if (ret == 0) {
                /*
                 * No backend: discard the rest without reading guest
                 * memory, as there is no source to wake us either.
                 */
                uint32_t len = MIN(dma->len, u->tx_trans_len);

                sent = len > dma->done ? len - dma->done : 0;
            } else if (ret > 0) {
                sent = ret;
            } else if (ret == -EAGAIN) {
                if (qup_arm_tx_watch(s)) {
                    break;
                }
                qemu_log_mask(LOG_UNIMP,
                              "QUP GENI UART: backend cannot report "
                              "writability, dropping %zu bytes of TX DMA "
                              "data\n", count);
                sent = count;
            } else {
                sent = count;
            }
        }
        dma->done = MIN((uint64_t)dma->done + sent, UINT32_MAX);
        u->tx_remaining -= MIN(u->tx_remaining, sent);
    }
}

static void qup_uart_run(QupGeniSeState *s)
{
    qup_geni_se_run_dma(s, qup_run_dma_tx_chunks);
}

static bool qup_uart_read(QupGeniSeState *s, hwaddr offset, uint32_t *value)
{
    QupGeniUartRegs *u = &s->uart.regs;

    switch (offset) {
    case SE_UART_TX_WORD_LEN:
        *value = u->tx_word_len;
        break;
    case SE_UART_RX_WORD_LEN:
        *value = u->rx_word_len;
        break;
    case SE_UART_TX_STOP_BIT_LEN:
        *value = u->tx_stop_bit_len;
        break;
    case SE_UART_RX_STALE_CNT:
        *value = u->rx_stale_cnt;
        break;
    case SE_UART_TX_TRANS_CFG:
        *value = u->tx_trans_cfg;
        break;
    case SE_UART_RX_TRANS_CFG:
        *value = u->rx_trans_cfg;
        break;
    case SE_UART_TX_TRANS_LEN:
        *value = u->tx_trans_len;
        break;
    case SE_UART_LOOPBACK_CFG:
        *value = u->loopback_cfg;
        break;
    case SE_UART_IO_MACRO_CTRL:
        *value = u->io_macro_ctrl;
        break;
    case SE_UART_MANUAL_RFR:
        *value = u->manual_rfr;
        break;
    case SE_UART_TX_PARITY_CFG:
        *value = u->tx_parity_cfg;
        break;
    case SE_UART_RX_PARITY_CFG:
        *value = u->rx_parity_cfg;
        break;
    default:
        return false;
    }
    return true;
}

static bool qup_uart_write(QupGeniSeState *s, hwaddr offset, uint32_t value)
{
    QupGeniUartRegs *u = &s->uart.regs;

    switch (offset) {
    case SE_UART_TX_WORD_LEN:
        u->tx_word_len = value;
        break;
    case SE_UART_RX_WORD_LEN:
        u->rx_word_len = value;
        break;
    case SE_UART_TX_STOP_BIT_LEN:
        u->tx_stop_bit_len = value;
        break;
    case SE_UART_RX_STALE_CNT:
        u->rx_stale_cnt = value;
        break;
    case SE_UART_TX_TRANS_CFG:
        u->tx_trans_cfg = value;
        break;
    case SE_UART_RX_TRANS_CFG:
        u->rx_trans_cfg = value;
        break;
    case SE_UART_TX_TRANS_LEN:
        u->tx_trans_len = value;
        break;
    case SE_UART_LOOPBACK_CFG:
        u->loopback_cfg = value;
        break;
    case SE_UART_IO_MACRO_CTRL:
        u->io_macro_ctrl = value;
        break;
    case SE_UART_MANUAL_RFR:
        u->manual_rfr = value;
        break;
    case SE_UART_TX_PARITY_CFG:
        u->tx_parity_cfg = value;
        break;
    case SE_UART_RX_PARITY_CFG:
        u->rx_parity_cfg = value;
        break;
    default:
        return false;
    }
    return true;
}

static void qup_uart_reset(QupGeniSeState *s)
{
    memset(&s->uart.regs, 0, sizeof(s->uart.regs));
    s->uart.regs.rx_stale_cnt = STALE_TIMEOUT;
}

static void qup_uart_m_stop(QupGeniSeState *s, uint32_t irq)
{
    s->uart.regs.tx_enabled = false;
    s->uart.regs.tx_remaining = 0;
    s->regs.dma_tx.armed = false;
    qup_geni_se_m_cmd_done(&s->regs, irq);
}

static void qup_uart_s_stop(QupGeniSeState *s, uint32_t irq)
{
    QupGeniSeRegs *r = &s->regs;

    r->geni_status &= ~S_GENI_CMD_ACTIVE;
    s->uart.regs.rx_enabled = false;
    r->dma_rx.armed = false;
    qup_geni_se_rx_flush(r);
    r->geni_s_irq_status &= ~(S_RX_FIFO_WATERMARK | S_RX_FIFO_LAST);
    r->geni_s_irq_status |= irq;
    if (irq == S_CMD_CANCEL && r->dma_mode_enabled) {
        r->dma_rx.irq_stat |= DMA_EOT;
    }
}

static void qup_uart_m_cmd(QupGeniSeState *s, uint32_t opcode, uint32_t value)
{
    QupGeniSeRegs *r = &s->regs;
    QupGeniUartRegs *u = &s->uart.regs;

    switch (opcode) {
    case UART_START_TX:
        r->geni_status |= M_GENI_CMD_ACTIVE;
        u->tx_enabled = true;
        qup_uart_latch_irqs(s);
        u->tx_remaining = u->tx_trans_len;
        if (u->tx_remaining == 0) {
            u->tx_enabled = false;
            qup_geni_se_m_cmd_done(r, M_CMD_DONE);
        }
        break;
    case UART_ABORT:
        qup_uart_m_stop(s, M_CMD_DONE);
        break;
    default:
        qemu_log_mask(LOG_UNIMP,
                      "QUP GENI UART: Unsupported command opcode 0x%"
                      PRIx32 " - device only supports UART mode\n", opcode);
        break;
    }
}

static void qup_uart_tx_fifo_write(QupGeniSeState *s, uint32_t word)
{
    QupGeniSeRegs *r = &s->regs;
    QupGeniUartRegs *u = &s->uart.regs;
    uint8_t tx_data[BYTES_PER_FIFO_WORD];
    uint32_t len;

    if (!u->tx_enabled) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "QUP GENI UART: TX FIFO write with no TX command "
                      "active\n");
        return;
    }

    stl_le_p(tx_data, word);
    len = MIN(u->tx_remaining, BYTES_PER_FIFO_WORD);
    if (u->loopback_cfg & 1) {
        bool pushed = false;

        for (uint32_t i = 0; i < len && u->rx_enabled; i++) {
            if (!qup_geni_se_rx_push_byte(r, tx_data[i])) {
                r->geni_s_irq_status |= S_RX_FIFO_WR_ERR;
                break;
            }
            pushed = true;
        }
        if (pushed) {
            qup_rx_data_pushed(r);
        }
    } else {
        qup_tx_send(s, tx_data, len);
    }
    u->tx_remaining -= len;
    qup_uart_latch_irqs(s);
    if (u->tx_remaining == 0) {
        u->tx_enabled = false;
        qup_geni_se_m_cmd_done(r, M_CMD_DONE);
    }
}

static void qup_uart_stop(QupGeniSeState *s)
{
    /* Forget the pending wait on the backend */
    qup_clear_tx_watch(s);
}

static void qup_uart_s_cmd(QupGeniSeState *s, uint32_t opcode)
{
    switch (opcode) {
    case UART_START_READ:
        s->regs.geni_status |= S_GENI_CMD_ACTIVE;
        s->uart.regs.rx_enabled = true;
        break;
    case UART_ABORT_READ:
        qup_uart_s_stop(s, S_CMD_DONE);
        break;
    default:
        qemu_log_mask(LOG_UNIMP,
                      "QUP GENI UART: Unsupported secondary command opcode 0x%"
                      PRIx32 " - device only supports UART mode\n", opcode);
        break;
    }
}

static void qup_uart_rx_watermark_changed(QupGeniSeState *s)
{
    QupGeniSeRegs *r = &s->regs;

    if (r->geni_rx_watermark > 0 && r->rx_fifo_len >= r->geni_rx_watermark) {
        r->geni_s_irq_status |= S_RX_FIFO_WATERMARK;
    } else {
        r->geni_s_irq_status &= ~S_RX_FIFO_WATERMARK;
    }
}

static void qup_uart_rx_ready(QupGeniSeState *s)
{
    qemu_chr_fe_accept_input(&s->uart.chr);
}

static void qup_uart_rx_popped(QupGeniSeState *s)
{
    QupGeniSeRegs *r = &s->regs;

    if (r->rx_fifo_len < r->geni_rx_watermark) {
        r->geni_s_irq_status &= ~S_RX_FIFO_WATERMARK;
    }
    if (r->rx_fifo_len == 0) {
        r->geni_s_irq_status &= ~S_RX_FIFO_LAST;
    }
    qup_uart_rx_ready(s);
}

static int qup_can_receive(void *opaque)
{
    QupGeniSeState *s = opaque;
    QupGeniSeRegs *r = &s->regs;

    if (s->uart.regs.loopback_cfg & 1) {
        return 0;
    }
    if (!s->uart.regs.rx_enabled) {
        return 0;
    }
    if (r->dma_mode_enabled) {
        return r->dma_rx.armed ? MIN(r->dma_rx.len, DMA_CHUNK_SIZE) : 0;
    }
    return qup_geni_se_rx_room(r);
}

static void qup_receive(void *opaque, const uint8_t *buf, int size)
{
    QupGeniSeState *s = opaque;
    QupGeniSeRegs *r = &s->regs;
    bool pushed = false;
    bool overflow = false;

    if (!s->uart.regs.rx_enabled) {
        return;
    }
    if (s->uart.regs.loopback_cfg & 1) {
        return;
    }

    if (r->dma_mode_enabled) {
        if (r->dma_rx.armed) {
            qup_dma_rx_deliver(s, buf, size);
        }
        qup_geni_se_update_irq(s);
        return;
    }

    for (int i = 0; i < size; i++) {
        if (!qup_geni_se_rx_push_byte(r, buf[i])) {
            overflow = true;
            break;
        }
        pushed = true;
    }
    if (overflow) {
        r->geni_s_irq_status |= S_RX_FIFO_WR_ERR;
    }
    if (pushed) {
        qup_rx_data_pushed(r);
    }
    if (pushed || overflow) {
        qup_geni_se_update_irq(s);
    }
}

void qup_geni_uart_realize(QupGeniSeState *s)
{
    qemu_chr_fe_set_handlers(&s->uart.chr, qup_can_receive, qup_receive,
                             NULL, NULL, s, NULL, true);
}

static bool qup_uart_post_load(QupGeniSeState *s)
{
    if (s->uart.regs.tx_pending_len > UART_TX_QUEUE_BYTES) {
        return false;
    }
    /* Resume the pending wait on the backend */
    qup_update_tx_watch(s);
    return true;
}

const VMStateDescription vmstate_qup_geni_uart = {
    .name = "qup_geni_se/uart",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(tx_trans_cfg, QupGeniUartRegs),
        VMSTATE_UINT32(rx_trans_cfg, QupGeniUartRegs),
        VMSTATE_UINT32(tx_word_len, QupGeniUartRegs),
        VMSTATE_UINT32(rx_word_len, QupGeniUartRegs),
        VMSTATE_UINT32(tx_stop_bit_len, QupGeniUartRegs),
        VMSTATE_UINT32(rx_stale_cnt, QupGeniUartRegs),
        VMSTATE_UINT32(tx_parity_cfg, QupGeniUartRegs),
        VMSTATE_UINT32(rx_parity_cfg, QupGeniUartRegs),
        VMSTATE_UINT32(loopback_cfg, QupGeniUartRegs),
        VMSTATE_UINT32(io_macro_ctrl, QupGeniUartRegs),
        VMSTATE_UINT32(manual_rfr, QupGeniUartRegs),
        VMSTATE_UINT32(tx_trans_len, QupGeniUartRegs),
        VMSTATE_UINT8_ARRAY(tx_pending, QupGeniUartRegs, UART_TX_QUEUE_BYTES),
        VMSTATE_UINT32(tx_pending_len, QupGeniUartRegs),
        VMSTATE_UINT32(tx_remaining, QupGeniUartRegs),
        VMSTATE_BOOL(tx_enabled, QupGeniUartRegs),
        VMSTATE_BOOL(rx_enabled, QupGeniUartRegs),
        VMSTATE_END_OF_LIST()
    },
};

const QupGeniSeProtocol qup_geni_uart_protocol = {
    .read = qup_uart_read,
    .write = qup_uart_write,
    .reset = qup_uart_reset,
    .latch_irqs = qup_uart_latch_irqs,
    .m_cmd = qup_uart_m_cmd,
    .tx_fifo_write = qup_uart_tx_fifo_write,
    .tx_fifo_words = qup_uart_tx_fifo_words,
    .written = qup_update_tx_watch,
    .stop = qup_uart_stop,
    .s_cmd = qup_uart_s_cmd,
    .rx_popped = qup_uart_rx_popped,
    .rx_watermark_changed = qup_uart_rx_watermark_changed,
    .rx_ready = qup_uart_rx_ready,
    .run = qup_uart_run,
    .m_stop = qup_uart_m_stop,
    .s_stop = qup_uart_s_stop,
    .post_load = qup_uart_post_load,
};
