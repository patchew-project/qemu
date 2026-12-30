/*
 * ASPEED INTC Controller
 *
 * Copyright (C) 2024 ASPEED Technology Inc.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/intc/aspeed_intc.h"
#include "hw/core/irq.h"
#include "qemu/log.h"
#include "trace.h"
#include "hw/core/registerfields.h"
#include "qapi/error.h"

/*
 * INTC Registers
 */
REG32(PSP_SWINT_STATUS,         0x014)
REG32(SSP_SWINT_STATUS,         0x024)
REG32(TSP_SWINT_STATUS,         0x034)
REG32(INTC_ROUTE_SEL0_0,        0x200)
REG32(INTC_ROUTE_SEL0_1,        0x204)
REG32(INTC_ROUTE_SEL0_2,        0x208)
REG32(INTC_ROUTE_SEL0_3,        0x20C)
REG32(INTC_ROUTE_SEL1_0,        0x300)
REG32(INTC_ROUTE_SEL1_1,        0x304)
REG32(INTC_ROUTE_SEL1_2,        0x308)
REG32(INTC_ROUTE_SEL1_3,        0x30C)
REG32(INTC_ROUTE_SEL2_0,        0x400)
REG32(INTC_ROUTE_SEL2_1,        0x404)
REG32(INTC_ROUTE_SEL2_2,        0x408)
REG32(INTC_ROUTE_SEL2_3,        0x40C)
REG32(GICINT192_201_EN,         0x1B00)
REG32(GICINT192_201_STATUS,     0x1B04)
REG32(SSPINT160_169_EN,         0x2B00)
REG32(SSPINT160_169_STATUS,     0x2B04)
REG32(TSPINT160_169_EN,         0x3B00)
REG32(TSPINT160_169_STATUS,     0x3B04)

/*
 * INTCIO Registers
 */
REG32(INTCIO_RESET_STATUS,  0x014)
REG32(INTCIO_ROUTE_SEL0_0,  0x080)
REG32(INTCIO_ROUTE_SEL0_1,  0x084)
REG32(INTCIO_ROUTE_SEL0_2,  0x088)
REG32(INTCIO_ROUTE_SEL0_3,  0x08C)
REG32(INTCIO_ROUTE_SEL0_4,  0x090)
REG32(INTCIO_ROUTE_SEL0_5,  0x094)
REG32(INTCIO_ROUTE_SEL1_0,  0x0A0)
REG32(INTCIO_ROUTE_SEL1_1,  0x0A4)
REG32(INTCIO_ROUTE_SEL1_2,  0x0A8)
REG32(INTCIO_ROUTE_SEL1_3,  0x0AC)
REG32(INTCIO_ROUTE_SEL1_4,  0x0B0)
REG32(INTCIO_ROUTE_SEL1_5,  0x0B4)
REG32(INTCIO_ROUTE_SEL2_0,  0x0C0)
REG32(INTCIO_ROUTE_SEL2_1,  0x0C4)
REG32(INTCIO_ROUTE_SEL2_2,  0x0C8)
REG32(INTCIO_ROUTE_SEL2_3,  0x0CC)
REG32(INTCIO_ROUTE_SEL2_4,  0x0D0)
REG32(INTCIO_ROUTE_SEL2_5,  0x0D4)
REG32(GICINT192_EN,         0x100)
REG32(GICINT192_STATUS,     0x104)
REG32(GICINT193_EN,         0x110)
REG32(GICINT193_STATUS,     0x114)
REG32(GICINT194_EN,         0x120)
REG32(GICINT194_STATUS,     0x124)
REG32(GICINT195_EN,         0x130)
REG32(GICINT195_STATUS,     0x134)
REG32(GICINT196_EN,         0x140)
REG32(GICINT196_STATUS,     0x144)
REG32(GICINT197_EN,         0x150)
REG32(GICINT197_STATUS,     0x154)
REG32(SSPINT160_EN,         0x180)
REG32(SSPINT160_STATUS,     0x184)
REG32(SSPINT161_EN,         0x190)
REG32(SSPINT161_STATUS,     0x194)
REG32(SSPINT162_EN,         0x1A0)
REG32(SSPINT162_STATUS,     0x1A4)
REG32(SSPINT163_EN,         0x1B0)
REG32(SSPINT163_STATUS,     0x1B4)
REG32(SSPINT164_EN,         0x1C0)
REG32(SSPINT164_STATUS,     0x1C4)
REG32(SSPINT165_EN,         0x1D0)
REG32(SSPINT165_STATUS,     0x1D4)
REG32(TSPINT160_EN,         0x200)
REG32(TSPINT160_STATUS,     0x204)
REG32(TSPINT161_EN,         0x210)
REG32(TSPINT161_STATUS,     0x214)
REG32(TSPINT162_EN,         0x220)
REG32(TSPINT162_STATUS,     0x224)
REG32(TSPINT163_EN,         0x230)
REG32(TSPINT163_STATUS,     0x234)
REG32(TSPINT164_EN,         0x240)
REG32(TSPINT164_STATUS,     0x244)
REG32(TSPINT165_EN,         0x250)
REG32(TSPINT165_STATUS,     0x254)

static const char * const aspeed_intc_inpin_group_names[] = {
    [ASPEED_INTC_ROUTE_PSP] = "psp-group-in",
    [ASPEED_INTC_ROUTE_SSP] = "ssp-group-in",
    [ASPEED_INTC_ROUTE_TSP] = "tsp-group-in",
};
QEMU_BUILD_BUG_ON(ARRAY_SIZE(aspeed_intc_inpin_group_names) !=
                  ASPEED_INTC_ROUTE_NUM);

static const char * const aspeed_intc_outpin_group_names[] = {
    [ASPEED_INTC_ROUTE_PSP] = "psp-group-out",
    [ASPEED_INTC_ROUTE_SSP] = "ssp-group-out",
    [ASPEED_INTC_ROUTE_TSP] = "tsp-group-out",
};
QEMU_BUILD_BUG_ON(ARRAY_SIZE(aspeed_intc_outpin_group_names) !=
                  ASPEED_INTC_ROUTE_NUM);

static const char * const aspeed_intc_outpin_names[] = {
    [ASPEED_INTC_ROUTE_PSP] = "psp-int-out",
    [ASPEED_INTC_ROUTE_SSP] = "ssp-int-out",
    [ASPEED_INTC_ROUTE_TSP] = "tsp-int-out",
};
QEMU_BUILD_BUG_ON(ARRAY_SIZE(aspeed_intc_outpin_names) !=
                  ASPEED_INTC_ROUTE_NUM);

