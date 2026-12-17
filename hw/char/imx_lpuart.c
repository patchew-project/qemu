/*
 * i.MX LPUART
 *
 * Copyright 2025-2026 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/char/imx_lpuart.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-properties-system.h"
#include "migration/vmstate.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/fifo32.h"
#include "trace.h"

#define MHz     (1000000ULL)
#define MAX_CTRL_CHAR   (31)

static const VMStateDescription vmstate_imx_lpuart = {
    .name = TYPE_IMX_LPUART,
    .version_id = 3,
    .minimum_version_id = 3,
    .fields = (const VMStateField[]) {
        VMSTATE_FIFO32(rx_fifo, IMXLpuartState),
        VMSTATE_FIFO32(tx_fifo, IMXLpuartState),
        VMSTATE_TIMER(timer, IMXLpuartState),
        VMSTATE_UINT32_ARRAY(regs, IMXLpuartState, MAX_LPUART_REGS),
        VMSTATE_END_OF_LIST()
    },
};

static void imx_lpuart_send_brk(IMXLpuartState *s)
{
    int brk = 1;

    qemu_chr_fe_ioctl(&s->chr, CHR_IOCTL_SERIAL_SET_BREAK, &brk);
    timer_del(&s->timer);
}

static uint64_t imx_lpuart_compute_baudrate(IMXLpuartState *s)
{
    uint32_t sbr = s->regs[LPUART_BAUD] & LPUART_BAUD_SBR;
    uint32_t osr = (s->regs[LPUART_BAUD] & LPUART_BAUD_OSR) >> 24;

    osr = osr ? osr + 1 : 16;

    if (!sbr) {
        return 0;
    }

    return clock_get_hz(s->clk) / (osr * sbr);
}

static void imx_lpuart_update_params(IMXLpuartState *s)
{
    s->ssp.stop_bits = s->regs[LPUART_BAUD] & LPUART_BAUD_SBNS ? 2 : 1;
    s->ssp.data_bits = s->regs[LPUART_CTRL] & LPUART_CTRL_M7 ? 7 : 8;
    s->ssp.speed = imx_lpuart_compute_baudrate(s);
    s->ssp.parity = 'N';

    s->frame_size = s->ssp.data_bits + s->ssp.stop_bits + 1;

    if (s->regs[LPUART_CTRL] & LPUART_CTRL_PE) {
        s->frame_size++;
        s->ssp.parity = s->regs[LPUART_CTRL] & LPUART_CTRL_PT ? 'O' : 'E';
    }

    if (s->ssp.speed) {
        qemu_chr_fe_ioctl(&s->chr, CHR_IOCTL_SERIAL_SET_PARAMS, &s->ssp);
    }
}

static void imx_lpuart_irq(IMXLpuartState *s, int level, uint8_t mask)
{
    if (level) {
        s->irq_mask |= mask;
    } else {
        s->irq_mask &= ~mask;
    }

    qemu_set_irq(s->irq, s->irq_mask ? 1 : 0);
}

static void imx_lpuart_tx_fifo_timer_restart(void *opaque)
{
    /*
     * Timer starts ticking when
     * TX LPUART_FIFO is non empty and below trigger level.
     * Timer is reset if new character is received or
     * a LPUART_FIFO read occurs.
     * Timer triggers an interrupt when duration of
     * 8 characters has passed.
     */
    IMXLpuartState *s = (IMXLpuartState *) opaque;

    if (s->ssp.speed &&
        !(s->regs[LPUART_FIFO] & LPUART_FIFO_TXOF) &&
        !(s->regs[LPUART_FIFO] & LPUART_FIFO_TXEMPT)) {
        timer_mod_ns(&s->timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                     AGE_DURATION_NS(s->frame_size, s->ssp.speed));
    } else {
        timer_del(&s->timer);
    }
}

