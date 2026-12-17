/*
 * i.MX LPUART
 *
 * Copyright 2025-2026 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef IMX_LPUART_H
#define IMX_LPUART_H

#include "hw/core/sysbus.h"
#include "chardev/char-fe.h"
#include "chardev/char-serial.h"
#include "hw/core/qdev-clock.h"
#include "qom/object.h"
#include "qemu/fifo32.h"

#define TYPE_IMX_LPUART "imx.lpuart"
OBJECT_DECLARE_SIMPLE_TYPE(IMXLpuartState, IMX_LPUART)

#define LPUART_FIFO_SIZE      (16) /* Max FIFO size */

/* Bit time in nanoseconds for the given baud rate */
#define BIT_TIME_NS(baud_rate)     (INT64_C(1000000000) / (baud_rate))

#define AGE_DURATION_NS(num_bits, baud_rate) \
    ((num_bits) * BIT_TIME_NS(baud_rate))

enum IMXLpuartRegs {
   LPUART_VERID,
   LPUART_PARAM,
   LPUART_GLOBAL,
   LPUART_PINCFG,
   LPUART_BAUD,
   LPUART_STAT,
   LPUART_CTRL,
   LPUART_DATA,
   LPUART_MATCH,
   LPUART_MODIR,
   LPUART_FIFO,
   LPUART_WATER,
   LPUART_DATARO = 0x30 / 4,
   LPUART_MCR = 0x40 / 4,
   LPUART_MSR,
   LPUART_REIR,
   LPUART_TEIR,
   LPUART_HDCR,
   LPUART_TOCR,
   LPUART_TOSR,
   LPUART_TIMEOUT_0 = 0x60 / 4,
   LPUART_TIMEOUT_3 = LPUART_TIMEOUT_0 + 3,
   LPUART_TCBR_0 = 0x200 / 4,
   LPUART_TCBR_128 = LPUART_TCBR_0 + 127,
   LPUART_TDBR_0 = 0x400 / 4,
   LPUART_TDBR_255 = LPUART_TDBR_0 + 255,
   MAX_LPUART_REGS
};

/* Register fields */
#define LPUART_GLOBAL_RST      BIT(1)

#define LPUART_BAUD_SBR        (0x1FFF)
#define LPUART_BAUD_LBKDIE     BIT(15)
#define LPUART_BAUD_SBNS       BIT(13)
#define LPUART_BAUD_OSR        (0x1FU << 24)

#define LPUART_STAT_LBKDIF     BIT(31)
#define LPUART_STAT_TDRE       BIT(23)
#define LPUART_STAT_TC         BIT(22)
#define LPUART_STAT_RDRF       BIT(21)
#define LPUART_STAT_PF         BIT(16)
#define LPUART_STAT_FE         BIT(17)
#define LPUART_STAT_NF         BIT(18)
#define LPUART_STAT_OR         BIT(19)

#define LPUART_STAT_CLR_FLAGS  (LPUART_STAT_FE | LPUART_STAT_OR | \
                                LPUART_STAT_NF | LPUART_STAT_PF)

#define LPUART_CTRL_PT         BIT(0)
#define LPUART_CTRL_PE         BIT(1)
#define LPUART_CTRL_ILT        BIT(2)
#define LPUART_CTRL_WAKE       BIT(3)
#define LPUART_CTRL_M          BIT(4)
#define LPUART_CTRL_RSRC       BIT(5)
#define LPUART_CTRL_DOZEEN     BIT(6)
#define LPUART_CTRL_LOOPS      BIT(7)
#define LPUART_CTRL_IDLECFG    (BIT(8) | BIT(9) | BIT(10))
#define LPUART_CTRL_M7         BIT(11)
#define LPUART_CTRL_MA2IE      BIT(14)
#define LPUART_CTRL_MA1IE      BIT(15)
#define LPUART_CTRL_SBK        BIT(16)
#define LPUART_CTRL_RWU        BIT(17)
#define LPUART_CTRL_RE         BIT(18)
#define LPUART_CTRL_TE         BIT(19)
#define LPUART_CTRL_ILIE       BIT(20)
#define LPUART_CTRL_RIE        BIT(21)
#define LPUART_CTRL_TCIE       BIT(22)
#define LPUART_CTRL_TIE        BIT(23)
#define LPUART_CTRL_PEIE       BIT(24)
#define LPUART_CTRL_FEIE       BIT(25)
#define LPUART_CTRL_NEIE       BIT(26)
#define LPUART_CTRL_ORIE       BIT(27)
#define LPUART_CTRL_TXINV      BIT(28)
#define LPUART_CTRL_TXDIR      BIT(29)
#define LPUART_CTRL_R9T8       BIT(30)
#define LPUART_CTRL_R8T9       BIT(31)