static const AspeedINTCIRQ *aspeed_intc_get_irq(AspeedINTCClass *aic,
                                                uint32_t reg)
{
    int i;

    for (i = 0; i < aic->irq_table_count; i++) {
        if (aic->irq_table[i].enable_reg == reg ||
            aic->irq_table[i].status_reg == reg) {
            return &aic->irq_table[i];
        }
    }

    /*
     * Invalid reg.
     */
    g_assert_not_reached();
}

static const AspeedINTCIRQ *aspeed_intc_get_irq_by_route(AspeedINTCClass *aic,
                                                         int inpin_group_idx,
                                                         int route)
{
    int i;

    for (i = 0; i < aic->irq_table_count; i++) {
        if (aic->irq_table[i].inpin_group_idx == inpin_group_idx &&
            aic->irq_table[i].route == route) {
            return &aic->irq_table[i];
        }
    }

    g_assert_not_reached();
}

static int aspeed_intc_get_route(AspeedINTCState *s, int inpin_group_idx,
                                 int line_idx)
{
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    uint32_t sel0;
    uint32_t sel1;
    uint32_t sel2;
    uint32_t sel;

    /* The route of this group is fixed in irq_table */
    if (!aic->has_group_route_regs) {
        return aic->irq_table[inpin_group_idx].route;
    }

    /*
     * The route (sel) has 3 bits, one bit in each register. For example,
     * UART0 (INT263) is line 7 of group 4:
     *
     *   sel0: bit 7 of INTCIO_ROUTE_SEL0_4
     *   sel1: bit 7 of INTCIO_ROUTE_SEL1_4
     *   sel2: bit 7 of INTCIO_ROUTE_SEL2_4
     */
    sel0 = extract32(s->regs[R_INTCIO_ROUTE_SEL0_0 + inpin_group_idx],
                     line_idx, 1);
    sel1 = extract32(s->regs[R_INTCIO_ROUTE_SEL1_0 + inpin_group_idx],
                     line_idx, 1);
    sel2 = extract32(s->regs[R_INTCIO_ROUTE_SEL2_0 + inpin_group_idx],
                     line_idx, 1);
    sel = sel2 << 2 | sel1 << 1 | sel0;

    switch (sel) {
    case 0:
        return ASPEED_INTC_ROUTE_PSP;
    case 2:
        return ASPEED_INTC_ROUTE_SSP;
    case 3:
        return ASPEED_INTC_ROUTE_TSP;
    default:
        /*
         * Not supported:
         * 1: no enable and status registers
         * 4, 5: PSP with a different privilege
         */
        return -1;
    }
}

static uint32_t aspeed_intc_get_levels(AspeedINTCState *s,
                                       const AspeedINTCIRQ *intc_irq)
{
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    int inpin_group_idx = intc_irq->inpin_group_idx;
    int route = intc_irq->route;
    uint32_t levels = 0;
    int i;

    for (i = 0; i < aic->num_lines; i++) {
        if (aspeed_intc_get_route(s, inpin_group_idx, i) == route) {
            levels |= s->inpin_groups[inpin_group_idx].levels & BIT(i);
        }
    }

    return levels;
}

static void aspeed_intc_drop_stale_pending(AspeedINTCState *s,
                                           const AspeedINTCIRQ *intc_irq)
{
    int inpin_group_idx = intc_irq->inpin_group_idx;
    int route = intc_irq->route;

    s->pending[route][inpin_group_idx] &= aspeed_intc_get_levels(s, intc_irq) &
                                          s->enable[route][inpin_group_idx];
}

/*
 * Update the state of an interrupt controller pin by setting
 * the specified output pin to the given level.
 * The input pin group index should be between 0 and the number of input pin
 * groups.
 * The output pin index should be between 0 and the number of output pins.
 */
static void aspeed_intc_update(AspeedINTCState *s, int route,
                               int inpin_group_idx, int outpin_group_idx,
                               int level)
{
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    const char *name = object_get_typename(OBJECT(s));

    assert((outpin_group_idx < aic->num_outpin_groups) &&
           (inpin_group_idx < aic->num_inpin_groups));

    trace_aspeed_intc_update_irq(name, inpin_group_idx, outpin_group_idx,
                                 level);
    qemu_set_irq(s->outpin_groups[route][outpin_group_idx], level);
}

static void aspeed_intc_set_irq_handler(AspeedINTCState *s,
                                        const AspeedINTCIRQ *intc_irq,
                                        uint32_t select)
{
    const char *name = object_get_typename(OBJECT(s));
    uint32_t status_reg;
    int outpin_group_idx;
    int inpin_group_idx;
    int route;

    status_reg = intc_irq->status_reg;
    outpin_group_idx = intc_irq->outpin_group_idx;
    inpin_group_idx = intc_irq->inpin_group_idx;
    route = intc_irq->route;

    if ((s->mask[route][inpin_group_idx] & select) ||
        (s->regs[status_reg] & select)) {
        /*
         * a. mask is not 0 means in ISR mode
         * sources interrupt routine are executing.
         * b. status register value is not 0 means previous
         * source interrupt does not be executed, yet.
         *
         * save source interrupt to pending variable.
         */
        s->pending[route][inpin_group_idx] |= select;
        trace_aspeed_intc_pending_irq(name, inpin_group_idx,
                                      s->pending[route][inpin_group_idx]);
    } else {
        /*
         * notify firmware which source interrupt are coming
         * by setting status register
         */
        s->regs[status_reg] = select;
        trace_aspeed_intc_trigger_irq(name, inpin_group_idx, outpin_group_idx,
                                      s->regs[status_reg]);
        aspeed_intc_update(s, route, inpin_group_idx, outpin_group_idx, 1);
    }
}

static void aspeed_intc_set_irq_handler_multi_outpins(AspeedINTCState *s,
                                 const AspeedINTCIRQ *intc_irq, uint32_t select)
{
    const char *name = object_get_typename(OBJECT(s));
    uint32_t status_reg;
    int num_outpin_groups;
    int outpin_group_idx;
    int inpin_group_idx;
    int route;
    int i;

    num_outpin_groups = intc_irq->num_outpin_groups;
    status_reg = intc_irq->status_reg;
    outpin_group_idx = intc_irq->outpin_group_idx;
    inpin_group_idx = intc_irq->inpin_group_idx;
    route = intc_irq->route;

    for (i = 0; i < num_outpin_groups; i++) {
        if (select & BIT(i)) {
            if (s->mask[route][inpin_group_idx] & BIT(i) ||
                s->regs[status_reg] & BIT(i)) {
                /*
                 * a. mask bit is not 0 means in ISR mode sources interrupt
                 * routine are executing.
                 * b. status bit is not 0 means previous source interrupt
                 * does not be executed, yet.
                 *
                 * save source interrupt to pending bit.
                 */
                 s->pending[route][inpin_group_idx] |= BIT(i);
                 trace_aspeed_intc_pending_irq(name, inpin_group_idx,
                     s->pending[route][inpin_group_idx]);
            } else {
                /*
                 * notify firmware which source interrupt are coming
                 * by setting status bit
                 */
                s->regs[status_reg] |= BIT(i);
                trace_aspeed_intc_trigger_irq(name, inpin_group_idx,
                                              outpin_group_idx + i,
                                              s->regs[status_reg]);
                aspeed_intc_update(s, route, inpin_group_idx,
                                   outpin_group_idx + i, 1);
            }
        }
    }
}