static void imx_lpuart_rx_fifo_push(IMXLpuartState *s, uint32_t value)
{
    uint8_t rx_water = GET_LPUART_RXWATER(s->regs[LPUART_WATER]);
    uint8_t rx_count = GET_LPUART_RXCOUNT(s->regs[LPUART_WATER]);
    s->regs[LPUART_FIFO] &= ~LPUART_FIFO_RXEMPT;

    if (fifo32_is_full(&s->rx_fifo)) {
        return;
    }

    SET_LPUART_RXCOUNT(s->regs[LPUART_WATER], ++rx_count);
    fifo32_push(&s->rx_fifo, value);

    /**
     * Poke receiver:
     * - on any ctrl character, such as an Enter
     * - on any character if FIFO is not enabled
     * - if FIFO is enabled and rx_count > rx_water
     */
    if (!(s->regs[LPUART_FIFO] & LPUART_FIFO_RXFE) ||
        (rx_count > rx_water) || value <= MAX_CTRL_CHAR) {
        s->regs[LPUART_STAT] |= LPUART_STAT_RDRF;

        if (s->regs[LPUART_CTRL] & LPUART_CTRL_RIE) {
            imx_lpuart_irq(s, 1, LPUART_RDRF_IRQ);
        }
    }
}

static void imx_lpuart_tx_fifo_push(IMXLpuartState *s, uint32_t value)
{
    uint8_t tx_water = GET_LPUART_TXWATER(s->regs[LPUART_WATER]);
    uint8_t tx_count = GET_LPUART_TXCOUNT(s->regs[LPUART_WATER]);
    bool fifo_empty = fifo32_is_empty(&s->tx_fifo);

    if (fifo32_is_full(&s->tx_fifo)) {
        s->regs[LPUART_FIFO] |= LPUART_FIFO_TXOF;
        return;
    }

    SET_LPUART_TXCOUNT(s->regs[LPUART_WATER], ++tx_count);
    fifo32_push(&s->tx_fifo, value);

    if (!(s->regs[LPUART_FIFO] & LPUART_FIFO_TXFE) ||
        (tx_count > tx_water)) {
        s->regs[LPUART_STAT] &= ~LPUART_STAT_TDRE;
    }

    if (fifo_empty) {
        s->regs[LPUART_FIFO] &= ~LPUART_FIFO_TXEMPT;
        s->regs[LPUART_STAT] &= ~LPUART_STAT_TC;

        imx_lpuart_tx_fifo_timer_restart(s);
    }
}

static uint32_t imx_lpuart_rx_fifo_pop(IMXLpuartState *s)
{
    uint8_t rx_water = GET_LPUART_RXWATER(s->regs[LPUART_WATER]);
    uint8_t rx_count = GET_LPUART_RXCOUNT(s->regs[LPUART_WATER]);
    uint32_t ch = 0;

    if (fifo32_is_empty(&s->rx_fifo)) {
        return 0;
    }

    SET_LPUART_RXCOUNT(s->regs[LPUART_WATER], --rx_count);

    ch = fifo32_pop(&s->rx_fifo);
    s->regs[LPUART_DATA] |= (ch & LPUART_DATA_MASK);

    if (!(s->regs[LPUART_FIFO] & LPUART_FIFO_RXFE) ||
        (rx_count <= rx_water) || ch <= MAX_CTRL_CHAR) {
        s->regs[LPUART_STAT] &= ~LPUART_STAT_RDRF;

        if (s->regs[LPUART_CTRL] & LPUART_CTRL_RIE) {
            imx_lpuart_irq(s, 0, LPUART_RDRF_IRQ);
        }
    }

    if (!rx_count) {
        s->regs[LPUART_FIFO] |= LPUART_FIFO_RXEMPT;
    }

    return ch;
}

