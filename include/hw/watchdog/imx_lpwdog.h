/*
 * i.MX LPWatchdog block emulation code
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * Based on hw/watchdog/wdt_imx2.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef IMX_LPWDT_H
#define IMX_LPWDT_H

#include "qemu/bitops.h"
#include "hw/core/sysbus.h"
#include "hw/core/irq.h"
#include "hw/core/ptimer.h"
#include "qom/object.h"

#define TYPE_IMX_LPWDT "imx.lpwdt"
OBJECT_DECLARE_SIMPLE_TYPE(IMXLpWdtState, IMX_LPWDT)

enum IMXLpWdtRegisters {
    IMX_LPWDT_CS  = 0x0,   /* Control and Status */
    IMX_LPWDT_CNT  = 0x4,  /* Counter */
    IMX_LPWDT_TOVAL = 0x8, /* Timeout Value */
    IMX_LPWDT_WIN = 0xC,   /* Watchdog Window */
};

#define IMX_LPWDT_MMIO_SIZE 0x10

/* Control Register definitions */
#define IMX_LPWDT_CS_STOP        BIT(0)                 /* STOP Enable */
#define IMX_LPWDT_CS_WAIT        BIT(1)                 /* WAIT Enable */
#define IMX_LPWDT_CS_DEBUG       BIT(2)                 /* Debug Enable */
#define IMX_LPWDT_CS_TEST        (BIT(3) | BIT(4))      /* Test */
#define IMX_LPWDT_CS_UPDATE      BIT(5)                 /* Updates Allowed */
#define IMX_LPWDT_CS_INT         BIT(6)                 /* Interrupt */
#define IMX_LPWDT_CS_EN          BIT(7)                 /* WDOG Enable */
#define IMX_LPWDT_CS_CLK         (BIT(8) | BIT(9))      /* Clock */
#define IMX_LPWDT_CS_RCS         BIT(10)                /* Reconfig Success */
#define IMX_LPWDT_CS_UL          BIT(11)                /* Unlock Status */
#define IMX_LPWDT_CS_PRES        BIT(12)                /* Prescaler */
#define IMX_LPWDT_CS_32EN        BIT(13)                /* 32-bit */
#define IMX_LPWDT_CS_FLG         BIT(14)                /* Interrupt occurred */
#define IMX_LPWDT_CS_WIN         BIT(15)                /* Window mode enable */

#define IMX_LPWDT_REFRESH_KEY    (0xB480A602)
#define IMX_LPWDT_UNLOCK_KEY     (0xD928C520)

#define IMX_LPWDT_WRITABLE      (BIT(0) | BIT(2) | BIT(3))
#define IMX_LPWDT_CONFIGURED    (0x0)

struct IMXLpWdtState {
    /* <private> */
    SysBusDevice parent_obj;

    /*< public >*/
    MemoryRegion mmio;
    qemu_irq irq;

    struct ptimer_state *timer;
    uint8_t freq_khz;

    uint8_t writable;
    uint32_t cs;
    uint32_t cnt;
    uint32_t toval;
    uint32_t win;

    uint32_t shadow_cs;
    uint32_t shadow_toval;
    uint32_t shadow_win;
};

#endif /* IMX_LPWDT_H */
