/*
 * Qualcomm QUP GENI serial engine: interface between the common part of the
 * device and the protocols it runs
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_QUP_GENI_SE_INTERNAL_H
#define HW_MISC_QUP_GENI_SE_INTERNAL_H

#include "chardev/char-fe.h"
#include "hw/core/sysbus.h"
#include "hw/misc/qup-geni-se.h"
#include "migration/vmstate.h"
#include "qom/object.h"
#include "system/memory.h"

/* Common SE registers */
#define GENI_FORCE_DEFAULT              0x020
#define GENI_OUTPUT_CTRL                0x024
#define SE_GENI_STATUS                  0x040
#define GENI_SER_M_CLK_CFG              0x048
#define GENI_SER_S_CLK_CFG              0x04c
#define GENI_IF_DISABLE_RO              0x064
#define GENI_FW_REVISION_RO             0x068
#define SE_GENI_CLK_SEL                 0x07c
#define SE_GENI_CFG_SEQ_START           0x084
#define SE_GENI_DMA_MODE_EN             0x258
#define SE_GENI_TX_PACKING_CFG0         0x260
#define SE_GENI_TX_PACKING_CFG1         0x264
#define SE_GENI_RX_PACKING_CFG0         0x284
#define SE_GENI_RX_PACKING_CFG1         0x288
#define SE_GENI_M_CMD0                  0x600
#define SE_GENI_M_CMD_CTRL_REG          0x604
#define SE_GENI_M_IRQ_STATUS            0x610
#define SE_GENI_M_IRQ_EN                0x614
#define SE_GENI_M_IRQ_CLEAR             0x618
#define SE_GENI_M_IRQ_EN_SET            0x61c
#define SE_GENI_M_IRQ_EN_CLEAR          0x620
#define SE_GENI_S_CMD0                  0x630
#define SE_GENI_S_CMD_CTRL_REG          0x634
#define SE_GENI_S_IRQ_STATUS            0x640
#define SE_GENI_S_IRQ_EN                0x644
#define SE_GENI_S_IRQ_CLEAR             0x648
#define SE_GENI_S_IRQ_EN_SET            0x64c
#define SE_GENI_S_IRQ_EN_CLEAR          0x650
#define SE_GENI_TX_FIFO_N               0x700
#define SE_GENI_RX_FIFO_N               0x780
#define SE_GENI_TX_FIFO_STATUS          0x800
#define SE_GENI_RX_FIFO_STATUS          0x804
#define SE_GENI_TX_WATERMARK_REG        0x80c
#define SE_GENI_RX_WATERMARK_REG        0x810
#define SE_GENI_RX_RFR_WATERMARK_REG    0x814
#define SE_GENI_IOS                     0x908
#define SE_GENI_M_GP_LENGTH             0x910
#define SE_GENI_S_GP_LENGTH             0x914
#define SE_GSI_EVENT_EN                 0xe18
#define SE_IRQ_EN                       0xe1c
#define SE_HW_PARAM0                    0xe24
#define SE_HW_PARAM1                    0xe28

/* DMA registers: the two directions are laid out alike */
#define SE_DMA_TX_BASE                  0xc30
#define SE_DMA_RX_BASE                  0xd30
#define DMA_PTR_L                       0x00
#define DMA_PTR_H                       0x04
#define DMA_ATTR                        0x08
#define DMA_LEN                         0x0c
#define DMA_IRQ_STAT                    0x10
#define DMA_IRQ_CLR                     0x14
#define DMA_IRQ_EN                      0x18
#define DMA_IRQ_EN_SET                  0x1c
#define DMA_IRQ_EN_CLR                  0x20
/* Receive only */
#define DMA_LEN_IN                      0x24
#define DMA_FSM_RST                     0x28

/* Status register fields */
#define M_GENI_CMD_ACTIVE               (1U << 0)
#define S_GENI_CMD_ACTIVE               (1U << 12)

/* GENI_M_CMD_CTRL_REG / GENI_S_CMD_CTRL_REG fields */
#define GENI_CMD_ABORT                  (1U << 1)
#define GENI_CMD_CANCEL                 (1U << 2)

/* FW revision fields */
#define FW_REV_PROTOCOL_SHFT            8
#define FW_REV_VERSION                  1

/* Protocol constants */
#define GENI_SE_UART                    2