/*
 * Each interrupt has its own input pin. The input pins of one group use the
 * same enable and status registers, and each pin is one bit of them.
 */
static void aspeed_intc_set_irq(void *opaque, int irq, int level)
{
    AspeedINTCInpinGroup *inpin_group = opaque;
    AspeedINTCState *s = inpin_group->intc;
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    const char *name = object_get_typename(OBJECT(s));
    int inpin_group_idx = inpin_group->inpin_group_idx;
    int line_idx = irq % aic->num_lines;
    const AspeedINTCIRQ *intc_irq;
    uint32_t select;
    int route;

    trace_aspeed_intc_set_irq(name, inpin_group_idx, level);
    if (level) {
        inpin_group->levels |= BIT(line_idx);
    } else {
        inpin_group->levels &= ~BIT(line_idx);
    }

    route = aspeed_intc_get_route(s, inpin_group_idx, line_idx);
    trace_aspeed_intc_route_irq(name, inpin_group_idx, line_idx, route);
    if (route < 0) {
        return;
    }

    intc_irq = aspeed_intc_get_irq_by_route(aic, inpin_group_idx, route);
    aspeed_intc_drop_stale_pending(s, intc_irq);

    select = aspeed_intc_get_levels(s, intc_irq) &
             s->enable[route][inpin_group_idx];
    if (!select) {
        return;
    }

    trace_aspeed_intc_select(name, select);
    if (intc_irq->num_outpin_groups > 1) {
        aspeed_intc_set_irq_handler_multi_outpins(s, intc_irq, select);
    } else {
        aspeed_intc_set_irq_handler(s, intc_irq, select);
    }
}

/*
 * INT0 to INT127 are not in a group, so they have no enable and status
 * registers. Each one goes to the same pin number of the selected processor.
 */
static void aspeed_intc_set_irq_no_group(void *opaque, int irq, int level)
{
    AspeedINTCState *s = ASPEED_INTC(opaque);
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    const char *name = object_get_typename(OBJECT(s));
    int sel_idx = irq / aic->num_lines;
    int bit = irq % aic->num_lines;
    uint32_t sel0;
    uint32_t sel1;
    uint32_t sel2;
    uint32_t sel;
    int i;

    if (level) {
        s->inpin_levels[sel_idx] |= BIT(bit);
    } else {
        s->inpin_levels[sel_idx] &= ~BIT(bit);
    }

    /*
     * The route (sel) has 3 bits, one bit in each register. For example,
     * INT40 is bit 8 of register 1:
     *
     *   sel0: bit 8 of INTC_ROUTE_SEL0_1
     *   sel1: bit 8 of INTC_ROUTE_SEL1_1
     *   sel2: bit 8 of INTC_ROUTE_SEL2_1
     */
    sel0 = extract32(s->regs[R_INTC_ROUTE_SEL0_0 + sel_idx], bit, 1);
    sel1 = extract32(s->regs[R_INTC_ROUTE_SEL1_0 + sel_idx], bit, 1);
    sel2 = extract32(s->regs[R_INTC_ROUTE_SEL2_0 + sel_idx], bit, 1);
    sel = sel2 << 2 | sel1 << 1 | sel0;
    trace_aspeed_intc_set_irq_no_group(name, irq, level, sel);

    /* Only the selected processor gets the interrupt, clear the others */
    for (i = 0; i < aic->num_routes; i++) {
        if (i == sel) {
            qemu_set_irq(s->output_pins[i][irq], level);
        } else {
            qemu_set_irq(s->output_pins[i][irq], 0);
        }
    }
}

static void aspeed_intc_enable_handler(AspeedINTCState *s, hwaddr offset,
                                       uint64_t data)
{
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    const char *name = object_get_typename(OBJECT(s));
    const AspeedINTCIRQ *intc_irq;
    uint32_t reg = offset >> 2;
    uint32_t old_enable;
    uint32_t change;
    int inpin_group_idx;
    int route;

    intc_irq = aspeed_intc_get_irq(aic, reg);
    inpin_group_idx = intc_irq->inpin_group_idx;
    route = intc_irq->route;

    assert(inpin_group_idx < aic->num_inpin_groups);

    /*
     * The enable registers are used to enable source interrupts.
     * They also handle masking and unmasking of source interrupts
     * during the execution of the source ISR.
     */

    /* disable all source interrupt */
    if (!data && !s->enable[route][inpin_group_idx]) {
        s->regs[reg] = data;
        return;
    }

    old_enable = s->enable[route][inpin_group_idx];
    s->enable[route][inpin_group_idx] |= data;

    /* enable new source interrupt */
    if (old_enable != s->enable[route][inpin_group_idx]) {
        trace_aspeed_intc_enable(name, s->enable[route][inpin_group_idx]);
        s->regs[reg] = data;
        return;
    }

    /* mask and unmask source interrupt */
    change = s->regs[reg] ^ data;
    if (change & data) {
        s->mask[route][inpin_group_idx] &= ~change;
        trace_aspeed_intc_unmask(name, change, s->mask[route][inpin_group_idx]);
    } else {
        s->mask[route][inpin_group_idx] |= change;
        trace_aspeed_intc_mask(name, change, s->mask[route][inpin_group_idx]);
    }

    s->regs[reg] = data;
}

