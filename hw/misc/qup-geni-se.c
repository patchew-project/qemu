/*
 * Qualcomm QUP GENI serial engine device model
 *
 * A serial engine runs one protocol at a time, the one its firmware
 * implements.  This has the registers, FIFOs and DMA that the protocols
 * share, and calls into the protocol for the rest.
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qapi/error.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-properties-system.h"
#include "hw/core/resettable.h"
#include "hw/misc/qup-geni-se-internal.h"
#include "migration/vmstate.h"

/* Hardware parameter register fields */
#define TX_FIFO_WIDTH_SHFT              24
#define TX_FIFO_DEPTH_SHFT              16
#define RX_FIFO_WIDTH_SHFT              24
#define RX_FIFO_DEPTH_SHFT              16

#define QUP_DMA_IRQS    (DMA_DONE | DMA_EOT | DMA_AHB_ERR | DMA_RESET_DONE)

static const QupGeniSeProtocol *qup_geni_se_protocol(QupGeniSeState *s)
{
    return &qup_geni_uart_protocol;
}

void qup_geni_se_update_irq(QupGeniSeState *s)
{
    QupGeniSeRegs *r = &s->regs;
    bool active = (r->geni_m_irq_status & r->geni_m_irq_en) ||
                  (r->geni_s_irq_status & r->geni_s_irq_en);

    active = active || (r->dma_rx.irq_stat & r->dma_rx.irq_en);
    active = active || (r->dma_tx.irq_stat & r->dma_tx.irq_en);
    qemu_set_irq(s->irq, active);
}

void qup_geni_se_m_cmd_done(QupGeniSeRegs *r, uint32_t irq)
{
    r->geni_status &= ~M_GENI_CMD_ACTIVE;
    r->geni_m_irq_status |= irq;
}

/*
 * RX_LAST_BYTE_VALID can describe only the last FIFO word, so fill a
 * partial word before appending another one.
 */
bool qup_geni_se_rx_push_byte(QupGeniSeRegs *r, uint8_t byte)
{
    if (r->rx_last_byte_cnt > 0 && r->rx_fifo_len > 0) {
        if (r->rx_tail_closed) {
            return false;
        }
        r->rx_fifo[r->rx_fifo_len - 1] |= (uint32_t)byte
                                          << (r->rx_last_byte_cnt * 8);
        r->rx_last_byte_cnt = (r->rx_last_byte_cnt + 1) % BYTES_PER_FIFO_WORD;
        return true;
    }
    if (r->rx_fifo_len >= QUP_GENI_SE_FIFO_DEPTH_WORDS) {
        return false;
    }
    r->rx_fifo[r->rx_fifo_len++] = byte;
    r->rx_last_byte_cnt = 1;
    return true;
}

size_t qup_geni_se_rx_room(const QupGeniSeRegs *r)
{
    if (r->rx_tail_closed) {
        return 0;
    }
    return (QUP_GENI_SE_FIFO_DEPTH_WORDS - r->rx_fifo_len) *
           BYTES_PER_FIFO_WORD +
           (r->rx_last_byte_cnt > 0 ?
            BYTES_PER_FIFO_WORD - r->rx_last_byte_cnt : 0);
}

/* Take the oldest word of a non-empty RX FIFO */
static uint32_t qup_se_rx_pop(QupGeniSeRegs *r)
{
    uint32_t word = r->rx_fifo[0];

    r->rx_fifo_len--;
    memmove(&r->rx_fifo[0], &r->rx_fifo[1],
            r->rx_fifo_len * sizeof(r->rx_fifo[0]));
    if (r->rx_fifo_len == 0) {
        r->rx_last_byte_cnt = 0;
        r->rx_tail_closed = false;
    }
    return word;
}

void qup_geni_se_rx_flush(QupGeniSeRegs *r)
{
    r->rx_fifo_len = 0;
    r->rx_last_byte_cnt = 0;
    r->rx_tail_closed = false;
}

hwaddr qup_geni_se_dma_addr(const QupGeniSeDma *dma)
{
    return ((hwaddr)dma->ptr_h << 32) | dma->ptr_l;
}

void qup_geni_se_dma_finish(QupGeniSeDma *dma, bool ok)
{
    dma->armed = false;
    dma->irq_stat |= ok ? DMA_DONE : DMA_AHB_ERR;
}

