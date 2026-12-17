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

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/bitops.h"
#include "qemu/module.h"
#include "system/watchdog.h"
#include "system/reset.h"
#include "migration/vmstate.h"
#include "hw/core/qdev-properties.h"

#include "hw/watchdog/imx_lpwdog.h"
#include "trace.h"

static bool imx_lpwdt_is_configured(void *opaque)
{
    IMXLpWdtState *s = IMX_LPWDT(opaque);

    if (!(s->cs & IMX_LPWDT_CS_WIN)) {
        /* Clear WIN bit because WIN is not enabled anyway */
        s->writable &= ~BIT(3);
    }

    return (s->writable == IMX_LPWDT_CONFIGURED);
}

static void imx_lpwdt_update_timer(IMXLpWdtState *s, bool start)
{
    ptimer_transaction_begin(s->timer);
    ptimer_stop(s->timer);

    if (start) {
        ptimer_set_limit(s->timer, s->toval, 1);
        ptimer_run(s->timer, 1);
    }

    ptimer_transaction_commit(s->timer);
}

static void imx_lpwdt_lock(void *opaque)
{
    trace_imx_lpwdt_msg("LOCK");
    IMXLpWdtState *s = IMX_LPWDT(opaque);
    s->cs &= ~IMX_LPWDT_CS_UL;
}

static void imx_lpwdt_unlock(void *opaque)
{
    trace_imx_lpwdt_msg("UNLOCK");
    IMXLpWdtState *s = IMX_LPWDT(opaque);
    s->cs |= IMX_LPWDT_CS_UL;
    s->cs &= ~IMX_LPWDT_CS_RCS;

    if (s->cs & IMX_LPWDT_CS_UPDATE) {
        s->writable = IMX_LPWDT_WRITABLE;
    }
}

static void imx_lpwdt_refresh(void *opaque)
{
    trace_imx_lpwdt_msg("REFRESH");
    IMXLpWdtState *s = IMX_LPWDT(opaque);
    s->cnt = 0;

    imx_lpwdt_update_timer(s, s->cs & IMX_LPWDT_CS_EN);
}

static void imx_lpwdt_shadow_write(void *opaque, hwaddr addr,
                                   uint32_t value)
{
    IMXLpWdtState *s = IMX_LPWDT(opaque);

    /* The WDOG is not writable */
    if (imx_lpwdt_is_configured(opaque)) {
        return;
    }

    switch (addr) {
    case IMX_LPWDT_CS:
        s->shadow_cs = value;
        break;
    case IMX_LPWDT_TOVAL:
        s->shadow_toval = value;
        break;
    case IMX_LPWDT_WIN:
        s->shadow_win = value;
        break;
    default:
        return;
    }

    /* Clear bit corresponding to the written register */
    s->writable &= ~BIT(addr >> 2);

    /* Write final configuration */
    if (imx_lpwdt_is_configured(opaque)) {
        s->cs = s->shadow_cs;
        s->toval = s->shadow_toval;
        s->win = (s->cs & IMX_LPWDT_CS_WIN) ? s->shadow_win : s->win;

        imx_lpwdt_lock(opaque);

        /* Indicate that the watchdog reconfiguration was successful */
        s->cs |= IMX_LPWDT_CS_RCS;

        trace_imx_lpwdt_msg("CONFIG SUCCESS");

        imx_lpwdt_update_timer(s, s->cs & IMX_LPWDT_CS_EN);
    }
}

static void imx_lpwdt_reset_hold(Object *obj, ResetType type)
{
    IMXLpWdtState *s = IMX_LPWDT(obj);
    trace_imx_lpwdt_msg("RESET");

    ptimer_transaction_begin(s->timer);
    ptimer_stop(s->timer);
    ptimer_transaction_commit(s->timer);

    s->writable = IMX_LPWDT_WRITABLE;
    s->cs = 0x00002900;
    s->cnt = 0;
    s->toval = BIT(10);
    s->win = 0;
    s->shadow_cs = 0;
    s->shadow_toval = 0;
    s->shadow_win = 0;

    qemu_set_irq(s->irq, 0);
}

static void imx_lpwdt_interrupt(void *opaque)
{
    IMXLpWdtState *s = IMX_LPWDT(opaque);

    if (s->cs & IMX_LPWDT_CS_INT) {
        s->cs |= IMX_LPWDT_CS_FLG;
        trace_imx_lpwdt_msg("INTERRUPT");
        qemu_set_irq(s->irq, 1);
    }
}

static void imx_lpwdt_expired(void *opaque)
{
    IMXLpWdtState *s = IMX_LPWDT(opaque);

    if (s->cs & IMX_LPWDT_CS_EN) {
        imx_lpwdt_interrupt(opaque);
    }
}

