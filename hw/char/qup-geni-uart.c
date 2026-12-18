/*
 * Qualcomm QUP GENI serial engine: UART protocol
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/misc/qup-geni-se-internal.h"

/* UART specific registers */
#define SE_UART_IO_MACRO_CTRL           0x240
#define SE_UART_TX_TRANS_CFG            0x25c
#define SE_UART_TX_WORD_LEN             0x268
#define SE_UART_TX_STOP_BIT_LEN         0x26c
#define SE_UART_RX_TRANS_CFG            0x280
#define SE_UART_RX_WORD_LEN             0x28c
#define SE_UART_RX_STALE_CNT            0x294
#define SE_UART_TX_PARITY_CFG           0x2a4
#define SE_UART_RX_PARITY_CFG           0x2a8
#define SE_UART_MANUAL_RFR              0x2ac

#define STALE_TIMEOUT                   160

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

const QupGeniSeProtocol qup_geni_uart_protocol = {
    .read = qup_uart_read,
    .write = qup_uart_write,
    .reset = qup_uart_reset,
};