/* M_CMD0 / S_CMD0 fields */
#define M_OPCODE_MSK                    0xf8000000U
#define M_OPCODE_SHFT                   27

/* Main sequencer interrupt bits (IRQ_STATUS, IRQ_EN and IRQ_CLEAR) */
#define M_CMD_DONE                      (1U << 0)
#define M_CMD_CANCEL                    (1U << 4)
#define M_CMD_ABORT                     (1U << 5)
#define M_TX_FIFO_WATERMARK             (1U << 30)

/* Secondary sequencer interrupt bits */
#define S_CMD_DONE                      (1U << 0)
#define S_CMD_CANCEL                    (1U << 4)
#define S_CMD_ABORT                     (1U << 5)
#define S_RX_FIFO_WR_ERR                (1U << 25)
#define S_RX_FIFO_WATERMARK             (1U << 26)
#define S_RX_FIFO_LAST                  (1U << 27)

/* RX FIFO status fields */
#define RX_LAST                         (1U << 31)
#define RX_LAST_BYTE_VALID_MSK          0x70000000U
#define RX_LAST_BYTE_VALID_SHFT         28
#define RX_FIFO_WC_MSK                  0x01ffffffU

#define DMA_DONE                        (1U << 0)
#define DMA_EOT                         (1U << 1)
#define DMA_AHB_ERR                     (1U << 2)
#define DMA_RESET_DONE                  (1U << 3)

#define BYTES_PER_FIFO_WORD             4
#define QUP_GENI_SE_FIFO_DEPTH_WORDS    64
#define QUP_GENI_SE_FIFO_WIDTH_BITS     32
#define DEF_TX_WM                       2
#define DEF_RX_WM                       2
#define DMA_CHUNK_SIZE                  4096

#define UART_TX_QUEUE_BYTES             (QUP_GENI_SE_FIFO_DEPTH_WORDS * \
                                         BYTES_PER_FIFO_WORD)

/* One direction of the engine's DMA */
typedef struct QupGeniSeDma {
    uint32_t ptr_l;
    uint32_t ptr_h;
    uint32_t attr;
    uint32_t len;
    /* How much of @len has been moved */
    uint32_t done;
    uint32_t irq_en;
    uint32_t irq_stat;
    /* A buffer is programmed, and has not completed or been dropped */
    bool armed;
} QupGeniSeDma;

/* The registers and FIFO that the protocols share */
typedef struct QupGeniSeRegs {
    /* The protocol and version of the loaded firmware */
    uint32_t fw_revision;
    uint32_t geni_status;
    uint32_t geni_m_cmd0;
    uint32_t geni_m_irq_status;
    uint32_t geni_m_irq_en;
    uint32_t geni_s_cmd0;
    uint32_t geni_s_irq_status;
    uint32_t geni_s_irq_en;
    uint32_t geni_tx_watermark;
    uint32_t geni_rx_watermark;
    uint32_t geni_rx_rfr_watermark;
    uint32_t geni_m_gp_length;
    uint32_t geni_s_gp_length;
    uint32_t geni_tx_packing_cfg0;
    uint32_t geni_tx_packing_cfg1;
    uint32_t geni_rx_packing_cfg0;
    uint32_t geni_rx_packing_cfg1;

    uint32_t rx_fifo[QUP_GENI_SE_FIFO_DEPTH_WORDS];
    uint32_t rx_fifo_len;
    /* Valid bytes in the final RX FIFO word; 0 means the word is full */
    uint32_t rx_last_byte_cnt;
    /* Set once the guest observes the size of a short final word */
    bool rx_tail_closed;

    bool dma_mode_enabled;
    QupGeniSeDma dma_rx;
    QupGeniSeDma dma_tx;
} QupGeniSeRegs;

typedef struct QupGeniUartRegs {
    uint32_t tx_trans_cfg;
    uint32_t rx_trans_cfg;
    uint32_t tx_word_len;
    uint32_t rx_word_len;
    uint32_t tx_stop_bit_len;
    uint32_t rx_stale_cnt;
    uint32_t tx_parity_cfg;
    uint32_t rx_parity_cfg;
    uint32_t loopback_cfg;
    uint32_t io_macro_ctrl;
    uint32_t manual_rfr;
    uint32_t tx_trans_len;

    /* Bytes written to the TX FIFO that the backend has not accepted yet */
    uint8_t tx_pending[UART_TX_QUEUE_BYTES];
    uint32_t tx_pending_len;
    uint32_t tx_remaining;
    bool tx_enabled;
    bool rx_enabled;
} QupGeniUartRegs;