static void aspeed_intc_status_handler(AspeedINTCState *s, hwaddr offset,
                                       uint64_t data)
{
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    const char *name = object_get_typename(OBJECT(s));
    const AspeedINTCIRQ *intc_irq;
    uint32_t reg = offset >> 2;
    int outpin_group_idx;
    int inpin_group_idx;
    int route;

    if (!data) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Invalid data 0\n", __func__);
        return;
    }

    intc_irq = aspeed_intc_get_irq(aic, reg);
    outpin_group_idx = intc_irq->outpin_group_idx;
    inpin_group_idx = intc_irq->inpin_group_idx;
    route = intc_irq->route;

    assert(inpin_group_idx < aic->num_inpin_groups);

    /* clear status */
    s->regs[reg] &= ~data;

    /*
     * These status registers are used for notify sources ISR are executed.
     * If one source ISR is executed, it will clear one bit.
     * If it clear all bits, it means to initialize this register status
     * rather than sources ISR are executed.
     */
    if (data == 0xffffffff) {
        return;
    }

    /* All source ISR execution are done */
    if (!s->regs[reg]) {
        trace_aspeed_intc_all_isr_done(name, inpin_group_idx);
        aspeed_intc_drop_stale_pending(s, intc_irq);
        if (s->pending[route][inpin_group_idx]) {
            /*
             * handle pending source interrupt
             * notify firmware which source interrupt are pending
             * by setting status register
             */
            s->regs[reg] = s->pending[route][inpin_group_idx];
            s->pending[route][inpin_group_idx] = 0;
            trace_aspeed_intc_trigger_irq(name, inpin_group_idx,
                                          outpin_group_idx, s->regs[reg]);
            aspeed_intc_update(s, route, inpin_group_idx, outpin_group_idx, 1);
        } else {
            /* clear irq */
            trace_aspeed_intc_clear_irq(name, inpin_group_idx,
                                        outpin_group_idx, 0);
            aspeed_intc_update(s, route, inpin_group_idx, outpin_group_idx, 0);
        }
    }
}

static void aspeed_intc_status_handler_multi_outpins(AspeedINTCState *s,
                                                hwaddr offset, uint64_t data)
{
    const char *name = object_get_typename(OBJECT(s));
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    const AspeedINTCIRQ *intc_irq;
    uint32_t reg = offset >> 2;
    int num_outpin_groups;
    int outpin_group_idx;
    int inpin_group_idx;
    int route;
    int i;

    if (!data) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Invalid data 0\n", __func__);
        return;
    }

    intc_irq = aspeed_intc_get_irq(aic, reg);
    num_outpin_groups = intc_irq->num_outpin_groups;
    outpin_group_idx = intc_irq->outpin_group_idx;
    inpin_group_idx = intc_irq->inpin_group_idx;
    route = intc_irq->route;
    assert(inpin_group_idx < aic->num_inpin_groups);

    /* clear status */
    s->regs[reg] &= ~data;

    /*
     * The status registers are used for notify sources ISR are executed.
     * If one source ISR is executed, it will clear one bit.
     * If it clear all bits, it means to initialize this register status
     * rather than sources ISR are executed.
     */
    if (data == 0xffffffff) {
        return;
    }

    for (i = 0; i < num_outpin_groups; i++) {
        /* All source ISR executions are done from a specific bit */
        if (data & BIT(i)) {
            trace_aspeed_intc_all_isr_done_bit(name, inpin_group_idx, i);
            aspeed_intc_drop_stale_pending(s, intc_irq);
            if (s->pending[route][inpin_group_idx] & BIT(i)) {
                /*
                 * Handle pending source interrupt.
                 * Notify firmware which source interrupt is pending
                 * by setting the status bit.
                 */
                s->regs[reg] |= BIT(i);
                s->pending[route][inpin_group_idx] &= ~BIT(i);
                trace_aspeed_intc_trigger_irq(name, inpin_group_idx,
                                              outpin_group_idx + i,
                                              s->regs[reg]);
                aspeed_intc_update(s, route, inpin_group_idx,
                                   outpin_group_idx + i, 1);
            } else {
                /* clear irq for the specific bit */
                trace_aspeed_intc_clear_irq(name, inpin_group_idx,
                                            outpin_group_idx + i, 0);
                aspeed_intc_update(s, route, inpin_group_idx,
                                   outpin_group_idx + i, 0);
            }
        }
    }
}

static void aspeed_intc_route_handler_no_group(AspeedINTCState *s, int sel_idx)
{
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    int irq = sel_idx * aic->num_lines;
    int i;

    for (i = 0; i < aic->num_lines; i++) {
        if (s->inpin_levels[sel_idx] & BIT(i)) {
            aspeed_intc_set_irq_no_group(s, irq + i, 1);
        }
    }
}

static void aspeed_intc_route_handler(AspeedINTCState *s,
                                      AspeedINTCInpinGroup *inpin_group)
{
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    int i;

    for (i = 0; i < aic->num_lines; i++) {
        if (inpin_group->levels & BIT(i)) {
            aspeed_intc_set_irq(inpin_group, i, 1);
        }
    }
}

static uint64_t aspeed_intc_read(void *opaque, hwaddr offset, unsigned int size)
{
    AspeedINTCState *s = ASPEED_INTC(opaque);
    const char *name = object_get_typename(OBJECT(s));
    uint32_t reg = offset >> 2;
    uint32_t value = 0;

    value = s->regs[reg];
    trace_aspeed_intc_read(name, offset, size, value);

    return value;
}

static void aspeed_intc_write(void *opaque, hwaddr offset, uint64_t data,
                                        unsigned size)
{
    AspeedINTCState *s = ASPEED_INTC(opaque);
    const char *name = object_get_typename(OBJECT(s));
    uint32_t reg = offset >> 2;

    trace_aspeed_intc_write(name, offset, size, data);

    switch (reg) {
    case R_PSP_SWINT_STATUS:
    case R_SSP_SWINT_STATUS:
    case R_TSP_SWINT_STATUS:
        s->regs[reg] &= ~data;
        break;
    case R_INTC_ROUTE_SEL0_0:
    case R_INTC_ROUTE_SEL1_0:
    case R_INTC_ROUTE_SEL2_0:
        s->regs[reg] = data;
        aspeed_intc_route_handler_no_group(s, 0);
        break;
    case R_INTC_ROUTE_SEL0_1:
    case R_INTC_ROUTE_SEL1_1:
    case R_INTC_ROUTE_SEL2_1:
        s->regs[reg] = data;
        aspeed_intc_route_handler_no_group(s, 1);
        break;
    case R_INTC_ROUTE_SEL0_2:
    case R_INTC_ROUTE_SEL1_2:
    case R_INTC_ROUTE_SEL2_2:
        s->regs[reg] = data;
        aspeed_intc_route_handler_no_group(s, 2);
        break;
    case R_INTC_ROUTE_SEL0_3:
    case R_INTC_ROUTE_SEL1_3:
    case R_INTC_ROUTE_SEL2_3:
        s->regs[reg] = data;
        aspeed_intc_route_handler_no_group(s, 3);
        break;
    case R_GICINT192_201_EN:
    case R_SSPINT160_169_EN:
    case R_TSPINT160_169_EN:
        aspeed_intc_enable_handler(s, offset, data);
        break;
    case R_GICINT192_201_STATUS:
    case R_SSPINT160_169_STATUS:
    case R_TSPINT160_169_STATUS:
        aspeed_intc_status_handler_multi_outpins(s, offset, data);
        break;
    default:
        s->regs[reg] = data;
        break;
    }
}