#define LPUART_FIFO_RXFIFOSIZE (BIT(0) | BIT(1) | BIT(2))
#define LPUART_FIFO_RXFE       BIT(3)
#define LPUART_FIFO_TXFIFOSIZE (BIT(4) | BIT(5) | BIT(6))
#define LPUART_FIFO_TXFE       BIT(7)
#define LPUART_FIFO_RXUFE      BIT(8)
#define LPUART_FIFO_TXOFE      BIT(9)
#define LPUART_FIFO_RXFLUSH    BIT(14)
#define LPUART_FIFO_TXFLUSH    BIT(15)
#define LPUART_FIFO_RXUF       BIT(16)
#define LPUART_FIFO_TXOF       BIT(17)
#define LPUART_FIFO_RXEMPT     BIT(22)
#define LPUART_FIFO_TXEMPT     BIT(23)
#define LPUART_FIFO_CLR_BITS   (LPUART_FIFO_TXOF | LPUART_FIFO_RXUF)
#define LPUART_FIFO_WRITABLE   (LPUART_FIFO_TXFLUSH | LPUART_FIFO_RXFLUSH | \
                                LPUART_FIFO_TXOFE | LPUART_FIFO_RXUFE | \
                                LPUART_FIFO_TXFE | LPUART_FIFO_RXFE)

#define LPUART_DATA_LINBRK     BIT(10)
#define LPUART_DATA_MASK       (0x3ff)

#define LPUART_WATER_TXWATER    (0xF)
#define LPUART_WATER_RXWATER    (0xF << 16)
#define LPUART_WATER_WRITABLE   (LPUART_WATER_TXWATER | LPUART_WATER_RXWATER)

#define LPUART_RXCOUNT_MASK     (0x1F << 24)
#define LPUART_TXCOUNT_MASK     (0x1F << 8)
#define GET_LPUART_RXWATER(value) ((value >> 16) & 0xF)
#define GET_LPUART_TXWATER(value) (value & 0xF)
#define GET_LPUART_RXCOUNT(value) ((value >> 24) & 0x1F)
#define GET_LPUART_TXCOUNT(value) ((value >> 8) & 0x1F)
#define SET_LPUART_RXCOUNT(reg, value) \
        (reg = (reg & ~LPUART_RXCOUNT_MASK) | ((value & 0x1F) << 24))
#define SET_LPUART_TXCOUNT(reg, value) \
        (reg = (reg & ~LPUART_TXCOUNT_MASK) | ((value & 0x1F) << 8))

/* Bits that when written actually clear the associated flags */
#define LPUART_STAT_CLR_BITS    (BIT(31) | BIT(30) | BIT(20) | BIT(19) | \
                                 BIT(18) | BIT(17) | BIT(16) | BIT(15) | \
                                 BIT(14))

struct IMXLpuartState {
    /*< private >*/
    SysBusDevice parent_obj;

    /*< public >*/
    MemoryRegion iomem;
    QEMUTimer timer;
    QEMUSerialSetParams ssp;
    Fifo32 rx_fifo;
    Fifo32 tx_fifo;
    Clock *clk;
    uint8_t frame_size;

    uint32_t regs[MAX_LPUART_REGS];

#define LPUART_RDRF_IRQ BIT(0)
#define LPUART_TDRE_IRQ BIT(1)
#define LPUART_TC_IRQ   BIT(2)
    uint8_t irq_mask;
    qemu_irq irq;
    CharFrontend chr;
};

#endif