/* What the UART protocol adds to the engine */
typedef struct QupGeniUart {
    CharFrontend chr;
    guint tx_watch;
    QupGeniUartRegs regs;
} QupGeniUart;

typedef struct QupGeniSeState QupGeniSeState;
DECLARE_INSTANCE_CHECKER(QupGeniSeState, QUP_GENI_SE, TYPE_QUP_GENI_SE)

/*
 * What a protocol does with the engine.  The common code decodes the registers
 * that the protocols share and calls in here.  Any hook may be left NULL.
 */
typedef struct QupGeniSeProtocol {
    /* The protocol's own registers: return false if @offset is not one */
    bool (*read)(QupGeniSeState *s, hwaddr offset, uint32_t *value);
    bool (*write)(QupGeniSeState *s, hwaddr offset, uint32_t value);
    /* Reset the protocol's own state */
    void (*reset)(QupGeniSeState *s);
    /* Set again the status bits that follow a level */
    void (*latch_irqs)(QupGeniSeState *s);
    /* @value was written to M_CMD0 */
    void (*m_cmd)(QupGeniSeState *s, uint32_t opcode, uint32_t value);
    void (*tx_fifo_write)(QupGeniSeState *s, uint32_t word);
    /* The fill level of the TX FIFO */
    uint32_t (*tx_fifo_words)(QupGeniSeState *s);
    /* A register write has been handled */
    void (*written)(QupGeniSeState *s);
    /* Abandon what is in progress, keeping the configuration */
    void (*stop)(QupGeniSeState *s);
    void (*s_cmd)(QupGeniSeState *s, uint32_t opcode);
    /* A word was read from the RX FIFO */
    void (*rx_popped)(QupGeniSeState *s);
    void (*rx_watermark_changed)(QupGeniSeState *s);
    /* There may be room to receive again */
    void (*rx_ready)(QupGeniSeState *s);
    /* A command or a DMA buffer was set up: move what can be moved */
    void (*run)(QupGeniSeState *s);
    /* Cancel or abort, ending the command with @irq */
    void (*m_stop)(QupGeniSeState *s, uint32_t irq);
    void (*s_stop)(QupGeniSeState *s, uint32_t irq);
    /* Check the migrated state, returning false if it cannot be used */
    bool (*post_load)(QupGeniSeState *s);
} QupGeniSeProtocol;

struct QupGeniSeState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq;
    QupGeniSeRegs regs;

    /* The region DMA goes through, set by the board */
    MemoryRegion *dma_mr;
    AddressSpace dma_as;
    bool dma_as_ready;
    /* Prevent DMA to this device's MMIO from recursively starting DMA */
    bool dma_busy;

    QupGeniUart uart;
};

extern const QupGeniSeProtocol qup_geni_uart_protocol;
extern const VMStateDescription vmstate_qup_geni_uart;
void qup_geni_uart_realize(QupGeniSeState *s);

void qup_geni_se_update_irq(QupGeniSeState *s);
/* End the command on the main sequencer, setting @irq */
void qup_geni_se_m_cmd_done(QupGeniSeRegs *r, uint32_t irq);
/* Append to the RX FIFO, returning false if there is no room */
bool qup_geni_se_rx_push_byte(QupGeniSeRegs *r, uint8_t byte);
/* How many more bytes the RX FIFO takes */
size_t qup_geni_se_rx_room(const QupGeniSeRegs *r);
void qup_geni_se_rx_flush(QupGeniSeRegs *r);
hwaddr qup_geni_se_dma_addr(const QupGeniSeDma *dma);
/* Disarm @dma and report how it ended */
void qup_geni_se_dma_finish(QupGeniSeDma *dma, bool ok);
bool qup_geni_se_dma_write(QupGeniSeState *s, hwaddr addr,
                           const uint8_t *data, size_t len);
bool qup_geni_se_dma_read(QupGeniSeState *s, hwaddr addr, uint8_t *buf,
                          size_t len);
/*
 * Call @fn to move DMA data, unless one of its accesses is what got here, in
 * which case return false.
 */
bool qup_geni_se_run_dma(QupGeniSeState *s, void (*fn)(QupGeniSeState *));

#endif /* HW_MISC_QUP_GENI_SE_INTERNAL_H */