static void aspeed_ssp_intc_write(void *opaque, hwaddr offset, uint64_t data,
                                        unsigned size)
{
    AspeedINTCState *s = ASPEED_INTC(opaque);
    const char *name = object_get_typename(OBJECT(s));
    uint32_t reg = offset >> 2;

    trace_aspeed_intc_write(name, offset, size, data);

    switch (reg) {
    case R_SSPINT160_169_EN:
        aspeed_intc_enable_handler(s, offset, data);
        break;
    case R_SSPINT160_169_STATUS:
        aspeed_intc_status_handler_multi_outpins(s, offset, data);
        break;
    default:
        s->regs[reg] = data;
        break;
    }
}

static void aspeed_tsp_intc_write(void *opaque, hwaddr offset, uint64_t data,
                                        unsigned size)
{
    AspeedINTCState *s = ASPEED_INTC(opaque);
    const char *name = object_get_typename(OBJECT(s));
    uint32_t reg = offset >> 2;

    trace_aspeed_intc_write(name, offset, size, data);

    switch (reg) {
    case R_TSPINT160_169_EN:
        aspeed_intc_enable_handler(s, offset, data);
        break;
    case R_TSPINT160_169_STATUS:
        aspeed_intc_status_handler_multi_outpins(s, offset, data);
        break;
    default:
        s->regs[reg] = data;
        break;
    }
}

static uint64_t aspeed_intcio_read(void *opaque, hwaddr offset,
                                   unsigned int size)
{
    AspeedINTCState *s = ASPEED_INTC(opaque);
    const char *name = object_get_typename(OBJECT(s));
    uint32_t reg = offset >> 2;
    uint32_t value = 0;

    value = s->regs[reg];
    trace_aspeed_intc_read(name, offset, size, value);

    return value;
}

static void aspeed_intcio_write(void *opaque, hwaddr offset, uint64_t data,
                                unsigned size)
{
    AspeedINTCState *s = ASPEED_INTC(opaque);
    const char *name = object_get_typename(OBJECT(s));
    uint32_t reg = offset >> 2;

    trace_aspeed_intc_write(name, offset, size, data);

    switch (reg) {
    case R_INTCIO_RESET_STATUS:
        s->regs[reg] &= ~data;
        break;
    case R_INTCIO_ROUTE_SEL0_0:
    case R_INTCIO_ROUTE_SEL1_0:
    case R_INTCIO_ROUTE_SEL2_0:
        s->regs[reg] = data;
        aspeed_intc_route_handler(s, &s->inpin_groups[0]);
        break;
    case R_INTCIO_ROUTE_SEL0_1:
    case R_INTCIO_ROUTE_SEL1_1:
    case R_INTCIO_ROUTE_SEL2_1:
        s->regs[reg] = data;
        aspeed_intc_route_handler(s, &s->inpin_groups[1]);
        break;
    case R_INTCIO_ROUTE_SEL0_2:
    case R_INTCIO_ROUTE_SEL1_2:
    case R_INTCIO_ROUTE_SEL2_2:
        s->regs[reg] = data;
        aspeed_intc_route_handler(s, &s->inpin_groups[2]);
        break;
    case R_INTCIO_ROUTE_SEL0_3:
    case R_INTCIO_ROUTE_SEL1_3:
    case R_INTCIO_ROUTE_SEL2_3:
        s->regs[reg] = data;
        aspeed_intc_route_handler(s, &s->inpin_groups[3]);
        break;
    case R_INTCIO_ROUTE_SEL0_4:
    case R_INTCIO_ROUTE_SEL1_4:
    case R_INTCIO_ROUTE_SEL2_4:
        s->regs[reg] = data;
        aspeed_intc_route_handler(s, &s->inpin_groups[4]);
        break;
    case R_INTCIO_ROUTE_SEL0_5:
    case R_INTCIO_ROUTE_SEL1_5:
    case R_INTCIO_ROUTE_SEL2_5:
        s->regs[reg] = data;
        aspeed_intc_route_handler(s, &s->inpin_groups[5]);
        break;
    case R_GICINT192_EN:
    case R_GICINT193_EN:
    case R_GICINT194_EN:
    case R_GICINT195_EN:
    case R_GICINT196_EN:
    case R_GICINT197_EN:
    case R_SSPINT160_EN:
    case R_SSPINT161_EN:
    case R_SSPINT162_EN:
    case R_SSPINT163_EN:
    case R_SSPINT164_EN:
    case R_SSPINT165_EN:
    case R_TSPINT160_EN:
    case R_TSPINT161_EN:
    case R_TSPINT162_EN:
    case R_TSPINT163_EN:
    case R_TSPINT164_EN:
    case R_TSPINT165_EN:
        aspeed_intc_enable_handler(s, offset, data);
        break;
    case R_GICINT192_STATUS:
    case R_GICINT193_STATUS:
    case R_GICINT194_STATUS:
    case R_GICINT195_STATUS:
    case R_GICINT196_STATUS:
    case R_GICINT197_STATUS:
    case R_SSPINT160_STATUS:
    case R_SSPINT161_STATUS:
    case R_SSPINT162_STATUS:
    case R_SSPINT163_STATUS:
    case R_SSPINT164_STATUS:
    case R_SSPINT165_STATUS:
    case R_TSPINT160_STATUS:
    case R_TSPINT161_STATUS:
    case R_TSPINT162_STATUS:
    case R_TSPINT163_STATUS:
    case R_TSPINT164_STATUS:
    case R_TSPINT165_STATUS:
        aspeed_intc_status_handler(s, offset, data);
        break;
    default:
        s->regs[reg] = data;
        break;
    }
}