bool qup_geni_se_dma_write(QupGeniSeState *s, hwaddr addr,
                           const uint8_t *data, size_t len)
{
    return address_space_write(&s->dma_as, addr, MEMTXATTRS_UNSPECIFIED,
                               data, len) == MEMTX_OK;
}

bool qup_geni_se_dma_read(QupGeniSeState *s, hwaddr addr, uint8_t *buf,
                          size_t len)
{
    return address_space_read(&s->dma_as, addr, MEMTXATTRS_UNSPECIFIED,
                              buf, len) == MEMTX_OK;
}

bool qup_geni_se_run_dma(QupGeniSeState *s, void (*fn)(QupGeniSeState *))
{
    if (s->dma_busy) {
        return false;
    }
    s->dma_busy = true;
    fn(s);
    s->dma_busy = false;
    return true;
}

/* @reg is the offset from the start of one direction's registers */
static bool qup_dma_reg_read(const QupGeniSeDma *dma, hwaddr reg,
                             uint32_t *value)
{
    switch (reg) {
    case DMA_PTR_L:
        *value = dma->ptr_l;
        break;
    case DMA_PTR_H:
        *value = dma->ptr_h;
        break;
    case DMA_ATTR:
        *value = dma->attr;
        break;
    case DMA_LEN:
        *value = dma->len;
        break;
    case DMA_IRQ_EN:
        *value = dma->irq_en;
        break;
    case DMA_IRQ_STAT:
        *value = dma->irq_stat;
        break;
    default:
        return false;
    }
    return true;
}

static bool qup_dma_reg_write(QupGeniSeState *s, QupGeniSeDma *dma,
                              hwaddr reg, uint32_t value, bool *update_irq)
{
    switch (reg) {
    case DMA_PTR_L:
        dma->ptr_l = value;
        break;
    case DMA_PTR_H:
        dma->ptr_h = value;
        break;
    case DMA_ATTR:
        dma->attr = value;
        break;
    case DMA_LEN:
        dma->len = value;
        dma->done = 0;
        dma->armed = s->regs.dma_mode_enabled && value > 0;
        break;
    case DMA_IRQ_EN:
        dma->irq_en = value;
        *update_irq = true;
        break;
    case DMA_IRQ_EN_SET:
        dma->irq_en |= value;
        *update_irq = true;
        break;
    case DMA_IRQ_EN_CLR:
        dma->irq_en &= ~value;
        *update_irq = true;
        break;
    case DMA_IRQ_CLR:
        dma->irq_stat &= ~value;
        *update_irq = true;
        break;
    case DMA_FSM_RST:
        if (value & 1) {
            dma->armed = false;
            dma->irq_stat |= DMA_RESET_DONE;
            *update_irq = true;
        }
        break;
    default:
        return false;
    }
    return true;
}