static uint32_t imx_lpuart_tx_fifo_pop(IMXLpuartState *s)
{
    uint8_t tx_water = GET_LPUART_TXWATER(s->regs[LPUART_WATER]);
    uint8_t tx_count = GET_LPUART_TXCOUNT(s->regs[LPUART_WATER]);
    uint32_t ch = 0;

    if (fifo32_is_empty(&s->tx_fifo)) {
        return 0;
    }

    SET_LPUART_TXCOUNT(s->regs[LPUART_WATER], --tx_count);

    ch = fifo32_pop(&s->tx_fifo);
    s->regs[LPUART_DATA] |= (ch & LPUART_DATA_MASK);

    if (!(s->regs[LPUART_FIFO] & LPUART_FIFO_TXFE) ||
        (tx_count <= tx_water)) {
        s->regs[LPUART_STAT] |= LPUART_STAT_TDRE;

        if (s->regs[LPUART_CTRL] & LPUART_CTRL_TIE) {
            imx_lpuart_irq(s, 1, LPUART_TDRE_IRQ);
        }
    }

    if (!tx_count) {
        s->regs[LPUART_FIFO] |= LPUART_FIFO_TXEMPT;
        s->regs[LPUART_STAT] |= LPUART_STAT_TC;

        if (s->regs[LPUART_CTRL] & LPUART_CTRL_TCIE) {
            imx_lpuart_irq(s, 1, LPUART_TC_IRQ);
        }
    }

    return ch;
}

static gboolean imx_lpuart_tx_fifo_update(void *do_not_use, GIOCondition cond,
                                          void *opaque)
{
    IMXLpuartState *s = (IMXLpuartState *) opaque;
    uint8_t ch;

    /* instant drain the fifo when there's no back-end */
    if (!qemu_chr_fe_backend_connected(&s->chr)) {
        fifo32_reset(&s->tx_fifo);
        return G_SOURCE_REMOVE;
    }

    if (fifo32_is_empty(&s->tx_fifo)) {
        return G_SOURCE_REMOVE;
    }

    ch = imx_lpuart_tx_fifo_pop(s) & UINT8_MAX;
    if (!qemu_chr_fe_write(&s->chr, &ch, 1)) {
        return G_SOURCE_REMOVE;
    }

    if (!fifo32_is_empty(&s->tx_fifo)) {
        /* Continue consuming characters from the TX fifo */
        imx_lpuart_tx_fifo_timer_restart(s);
    } else {
        timer_del(&s->timer);
    }

    return G_SOURCE_CONTINUE;
}

static void imx_lpuart_rx_fifo_flush(IMXLpuartState *s)
{
    fifo32_reset(&s->rx_fifo);
    s->regs[LPUART_FIFO] |= LPUART_FIFO_RXEMPT;
    s->regs[LPUART_STAT] &= ~LPUART_STAT_RDRF;
    SET_LPUART_RXCOUNT(s->regs[LPUART_WATER], 0);
}

static void imx_lpuart_tx_fifo_flush(IMXLpuartState *s)
{
    fifo32_reset(&s->tx_fifo);
    s->regs[LPUART_FIFO] |= LPUART_FIFO_TXEMPT;
    s->regs[LPUART_STAT] |= LPUART_STAT_TDRE | LPUART_STAT_TC;
    SET_LPUART_TXCOUNT(s->regs[LPUART_WATER], 0);
}

static void imx_lpuart_fifo_timer_int(void *opaque)
{
    IMXLpuartState *s = (IMXLpuartState *) opaque;

    imx_lpuart_tx_fifo_update(NULL, G_IO_OUT, s);
}

static void imx_lpuart_reset(IMXLpuartState *s)
{
    memset(s->regs, 0, sizeof(s->regs));

    s->regs[LPUART_VERID] = 0x04040007;
    s->regs[LPUART_PARAM] = 0x00000404;
    s->regs[LPUART_BAUD] = 0x0F000004;
    s->regs[LPUART_STAT] = 0x00C00000;
    s->regs[LPUART_DATA] = 0x00001000;
    s->regs[LPUART_FIFO] = 0x00C00033;
    s->regs[LPUART_DATARO] = s->regs[LPUART_DATA];
    s->regs[LPUART_TOSR] = 0x0000000F;

    s->irq_mask = 0;
    fifo32_reset(&s->rx_fifo);
    fifo32_reset(&s->tx_fifo);
    timer_del(&s->timer);

    if (s->clk) {
        imx_lpuart_update_params(s);
    }
}