static void aspeed_ssp_intcio_write(void *opaque, hwaddr offset, uint64_t data,
                                unsigned size)
{
    AspeedINTCState *s = ASPEED_INTC(opaque);
    const char *name = object_get_typename(OBJECT(s));
    uint32_t reg = offset >> 2;

    trace_aspeed_intc_write(name, offset, size, data);

    switch (reg) {
    case R_SSPINT160_EN:
    case R_SSPINT161_EN:
    case R_SSPINT162_EN:
    case R_SSPINT163_EN:
    case R_SSPINT164_EN:
    case R_SSPINT165_EN:
        aspeed_intc_enable_handler(s, offset, data);
        break;
    case R_SSPINT160_STATUS:
    case R_SSPINT161_STATUS:
    case R_SSPINT162_STATUS:
    case R_SSPINT163_STATUS:
    case R_SSPINT164_STATUS:
    case R_SSPINT165_STATUS:
        aspeed_intc_status_handler(s, offset, data);
        break;
    default:
        s->regs[reg] = data;
        break;
    }
}

static void aspeed_tsp_intcio_write(void *opaque, hwaddr offset, uint64_t data,
                                unsigned size)
{
    AspeedINTCState *s = ASPEED_INTC(opaque);
    const char *name = object_get_typename(OBJECT(s));
    uint32_t reg = offset >> 2;

    trace_aspeed_intc_write(name, offset, size, data);

    switch (reg) {
    case R_TSPINT160_EN:
    case R_TSPINT161_EN:
    case R_TSPINT162_EN:
    case R_TSPINT163_EN:
    case R_TSPINT164_EN:
    case R_TSPINT165_EN:
        aspeed_intc_enable_handler(s, offset, data);
        break;
    case R_TSPINT160_STATUS:
    case R_TSPINT161_STATUS:
    case R_TSPINT162_STATUS:
    case R_TSPINT163_STATUS:
    case R_TSPINT164_STATUS:
    case R_TSPINT165_STATUS:
        aspeed_intc_status_handler(s, offset, data);
        break;
    default:
        s->regs[reg] = data;
        break;
    }
}

static const MemoryRegionOps aspeed_intc_ops = {
    .read = aspeed_intc_read,
    .write = aspeed_intc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    }
};

static const MemoryRegionOps aspeed_intcio_ops = {
    .read = aspeed_intcio_read,
    .write = aspeed_intcio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    }
};

static const MemoryRegionOps aspeed_ssp_intc_ops = {
    .read = aspeed_intc_read,
    .write = aspeed_ssp_intc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    }
};

static const MemoryRegionOps aspeed_ssp_intcio_ops = {
    .read = aspeed_intcio_read,
    .write = aspeed_ssp_intcio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    }
};

static const MemoryRegionOps aspeed_tsp_intc_ops = {
    .read = aspeed_intc_read,
    .write = aspeed_tsp_intc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    }
};

static const MemoryRegionOps aspeed_tsp_intcio_ops = {
    .read = aspeed_intcio_read,
    .write = aspeed_tsp_intcio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl.min_access_size = 4,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    }
};

static void aspeed_intc_reset_hold(Object *obj, ResetType type)
{
    AspeedINTCState *s = ASPEED_INTC(obj);
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);

    memset(s->regs, 0, aic->nr_regs << 2);
    memset(s->enable, 0, sizeof(s->enable));
    memset(s->mask, 0, sizeof(s->mask));
    memset(s->pending, 0, sizeof(s->pending));
}

static void aspeed_intc_realize(DeviceState *dev, Error **errp)
{
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);
    AspeedINTCState *s = ASPEED_INTC(dev);
    AspeedINTCClass *aic = ASPEED_INTC_GET_CLASS(s);
    const char *name = NULL;
    int i;

    s->regs = g_new(uint32_t, aic->nr_regs);
    memory_region_init_io(&s->iomem, OBJECT(s), aic->reg_ops, s,
                          TYPE_ASPEED_INTC ".regs", aic->nr_regs << 2);
    sysbus_init_mmio(sbd, &s->iomem);

    /* Input pins of the interrupts that are not in a group */
    if (aic->num_inpins) {
        qdev_init_gpio_in_named(dev, aspeed_intc_set_irq_no_group,
                                aic->inpin_name, aic->num_inpins);
    }

    /* Input pins of the groups, each group has num_lines input pins */
    for (i = 0; i < aic->num_inpin_groups; i++) {
        s->inpin_groups[i].intc = s;
        s->inpin_groups[i].inpin_group_idx = i;

        if (aic->inpin_group_names) {
            name = aic->inpin_group_names[aic->irq_table[i].route];
        }
        qdev_init_gpio_in_named_with_opaque(dev, aspeed_intc_set_irq,
                                            &s->inpin_groups[i], name,
                                            aic->num_lines);
    }

    /* Output pins of each processor */
    for (i = 0; i < aic->num_routes; i++) {
        /* The interrupts that are not in a group */
        if (aic->num_outpins) {
            qdev_init_gpio_out_named(dev, s->output_pins[i],
                                     aic->outpin_names[i], aic->num_outpins);
        }

        /* The groups */
        qdev_init_gpio_out_named(dev, s->outpin_groups[i],
                                 aic->outpin_group_names[i],
                                 aic->num_outpin_groups);
    }
}

static void aspeed_intc_unrealize(DeviceState *dev)
{
    AspeedINTCState *s = ASPEED_INTC(dev);

    g_free(s->regs);
    s->regs = NULL;
}

static void aspeed_intc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    AspeedINTCClass *aic = ASPEED_INTC_CLASS(klass);

    dc->desc = "ASPEED INTC Controller";
    dc->realize = aspeed_intc_realize;
    dc->unrealize = aspeed_intc_unrealize;
    rc->phases.hold = aspeed_intc_reset_hold;
    dc->vmsd = NULL;

    aic->reg_ops = &aspeed_intc_ops;
    aic->outpin_group_names = aspeed_intc_outpin_group_names;
    aic->num_routes = ARRAY_SIZE(aspeed_intc_outpin_group_names);
}

static AspeedINTCIRQ aspeed_2700_intc_irqs[ASPEED_INTC_MAX_INPIN_GROUPS] = {
    {0, 0, 10, R_GICINT192_201_EN, R_GICINT192_201_STATUS,
     ASPEED_INTC_ROUTE_PSP},
    {1, 0, 10, R_SSPINT160_169_EN, R_SSPINT160_169_STATUS,
     ASPEED_INTC_ROUTE_SSP},
    {2, 0, 10, R_TSPINT160_169_EN, R_TSPINT160_169_STATUS,
     ASPEED_INTC_ROUTE_TSP},
};