static uint64_t qup_read(void *opaque, hwaddr offset, unsigned size)
{
    QupGeniSeState *s = QUP_GENI_SE(opaque);
    QupGeniSeRegs *r = &s->regs;
    const QupGeniSeProtocol *p = qup_geni_se_protocol(s);
    uint32_t value = 0;

    switch (offset) {
    case SE_GENI_STATUS:
        return r->geni_status;
    case GENI_FW_REVISION_RO:
        return r->fw_revision;
    case SE_GENI_M_IRQ_STATUS:
        return r->geni_m_irq_status;
    case SE_GENI_M_IRQ_EN:
        return r->geni_m_irq_en;
    case SE_GENI_S_IRQ_STATUS:
        return r->geni_s_irq_status;
    case SE_GENI_S_IRQ_EN:
        return r->geni_s_irq_en;
    case SE_GENI_M_CMD0:
        return r->geni_m_cmd0;
    case SE_GENI_TX_WATERMARK_REG:
        return r->geni_tx_watermark;
    case SE_GENI_S_CMD0:
        return r->geni_s_cmd0;
    case SE_GENI_RX_WATERMARK_REG:
        return r->geni_rx_watermark;
    case SE_GENI_RX_RFR_WATERMARK_REG:
        return r->geni_rx_rfr_watermark;
    case SE_GENI_TX_PACKING_CFG0:
        return r->geni_tx_packing_cfg0;
    case SE_GENI_TX_PACKING_CFG1:
        return r->geni_tx_packing_cfg1;
    case SE_GENI_RX_PACKING_CFG0:
        return r->geni_rx_packing_cfg0;
    case SE_GENI_RX_PACKING_CFG1:
        return r->geni_rx_packing_cfg1;
    case SE_GENI_DMA_MODE_EN:
        return r->dma_mode_enabled;
    case SE_DMA_RX_BASE + DMA_LEN_IN:
        return r->dma_rx.done;
    case SE_GENI_M_GP_LENGTH:
        return r->geni_m_gp_length;
    case SE_GENI_S_GP_LENGTH:
        return r->geni_s_gp_length;
    case SE_GENI_IOS:
        return 0x3; /* The serial lines idle high */
    case SE_HW_PARAM0:
        return (QUP_GENI_SE_FIFO_WIDTH_BITS << TX_FIFO_WIDTH_SHFT) |
               (QUP_GENI_SE_FIFO_DEPTH_WORDS << TX_FIFO_DEPTH_SHFT);
    case SE_HW_PARAM1:
        return (QUP_GENI_SE_FIFO_WIDTH_BITS << RX_FIFO_WIDTH_SHFT) |
               (QUP_GENI_SE_FIFO_DEPTH_WORDS << RX_FIFO_DEPTH_SHFT);
    case GENI_SER_M_CLK_CFG:
    case GENI_SER_S_CLK_CFG:
    case SE_GENI_CLK_SEL:
    case GENI_OUTPUT_CTRL:
    case GENI_FORCE_DEFAULT:
    case GENI_IF_DISABLE_RO:
    case SE_GSI_EVENT_EN:
    case SE_IRQ_EN:
        return 0;
    case SE_GENI_TX_FIFO_STATUS:
        return p->tx_fifo_words ? p->tx_fifo_words(s) : 0;
    case SE_GENI_TX_FIFO_N:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "qup-geni-se: TX FIFO read not supported\n");
        return 0;
    case SE_GENI_RX_FIFO_STATUS:
        value = r->rx_fifo_len & RX_FIFO_WC_MSK;
        /* Without RX_LAST, the guest treats a short word as four bytes */
        if (r->rx_fifo_len > 0 && r->rx_last_byte_cnt > 0) {
            r->rx_tail_closed = true;
            value |= RX_LAST |
                     ((r->rx_last_byte_cnt << RX_LAST_BYTE_VALID_SHFT) &
                      RX_LAST_BYTE_VALID_MSK);
        }
        return value;
    case SE_GENI_RX_FIFO_N:
        if (r->rx_fifo_len == 0) {
            return 0;
        }
        value = qup_se_rx_pop(r);
        if (p->rx_popped) {
            p->rx_popped(s);
        }
        qup_geni_se_update_irq(s);
        return value;
    default:
        if (qup_dma_reg_read(&r->dma_rx, offset - SE_DMA_RX_BASE, &value)) {
            return value;
        }
        if (qup_dma_reg_read(&r->dma_tx, offset - SE_DMA_TX_BASE, &value)) {
            return value;
        }
        if (p->read && p->read(s, offset, &value)) {
            return value;
        }
        qemu_log_mask(LOG_UNIMP,
                      "qup-geni-se: unimplemented read from offset 0x%"
                      HWADDR_PRIx "\n", offset);
        return 0;
    }
}