static void imx_lpuart_reset_hold(Object *obj, ResetType type)
{
    IMXLpuartState *s = IMX_LPUART(obj);

    imx_lpuart_reset(s);
}

static uint64_t imx_lpuart_read(void *opaque, hwaddr offset,
                                unsigned size)
{
    IMXLpuartState *s = (IMXLpuartState *)opaque;
    Chardev *chr = qemu_chr_fe_get_driver(&s->chr);
    uint64_t value = 0;

    if (offset >= MAX_LPUART_REGS * 4) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }

    offset >>= 2;

    switch (offset) {
    case LPUART_DATA:
    case LPUART_DATARO:
        if (!(s->regs[LPUART_FIFO] & LPUART_FIFO_RXEMPT)) {
            value = imx_lpuart_rx_fifo_pop(s) & LPUART_DATA_MASK;

            if (!value) {
                s->regs[LPUART_FIFO] |= LPUART_FIFO_RXUF;
            }

            /* Clear flags */
            s->regs[LPUART_STAT] &= ~(LPUART_STAT_CLR_FLAGS);
        } else {
            s->regs[LPUART_FIFO] |= LPUART_FIFO_RXUF;
        }
        break;
    default:
        break;
    }

    value = value ? value : s->regs[offset];

    trace_imx_lpuart_read(chr ? chr->label : "NODEV", offset << 2, value);

    return value;
}

static void imx_lpuart_write(void *opaque, hwaddr offset,
                             uint64_t value, unsigned size)
{
    IMXLpuartState *s = (IMXLpuartState *)opaque;
    Chardev *chr = qemu_chr_fe_get_driver(&s->chr);
    uint32_t clr_bits = 0;

    if (offset >= MAX_LPUART_REGS * 4) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return;
    }

    offset >>= 2;
    value &= UINT32_MAX;

    trace_imx_lpuart_write(chr ? chr->label : "NODEV", offset << 2, value);

    switch (offset) {
    case LPUART_VERID ... LPUART_PARAM: /* Read-only */
    case LPUART_DATARO:
        return;
    case LPUART_GLOBAL:
        if (value & LPUART_GLOBAL_RST) {
            imx_lpuart_reset(s);
        }
        break;
    case LPUART_STAT:
        clr_bits = value & LPUART_STAT_CLR_BITS;

        /* Clear these bits */
        value = s->regs[LPUART_STAT] & (~clr_bits);
        break;
    case LPUART_CTRL:
        if (value & LPUART_CTRL_RE & ~(s->regs[LPUART_CTRL])) {
            /* Enabled Receiver -> can accept input */
            qemu_chr_fe_accept_input(&s->chr);
        }

        if ((~(value & LPUART_CTRL_TIE)) & s->regs[LPUART_CTRL]) {
            /* Clearing the bit clears the irq */
            imx_lpuart_irq(s, 0, LPUART_TDRE_IRQ);
        }

        if ((~(value & LPUART_CTRL_TCIE)) & s->regs[LPUART_CTRL]) {
            /* Clearing the bit clears the irq */
            imx_lpuart_irq(s, 0, LPUART_TC_IRQ);
        }

        if (value & LPUART_CTRL_SBK) {
            imx_lpuart_send_brk(s);
        }

        break;
    case LPUART_DATA:
        if (s->regs[LPUART_CTRL] & LPUART_CTRL_TE) {
            /* This will write to the screen according to the BAUD rate */
            imx_lpuart_tx_fifo_push(s, value & LPUART_DATA_MASK);
        }
        break;
    case LPUART_WATER:
        if (s->regs[LPUART_CTRL] & LPUART_CTRL_TE) {
            return;
        }

        value &= LPUART_WATER_WRITABLE;
        break;
    case LPUART_FIFO:
        value &= (LPUART_FIFO_WRITABLE & (~LPUART_FIFO_CLR_BITS));
        value |= (s->regs[LPUART_FIFO] & (~LPUART_FIFO_WRITABLE));

        if (value & LPUART_FIFO_RXFLUSH) {
            imx_lpuart_rx_fifo_flush(s);
        }

        if (value & LPUART_FIFO_TXFLUSH) {
            imx_lpuart_tx_fifo_flush(s);
        }
        break;
    default:
        break;
    }

    s->regs[offset] = value;

    if (offset == LPUART_CTRL || offset == LPUART_BAUD) {
        imx_lpuart_update_params(s);
    }
}