static void aspeed_2700_intc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    AspeedINTCClass *aic = ASPEED_INTC_CLASS(klass);

    dc->desc = "ASPEED 2700 INTC Controller";
    aic->num_lines = 32;
    aic->num_inpin_groups = 3;
    aic->num_outpin_groups = 10;
    aic->num_inpins = ASPEED_INTC_MAX_INPINS;
    aic->num_outpins = ASPEED_INTC_MAX_OUTPINS;
    aic->nr_regs = 0x3B08 >> 2;
    aic->inpin_group_names = aspeed_intc_inpin_group_names;
    aic->irq_table = aspeed_2700_intc_irqs;
    aic->irq_table_count = ARRAY_SIZE(aspeed_2700_intc_irqs);
    aic->inpin_name = "int-in";
    aic->outpin_names = aspeed_intc_outpin_names;
}

static AspeedINTCIRQ
aspeed_2700_intcioexp2_irqs[ASPEED_INTC_MAX_INPIN_GROUPS] = {
    {0, 8, 1, R_GICINT192_EN, R_GICINT192_STATUS, ASPEED_INTC_ROUTE_PSP},
    {1, 9, 1, R_GICINT193_EN, R_GICINT193_STATUS, ASPEED_INTC_ROUTE_PSP},
};

static void aspeed_2700_intcioexp2_class_init(ObjectClass *klass,
                                              const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    AspeedINTCClass *aic = ASPEED_INTC_CLASS(klass);

    dc->desc = "ASPEED 2700 IOEXP2 INTC Controller";
    aic->num_lines = 32;
    aic->num_inpin_groups = 2;
    aic->num_outpin_groups = 10;
    aic->nr_regs = 0x158 >> 2;
    aic->reg_ops = &aspeed_intcio_ops;
    aic->irq_table = aspeed_2700_intcioexp2_irqs;
    aic->irq_table_count = ARRAY_SIZE(aspeed_2700_intcioexp2_irqs);
}

static AspeedINTCIRQ
aspeed_2700_intcioexp1_irqs[ASPEED_INTC_MAX_INPIN_GROUPS] = {
    {0, 6, 1, R_GICINT192_EN, R_GICINT192_STATUS, ASPEED_INTC_ROUTE_PSP},
    {1, 7, 1, R_GICINT193_EN, R_GICINT193_STATUS, ASPEED_INTC_ROUTE_PSP},
};

static void aspeed_2700_intcioexp1_class_init(ObjectClass *klass,
                                              const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    AspeedINTCClass *aic = ASPEED_INTC_CLASS(klass);

    dc->desc = "ASPEED 2700 IOEXP1 INTC Controller";
    aic->num_lines = 32;
    aic->num_inpin_groups = 2;
    aic->num_outpin_groups = 10;
    aic->nr_regs = 0x158 >> 2;
    aic->reg_ops = &aspeed_intcio_ops;
    aic->irq_table = aspeed_2700_intcioexp1_irqs;
    aic->irq_table_count = ARRAY_SIZE(aspeed_2700_intcioexp1_irqs);
}

static AspeedINTCIRQ aspeed_2700_intcio_irqs[] = {
    {0, 0, 1, R_GICINT192_EN, R_GICINT192_STATUS, ASPEED_INTC_ROUTE_PSP},
    {1, 1, 1, R_GICINT193_EN, R_GICINT193_STATUS, ASPEED_INTC_ROUTE_PSP},
    {2, 2, 1, R_GICINT194_EN, R_GICINT194_STATUS, ASPEED_INTC_ROUTE_PSP},
    {3, 3, 1, R_GICINT195_EN, R_GICINT195_STATUS, ASPEED_INTC_ROUTE_PSP},
    {4, 4, 1, R_GICINT196_EN, R_GICINT196_STATUS, ASPEED_INTC_ROUTE_PSP},
    {5, 5, 1, R_GICINT197_EN, R_GICINT197_STATUS, ASPEED_INTC_ROUTE_PSP},
    {0, 0, 1, R_SSPINT160_EN, R_SSPINT160_STATUS, ASPEED_INTC_ROUTE_SSP},
    {1, 1, 1, R_SSPINT161_EN, R_SSPINT161_STATUS, ASPEED_INTC_ROUTE_SSP},
    {2, 2, 1, R_SSPINT162_EN, R_SSPINT162_STATUS, ASPEED_INTC_ROUTE_SSP},
    {3, 3, 1, R_SSPINT163_EN, R_SSPINT163_STATUS, ASPEED_INTC_ROUTE_SSP},
    {4, 4, 1, R_SSPINT164_EN, R_SSPINT164_STATUS, ASPEED_INTC_ROUTE_SSP},
    {5, 5, 1, R_SSPINT165_EN, R_SSPINT165_STATUS, ASPEED_INTC_ROUTE_SSP},
    {0, 0, 1, R_TSPINT160_EN, R_TSPINT160_STATUS, ASPEED_INTC_ROUTE_TSP},
    {1, 1, 1, R_TSPINT161_EN, R_TSPINT161_STATUS, ASPEED_INTC_ROUTE_TSP},
    {2, 2, 1, R_TSPINT162_EN, R_TSPINT162_STATUS, ASPEED_INTC_ROUTE_TSP},
    {3, 3, 1, R_TSPINT163_EN, R_TSPINT163_STATUS, ASPEED_INTC_ROUTE_TSP},
    {4, 4, 1, R_TSPINT164_EN, R_TSPINT164_STATUS, ASPEED_INTC_ROUTE_TSP},
    {5, 5, 1, R_TSPINT165_EN, R_TSPINT165_STATUS, ASPEED_INTC_ROUTE_TSP},
};

static void aspeed_2700_intcio_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    AspeedINTCClass *aic = ASPEED_INTC_CLASS(klass);

    dc->desc = "ASPEED 2700 INTC IO Controller";
    aic->num_lines = 32;
    aic->num_inpin_groups = 6;
    aic->num_outpin_groups = 6;
    aic->nr_regs = 0x258 >> 2;
    aic->reg_ops = &aspeed_intcio_ops;
    aic->irq_table = aspeed_2700_intcio_irqs;
    aic->irq_table_count = ARRAY_SIZE(aspeed_2700_intcio_irqs);
    aic->has_group_route_regs = true;
}

static AspeedINTCIRQ aspeed_2700ssp_intc_irqs[ASPEED_INTC_MAX_INPIN_GROUPS] = {
    {0, 0, 10, R_SSPINT160_169_EN, R_SSPINT160_169_STATUS,
     ASPEED_INTC_ROUTE_SSP},
};

static void aspeed_2700ssp_intc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    AspeedINTCClass *aic = ASPEED_INTC_CLASS(klass);

    dc->desc = "ASPEED 2700 SSP INTC Controller";
    aic->num_lines = 32;
    aic->num_inpin_groups = 1;
    aic->num_outpin_groups = 10;
    aic->nr_regs = 0x2B08 >> 2;
    aic->reg_ops = &aspeed_ssp_intc_ops;
    aic->inpin_group_names = aspeed_intc_inpin_group_names;
    aic->irq_table = aspeed_2700ssp_intc_irqs;
    aic->irq_table_count = ARRAY_SIZE(aspeed_2700ssp_intc_irqs);
}