/* Returns true if an interrupt line may have changed */
static bool qup_reg_write(QupGeniSeState *s, hwaddr offset, uint32_t value)
{
    QupGeniSeRegs *r = &s->regs;
    const QupGeniSeProtocol *p = qup_geni_se_protocol(s);
    bool update_irq = false;

    switch (offset) {
    case SE_GENI_M_IRQ_CLEAR:
        r->geni_m_irq_status &= ~value;
        if (p->latch_irqs) {
            p->latch_irqs(s);
        }
        return true;
    case SE_GENI_M_IRQ_EN:
        r->geni_m_irq_en = value;
        return true;
    case SE_GENI_M_IRQ_EN_SET:
        r->geni_m_irq_en |= value;
        return true;
    case SE_GENI_M_IRQ_EN_CLEAR:
        r->geni_m_irq_en &= ~value;
        return true;
    case SE_GENI_S_IRQ_EN:
        r->geni_s_irq_en = value;
        return true;
    case SE_GENI_S_IRQ_CLEAR:
        r->geni_s_irq_status &= ~value;
        return true;
    case SE_GENI_S_IRQ_EN_SET:
        r->geni_s_irq_en |= value;
        return true;
    case SE_GENI_S_IRQ_EN_CLEAR:
        r->geni_s_irq_en &= ~value;
        return true;
    case SE_GENI_TX_WATERMARK_REG:
        r->geni_tx_watermark = value;
        if (p->latch_irqs) {
            p->latch_irqs(s);
        }
        return true;
    case SE_GENI_RX_WATERMARK_REG:
        r->geni_rx_watermark = value;
        if (p->rx_watermark_changed) {
            p->rx_watermark_changed(s);
        }
        return true;
    case SE_GENI_RX_RFR_WATERMARK_REG:
        r->geni_rx_rfr_watermark = value;
        return false;
    case SE_GENI_TX_PACKING_CFG0:
        r->geni_tx_packing_cfg0 = value;
        return false;
    case SE_GENI_TX_PACKING_CFG1:
        r->geni_tx_packing_cfg1 = value;
        return false;
    case SE_GENI_RX_PACKING_CFG0:
        r->geni_rx_packing_cfg0 = value;
        return false;
    case SE_GENI_RX_PACKING_CFG1:
        r->geni_rx_packing_cfg1 = value;
        return false;
    case SE_GENI_M_GP_LENGTH:
        r->geni_m_gp_length = value;
        return false;
    case SE_GENI_S_GP_LENGTH:
        r->geni_s_gp_length = value;
        return false;
    case GENI_SER_M_CLK_CFG:
    case GENI_SER_S_CLK_CFG:
    case SE_GENI_CLK_SEL:
    case GENI_OUTPUT_CTRL:
    case GENI_FORCE_DEFAULT:
    case SE_GSI_EVENT_EN:
    case SE_IRQ_EN:
    case SE_GENI_S_IRQ_STATUS:
        return false;
    case SE_GENI_CFG_SEQ_START:
        if (value & 1) {
            qemu_log_mask(LOG_UNIMP,
                          "qup-geni-se: configuration sequence start "
                          "attempted - protocol switching not supported\n");
        }
        return false;
    case SE_GENI_M_CMD0:
        if (!p->m_cmd) {
            break;
        }
        r->geni_m_cmd0 = value;
        p->m_cmd(s, (value & M_OPCODE_MSK) >> M_OPCODE_SHFT, value);
        return true;
    case SE_GENI_TX_FIFO_N:
        if (!p->tx_fifo_write) {
            break;
        }
        p->tx_fifo_write(s, value);
        return true;
    case SE_GENI_S_CMD0:
        if (!p->s_cmd) {
            break;
        }
        r->geni_s_cmd0 = value;
        p->s_cmd(s, (value & M_OPCODE_MSK) >> M_OPCODE_SHFT);
        return true;
    case SE_GENI_DMA_MODE_EN:
        r->dma_mode_enabled = value & 1;
        if (!r->dma_mode_enabled) {
            /* Leaving DMA mode drops any armed or running transfer */
            r->dma_rx.armed = false;
            r->dma_tx.armed = false;
        }
        return false;
    case SE_GENI_M_CMD_CTRL_REG:
        if (!p->m_stop) {
            break;
        }
        if (!(value & (GENI_CMD_ABORT | GENI_CMD_CANCEL))) {
            return false;
        }
        p->m_stop(s, value & GENI_CMD_ABORT ? M_CMD_ABORT : M_CMD_CANCEL);
        return true;
    case SE_GENI_S_CMD_CTRL_REG:
        if (!p->s_stop) {
            break;
        }
        if (!(value & (GENI_CMD_ABORT | GENI_CMD_CANCEL))) {
            return false;
        }
        p->s_stop(s, value & GENI_CMD_ABORT ? S_CMD_ABORT : S_CMD_CANCEL);
        return true;
    default:
        if (qup_dma_reg_write(s, &r->dma_rx, offset - SE_DMA_RX_BASE, value,
                              &update_irq)) {
            return update_irq;
        }
        if (qup_dma_reg_write(s, &r->dma_tx, offset - SE_DMA_TX_BASE, value,
                              &update_irq)) {
            return update_irq;
        }
        if (p->write && p->write(s, offset, value)) {
            return false;
        }
        break;
    }

    qemu_log_mask(LOG_UNIMP,
                  "qup-geni-se: unimplemented write to offset 0x%"
                  HWADDR_PRIx " value 0x%" PRIx32 "\n", offset, value);
    return false;
}

/* Whether a write to @offset may have made room to receive */
static bool qup_may_unblock_rx(hwaddr offset)
{
    switch (offset) {
    case SE_GENI_S_CMD0:
    case SE_DMA_RX_BASE + DMA_LEN:
    case SE_GENI_S_CMD_CTRL_REG:
        return true;
    default:
        return false;
    }
}