static uint64_t imx_lpwdt_read(void *opaque, hwaddr addr, unsigned int size)
{
    IMXLpWdtState *s = IMX_LPWDT(opaque);
    uint32_t value = 0;

    switch (addr) {
    case IMX_LPWDT_CS:
        value = s->cs;
        break;
    case IMX_LPWDT_CNT:
        value = s->cnt = ptimer_get_count(s->timer);
        break;
    case IMX_LPWDT_TOVAL:
        value = s->toval;
        break;
    case IMX_LPWDT_WIN:
        value = s->win;
        break;
    }

    trace_imx_lpwdt_read(addr, value);
    return value;
}

static void imx_lpwdt_write(void *opaque, hwaddr addr,
                            uint64_t value, unsigned int size)
{
    IMXLpWdtState *s = IMX_LPWDT(opaque);
    trace_imx_lpwdt_write(addr, value);

    if ((addr == IMX_LPWDT_CS) && (value & IMX_LPWDT_CS_FLG)) {
        s->cs &= ~(IMX_LPWDT_CS_FLG);
        qemu_set_irq(s->irq, 0);
    }

    if (addr == IMX_LPWDT_CNT) {
        s->cnt = value;

        if (s->cnt == IMX_LPWDT_REFRESH_KEY) {
            imx_lpwdt_refresh(opaque);
        }

        if (s->cnt == IMX_LPWDT_UNLOCK_KEY) {
            imx_lpwdt_unlock(opaque);
        }

        return;
    }

    if (!(s->cs & IMX_LPWDT_CS_UL)) {
        return;
    }

    imx_lpwdt_shadow_write(opaque, addr, value);
}

static const MemoryRegionOps imx_lpwdt_ops = {
    .read  = imx_lpwdt_read,
    .write = imx_lpwdt_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        /*
         * Our device would not work correctly if the guest was doing
         * unaligned access. This might not be a limitation on the
         * real device but in practice there is no reason for a guest
         * to access this device unaligned.
         */
        .min_access_size = 4,
        .max_access_size = 4,
        .unaligned = false,
    },
};

static const VMStateDescription vmstate_imx_lpwdt = {
    .name = TYPE_IMX_LPWDT,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(cs, IMXLpWdtState),
        VMSTATE_UINT32(cnt, IMXLpWdtState),
        VMSTATE_UINT32(toval, IMXLpWdtState),
        VMSTATE_UINT32(win, IMXLpWdtState),
        VMSTATE_UINT8(writable, IMXLpWdtState),
        VMSTATE_UINT32(shadow_cs, IMXLpWdtState),
        VMSTATE_UINT32(shadow_toval, IMXLpWdtState),
        VMSTATE_UINT32(shadow_win, IMXLpWdtState),

        VMSTATE_PTIMER(timer, IMXLpWdtState),
        VMSTATE_END_OF_LIST()
    }
};

static void imx_lpwdt_realize(DeviceState *dev, Error **errp)
{
    IMXLpWdtState *s = IMX_LPWDT(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    if (!s->freq_khz) {
        error_setg(errp, "%s: freq-khz must be non-zero", TYPE_IMX_LPWDT);
        return;
    }

    memory_region_init_io(&s->mmio, OBJECT(dev),
                          &imx_lpwdt_ops, s,
                          TYPE_IMX_LPWDT,
                          IMX_LPWDT_MMIO_SIZE);
    sysbus_init_mmio(sbd, &s->mmio);
    sysbus_init_irq(sbd, &s->irq);

    s->timer = ptimer_init(imx_lpwdt_expired, s,
                           PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT |
                           PTIMER_POLICY_NO_COUNTER_ROUND_DOWN);
    ptimer_transaction_begin(s->timer);
    ptimer_set_freq(s->timer,  s->freq_khz * 1000);
    ptimer_set_limit(s->timer, UINT16_MAX, 1);
    ptimer_transaction_commit(s->timer);
}

static const Property imx_lpwdt_properties[] = {
    DEFINE_PROP_UINT8("freq-khz", IMXLpWdtState, freq_khz, 32),
};

static void imx_lpwdt_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = imx_lpwdt_realize;
    rc->phases.hold = imx_lpwdt_reset_hold;
    device_class_set_props(dc, imx_lpwdt_properties);
    dc->vmsd = &vmstate_imx_lpwdt;
    dc->desc = "i.MX LP Watchdog timer";
    set_bit(DEVICE_CATEGORY_WATCHDOG, dc->categories);
}

static const TypeInfo imx_lpwdt_info = {
    .name          = TYPE_IMX_LPWDT,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(IMXLpWdtState),
    .class_init    = imx_lpwdt_class_init,
};

static void imx_lpwdt_register_type(void)
{
    type_register_static(&imx_lpwdt_info);
}
type_init(imx_lpwdt_register_type)