static int imx_lpuart_can_receive(void *opaque)
{
    IMXLpuartState *s = (IMXLpuartState *)opaque;

    /* Is Receiver enabled? */
    if (!(s->regs[LPUART_CTRL] & LPUART_CTRL_RE)) {
        return 0;
    }

    return fifo32_num_free(&s->rx_fifo) ? 1 : 0;
}

static void imx_put_data(void *opaque, uint32_t value)
{
    IMXLpuartState *s = (IMXLpuartState *)opaque;
    Chardev *chr = qemu_chr_fe_get_driver(&s->chr);

    trace_imx_lpuart_put_data(chr ? chr->label : "NODEV", value);

    imx_lpuart_rx_fifo_push(s, value);
}

static void imx_lpuart_receive(void *opaque, const uint8_t *buf, int size)
{
    for (int i = 0; i < size; i++) {
        imx_put_data(opaque, buf[i]);
    }
}

static void imx_lpuart_event(void *opaque, QEMUChrEvent event)
{
    if (event == CHR_EVENT_BREAK) {
        imx_put_data(opaque, LPUART_DATA_LINBRK);
    }
}

#define IMX_LPUART_REG_ACCESS          \
    .valid = {                     \
        .min_access_size = 4,      \
        .max_access_size = 4,      \
        .unaligned = false,        \
    },                             \
    .impl = {                      \
        .min_access_size = 4,      \
        .max_access_size = 4,      \
    }

static const struct MemoryRegionOps imx_lpuart_ops = {
    .read = imx_lpuart_read,
    .write = imx_lpuart_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    IMX_LPUART_REG_ACCESS,
};

static void imx_lpuart_realize(DeviceState *dev, Error **errp)
{
    IMXLpuartState *s = IMX_LPUART(dev);

    s->clk = qdev_init_clock_in(dev, "clk", NULL, NULL, 0);
    clock_set_hz(s->clk, 24 * MHz);

    fifo32_create(&s->rx_fifo, LPUART_FIFO_SIZE);
    fifo32_create(&s->tx_fifo, LPUART_FIFO_SIZE);
    timer_init_ns(&s->timer, QEMU_CLOCK_VIRTUAL,
                  imx_lpuart_fifo_timer_int, s);

    qemu_chr_fe_set_handlers(&s->chr, imx_lpuart_can_receive,
                             imx_lpuart_receive, imx_lpuart_event,
                             NULL, s, NULL, true);
}

static void imx_lpuart_init(Object *obj)
{
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);
    IMXLpuartState *s = IMX_LPUART(obj);

    memory_region_init_io(&s->iomem, obj, &imx_lpuart_ops, s,
                          TYPE_IMX_LPUART, 0x10000);

    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
}

static const Property imx_lpuart_properties[] = {
    DEFINE_PROP_CHR("chardev", IMXLpuartState, chr),
};

static void imx_lpuart_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = imx_lpuart_realize;
    dc->vmsd = &vmstate_imx_lpuart;
    rc->phases.hold = imx_lpuart_reset_hold;
    set_bit(DEVICE_CATEGORY_INPUT, dc->categories);
    dc->desc = "i.MX series LPUART";
    device_class_set_props(dc, imx_lpuart_properties);
}

static const TypeInfo imx_lpuart_info = {
    .name           = TYPE_IMX_LPUART,
    .parent         = TYPE_SYS_BUS_DEVICE,
    .instance_size  = sizeof(IMXLpuartState),
    .instance_init  = imx_lpuart_init,
    .class_init     = imx_lpuart_class_init,
};

static void imx_lpuart_register_types(void)
{
    type_register_static(&imx_lpuart_info);
}

type_init(imx_lpuart_register_types)