static void qup_write(void *opaque, hwaddr offset, uint64_t value,
                      unsigned size)
{
    QupGeniSeState *s = QUP_GENI_SE(opaque);
    const QupGeniSeProtocol *p;

    if (qup_reg_write(s, offset, value)) {
        qup_geni_se_update_irq(s);
    }
    /* The write may have loaded another protocol */
    p = qup_geni_se_protocol(s);
    if (p->run && (offset == SE_GENI_M_CMD0 ||
                   offset == SE_DMA_TX_BASE + DMA_LEN ||
                   offset == SE_DMA_RX_BASE + DMA_LEN)) {
        p->run(s);
        qup_geni_se_update_irq(s);
    }
    if (p->written) {
        p->written(s);
    }
    if (p->rx_ready && qup_may_unblock_rx(offset)) {
        p->rx_ready(s);
    }
}

static const MemoryRegionOps qup_ops = {
    .read = qup_read,
    .write = qup_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static void qup_reset_hold(Object *obj, ResetType type)
{
    QupGeniSeState *s = QUP_GENI_SE(obj);
    QupGeniSeRegs *r = &s->regs;
    const QupGeniSeProtocol *p = qup_geni_se_protocol(s);

    if (p->stop) {
        p->stop(s);
    }
    s->dma_busy = false;
    memset(r, 0, sizeof(*r));
    r->fw_revision = (GENI_SE_UART << FW_REV_PROTOCOL_SHFT) | FW_REV_VERSION;
    r->geni_tx_watermark = DEF_TX_WM;
    r->geni_rx_watermark = DEF_RX_WM;
    r->geni_rx_rfr_watermark = DEF_RX_WM;
    /*
     * Loading firmware enables the DMA interrupts, and Linux relies on a boot
     * loader having done that for the one that ends an FSM reset.
     */
    r->dma_rx.irq_en = QUP_DMA_IRQS;
    r->dma_tx.irq_en = QUP_DMA_IRQS;
    qup_geni_uart_protocol.reset(s);
    p = qup_geni_se_protocol(s);
    if (p->latch_irqs) {
        p->latch_irqs(s);
    }
    qup_geni_se_update_irq(s);
    if (p->rx_ready) {
        p->rx_ready(s);
    }
}

static void qup_realize(DeviceState *dev, Error **errp)
{
    QupGeniSeState *s = QUP_GENI_SE(dev);

    if (!s->dma_mr) {
        error_setg(errp, "'memory' link not set");
        return;
    }

    /* address_space_init() holds its own reference on the region */
    address_space_init(&s->dma_as, s->dma_mr, "qup-geni-se-dma");
    s->dma_as_ready = true;

    qup_geni_uart_realize(s);
}

static void qup_init(Object *obj)
{
    QupGeniSeState *s = QUP_GENI_SE(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &qup_ops, s, TYPE_QUP_GENI_SE,
                          QUP_GENI_SE_MMIO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
}

static void qup_finalize(Object *obj)
{
    QupGeniSeState *s = QUP_GENI_SE(obj);

    /* Forget any wait on the chardev backend */
    qup_geni_uart_protocol.stop(s);
    if (s->dma_as_ready) {
        address_space_destroy(&s->dma_as);
    }
}

static int qup_post_load(void *opaque, int version_id)
{
    QupGeniSeState *s = opaque;
    QupGeniSeRegs *r = &s->regs;

    /* Reject invalid array indices and shift counts before use */
    if (r->rx_fifo_len > QUP_GENI_SE_FIFO_DEPTH_WORDS ||
        r->rx_last_byte_cnt >= BYTES_PER_FIFO_WORD ||
        (r->rx_last_byte_cnt > 0 && r->rx_fifo_len == 0) ||
        (r->rx_tail_closed && r->rx_last_byte_cnt == 0) ||
        r->dma_rx.done > r->dma_rx.len ||
        r->dma_tx.done > r->dma_tx.len) {
        return -EINVAL;
    }
    qup_geni_se_update_irq(s);
    if (!qup_geni_uart_protocol.post_load(s)) {
        return -EINVAL;
    }
    return 0;
}

static const VMStateDescription vmstate_qup_geni_se_dma = {
    .name = "qup_geni_se/dma",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(ptr_l, QupGeniSeDma),
        VMSTATE_UINT32(ptr_h, QupGeniSeDma),
        VMSTATE_UINT32(attr, QupGeniSeDma),
        VMSTATE_UINT32(len, QupGeniSeDma),
        VMSTATE_UINT32(done, QupGeniSeDma),
        VMSTATE_UINT32(irq_en, QupGeniSeDma),
        VMSTATE_UINT32(irq_stat, QupGeniSeDma),
        VMSTATE_BOOL(armed, QupGeniSeDma),
        VMSTATE_END_OF_LIST()
    },
};

static const VMStateDescription vmstate_qup_geni_se_regs = {
    .name = "qup_geni_se/regs",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(fw_revision, QupGeniSeRegs),
        VMSTATE_UINT32(geni_status, QupGeniSeRegs),
        VMSTATE_UINT32(geni_m_cmd0, QupGeniSeRegs),
        VMSTATE_UINT32(geni_m_irq_status, QupGeniSeRegs),
        VMSTATE_UINT32(geni_m_irq_en, QupGeniSeRegs),
        VMSTATE_UINT32(geni_s_cmd0, QupGeniSeRegs),
        VMSTATE_UINT32(geni_s_irq_status, QupGeniSeRegs),
        VMSTATE_UINT32(geni_s_irq_en, QupGeniSeRegs),
        VMSTATE_UINT32(geni_tx_watermark, QupGeniSeRegs),
        VMSTATE_UINT32(geni_rx_watermark, QupGeniSeRegs),
        VMSTATE_UINT32(geni_rx_rfr_watermark, QupGeniSeRegs),
        VMSTATE_UINT32(geni_m_gp_length, QupGeniSeRegs),
        VMSTATE_UINT32(geni_s_gp_length, QupGeniSeRegs),
        VMSTATE_UINT32(geni_tx_packing_cfg0, QupGeniSeRegs),
        VMSTATE_UINT32(geni_tx_packing_cfg1, QupGeniSeRegs),
        VMSTATE_UINT32(geni_rx_packing_cfg0, QupGeniSeRegs),
        VMSTATE_UINT32(geni_rx_packing_cfg1, QupGeniSeRegs),
        VMSTATE_UINT32_ARRAY(rx_fifo, QupGeniSeRegs,
                             QUP_GENI_SE_FIFO_DEPTH_WORDS),
        VMSTATE_UINT32(rx_fifo_len, QupGeniSeRegs),
        VMSTATE_UINT32(rx_last_byte_cnt, QupGeniSeRegs),
        VMSTATE_BOOL(rx_tail_closed, QupGeniSeRegs),
        VMSTATE_BOOL(dma_mode_enabled, QupGeniSeRegs),
        VMSTATE_STRUCT(dma_rx, QupGeniSeRegs, 1,
                       vmstate_qup_geni_se_dma, QupGeniSeDma),
        VMSTATE_STRUCT(dma_tx, QupGeniSeRegs, 1,
                       vmstate_qup_geni_se_dma, QupGeniSeDma),
        VMSTATE_END_OF_LIST()
    },
};

