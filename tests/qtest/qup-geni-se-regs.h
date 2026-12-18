/*
 * Registers of the QUP GENI serial engine that its qtests share
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef QTEST_QUP_GENI_SE_REGS_H
#define QTEST_QUP_GENI_SE_REGS_H

#define SE_GENI_STATUS              0x040
#define SE_GENI_DMA_MODE_EN         0x258
#define SE_GENI_M_CMD0              0x600
#define SE_GENI_M_CMD_CTRL          0x604
#define SE_GENI_M_IRQ_STATUS        0x610
#define SE_GENI_M_IRQ_EN            0x614
#define SE_GENI_M_IRQ_CLEAR         0x618
#define SE_GENI_S_CMD0              0x630
#define SE_GENI_S_CMD_CTRL          0x634
#define SE_GENI_S_IRQ_STATUS        0x640
#define SE_GENI_S_IRQ_EN            0x644
#define SE_GENI_S_IRQ_CLEAR         0x648
#define SE_GENI_TX_FIFOn            0x700
#define SE_GENI_RX_FIFOn            0x780
#define SE_GENI_TX_FIFO_STATUS      0x800
#define SE_GENI_RX_FIFO_STATUS      0x804
#define SE_GENI_TX_WATERMARK_REG    0x80c
#define SE_GENI_RX_WATERMARK_REG    0x810

#define SE_DMA_TX_PTR_L             0xc30
#define SE_DMA_TX_PTR_H             0xc34
#define SE_DMA_TX_LEN               0xc3c
#define SE_DMA_TX_IRQ_STAT          0xc40
#define SE_DMA_TX_IRQ_CLR           0xc44
#define SE_DMA_TX_IRQ_EN_SET        0xc4c
#define SE_DMA_TX_FSM_RST           0xc58
#define SE_DMA_RX_PTR_L             0xd30
#define SE_DMA_RX_PTR_H             0xd34
#define SE_DMA_RX_LEN               0xd3c
#define SE_DMA_RX_IRQ_STAT          0xd40
#define SE_DMA_RX_IRQ_CLR           0xd44
#define SE_DMA_RX_IRQ_EN_SET        0xd4c
#define SE_DMA_RX_LEN_IN            0xd54
#define SE_DMA_RX_FSM_RST           0xd58

#define DMA_DONE                    (1U << 0)
#define DMA_EOT                     (1U << 1)
#define DMA_ERROR                   (1U << 2)
#define DMA_RESET_DONE              (1U << 3)

#define M_GENI_CMD_ACTIVE           (1U << 0)
#define S_GENI_CMD_ACTIVE           (1U << 12)

/* GENI_M_CMD_CTRL and GENI_S_CMD_CTRL fields */
#define GENI_CMD_ABORT              (1U << 1)
#define GENI_CMD_CANCEL             (1U << 2)

#define M_CMD_DONE                  (1U << 0)
#define M_CMD_ABORT                 (1U << 5)
#define M_TX_FIFO_WATERMARK         (1U << 30)

#define S_CMD_CANCEL                (1U << 4)
#define S_RX_FIFO_WATERMARK         (1U << 26)
#define S_RX_FIFO_LAST              (1U << 27)

#define RX_LAST                     (1U << 31)
#define RX_LAST_BYTE_VALID_MSK      (0x7U << 28)
#define RX_LAST_BYTE_VALID_SHFT     28
#define RX_FIFO_WC_MSK              0x1ffffffU

#define M_OPCODE_SHFT               27

#endif