static AspeedINTCIRQ
aspeed_2700ssp_intcio_irqs[ASPEED_INTC_MAX_INPIN_GROUPS] = {
    {0, 0, 1, R_SSPINT160_EN, R_SSPINT160_STATUS, ASPEED_INTC_ROUTE_SSP},
    {1, 1, 1, R_SSPINT161_EN, R_SSPINT161_STATUS, ASPEED_INTC_ROUTE_SSP},
    {2, 2, 1, R_SSPINT162_EN, R_SSPINT162_STATUS, ASPEED_INTC_ROUTE_SSP},
    {3, 3, 1, R_SSPINT163_EN, R_SSPINT163_STATUS, ASPEED_INTC_ROUTE_SSP},
    {4, 4, 1, R_SSPINT164_EN, R_SSPINT164_STATUS, ASPEED_INTC_ROUTE_SSP},
    {5, 5, 1, R_SSPINT165_EN, R_SSPINT165_STATUS, ASPEED_INTC_ROUTE_SSP},
};

static void aspeed_2700ssp_intcio_class_init(ObjectClass *klass,
                                             const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    AspeedINTCClass *aic = ASPEED_INTC_CLASS(klass);

    dc->desc = "ASPEED 2700 SSP INTC IO Controller";
    aic->num_lines = 32;
    aic->num_inpin_groups = 6;
    aic->num_outpin_groups = 6;
    aic->nr_regs = 0x1d8 >> 2;
    aic->reg_ops = &aspeed_ssp_intcio_ops;
    aic->irq_table = aspeed_2700ssp_intcio_irqs;
    aic->irq_table_count = ARRAY_SIZE(aspeed_2700ssp_intcio_irqs);
}

static AspeedINTCIRQ aspeed_2700tsp_intc_irqs[ASPEED_INTC_MAX_INPIN_GROUPS] = {
    {0, 0, 10, R_TSPINT160_169_EN, R_TSPINT160_169_STATUS,
     ASPEED_INTC_ROUTE_TSP},
};

static void aspeed_2700tsp_intc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    AspeedINTCClass *aic = ASPEED_INTC_CLASS(klass);

    dc->desc = "ASPEED 2700 TSP INTC Controller";
    aic->num_lines = 32;
    aic->num_inpin_groups = 1;
    aic->num_outpin_groups = 10;
    aic->nr_regs = 0x3B08 >> 2;
    aic->reg_ops = &aspeed_tsp_intc_ops;
    aic->inpin_group_names = aspeed_intc_inpin_group_names;
    aic->irq_table = aspeed_2700tsp_intc_irqs;
    aic->irq_table_count = ARRAY_SIZE(aspeed_2700tsp_intc_irqs);
}

static AspeedINTCIRQ
aspeed_2700tsp_intcio_irqs[ASPEED_INTC_MAX_INPIN_GROUPS] = {
    {0, 0, 1, R_TSPINT160_EN, R_TSPINT160_STATUS, ASPEED_INTC_ROUTE_TSP},
    {1, 1, 1, R_TSPINT161_EN, R_TSPINT161_STATUS, ASPEED_INTC_ROUTE_TSP},
    {2, 2, 1, R_TSPINT162_EN, R_TSPINT162_STATUS, ASPEED_INTC_ROUTE_TSP},
    {3, 3, 1, R_TSPINT163_EN, R_TSPINT163_STATUS, ASPEED_INTC_ROUTE_TSP},
    {4, 4, 1, R_TSPINT164_EN, R_TSPINT164_STATUS, ASPEED_INTC_ROUTE_TSP},
    {5, 5, 1, R_TSPINT165_EN, R_TSPINT165_STATUS, ASPEED_INTC_ROUTE_TSP},
};

static void aspeed_2700tsp_intcio_class_init(ObjectClass *klass,
                                             const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    AspeedINTCClass *aic = ASPEED_INTC_CLASS(klass);

    dc->desc = "ASPEED 2700 TSP INTC IO Controller";
    aic->num_lines = 32;
    aic->num_inpin_groups = 6;
    aic->num_outpin_groups = 6;
    aic->nr_regs = 0x258 >> 2;
    aic->reg_ops = &aspeed_tsp_intcio_ops;
    aic->irq_table = aspeed_2700tsp_intcio_irqs;
    aic->irq_table_count = ARRAY_SIZE(aspeed_2700tsp_intcio_irqs);
}

static const TypeInfo aspeed_intc_types[] = {
    {
        .name = TYPE_ASPEED_INTC,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(AspeedINTCState),
        .class_init = aspeed_intc_class_init,
        .class_size = sizeof(AspeedINTCClass),
        .abstract = true,
    },
    {
        .name = TYPE_ASPEED_2700_INTC,
        .parent = TYPE_ASPEED_INTC,
        .class_init = aspeed_2700_intc_class_init,
    },
    {
        .name = TYPE_ASPEED_2700_INTCIO,
        .parent = TYPE_ASPEED_INTC,
        .class_init = aspeed_2700_intcio_class_init,
    },
    {
        .name = TYPE_ASPEED_2700SSP_INTC,
        .parent = TYPE_ASPEED_INTC,
        .class_init = aspeed_2700ssp_intc_class_init,
    },
    {
        .name = TYPE_ASPEED_2700SSP_INTCIO,
        .parent = TYPE_ASPEED_INTC,
        .class_init = aspeed_2700ssp_intcio_class_init,
    },
    {
        .name = TYPE_ASPEED_2700TSP_INTC,
        .parent = TYPE_ASPEED_INTC,
        .class_init = aspeed_2700tsp_intc_class_init,
    },
    {
        .name = TYPE_ASPEED_2700TSP_INTCIO,
        .parent = TYPE_ASPEED_INTC,
        .class_init = aspeed_2700tsp_intcio_class_init,
    },
    {
        .name = TYPE_ASPEED_2700_INTCIOEXP1,
        .parent = TYPE_ASPEED_INTC,
        .class_init = aspeed_2700_intcioexp1_class_init,
    },
    {
        .name = TYPE_ASPEED_2700_INTCIOEXP2,
        .parent = TYPE_ASPEED_INTC,
        .class_init = aspeed_2700_intcioexp2_class_init,
    }
};

DEFINE_TYPES(aspeed_intc_types)