static const VMStateDescription vmstate_qup_geni_se = {
    .name = "qup_geni_se",
    .version_id = 1,
    .minimum_version_id = 1,
    .post_load = qup_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_STRUCT(regs, QupGeniSeState, 1,
                       vmstate_qup_geni_se_regs, QupGeniSeRegs),
        VMSTATE_STRUCT(uart.regs, QupGeniSeState, 1,
                       vmstate_qup_geni_uart, QupGeniUartRegs),
        VMSTATE_END_OF_LIST()
    },
};

static const Property qup_properties[] = {
    DEFINE_PROP_CHR("chardev", QupGeniSeState, uart.chr),
    DEFINE_PROP_LINK("memory", QupGeniSeState, dma_mr,
                     TYPE_MEMORY_REGION, MemoryRegion *),
};

static void qup_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = qup_realize;
    dc->vmsd = &vmstate_qup_geni_se;
    dc->desc = "Qualcomm QUP GENI serial engine";
    device_class_set_props(dc, qup_properties);
    rc->phases.hold = qup_reset_hold;
}

static const TypeInfo qup_geni_se_info = {
    .name = TYPE_QUP_GENI_SE,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(QupGeniSeState),
    .instance_init = qup_init,
    .instance_finalize = qup_finalize,
    .class_init = qup_class_init,
};

static void qup_register_types(void)
{
    type_register_static(&qup_geni_se_info);
}

type_init(qup_register_types)
