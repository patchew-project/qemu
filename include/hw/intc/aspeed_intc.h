/*
 * ASPEED INTC Controller
 *
 * Copyright (C) 2024 ASPEED Technology Inc.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef ASPEED_INTC_H
#define ASPEED_INTC_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_ASPEED_INTC "aspeed.intc"
#define TYPE_ASPEED_2700_INTC TYPE_ASPEED_INTC "-ast2700"
#define TYPE_ASPEED_2700_INTCIO TYPE_ASPEED_INTC "io-ast2700"
#define TYPE_ASPEED_2700_INTCIOEXP1 TYPE_ASPEED_INTC "-ast2700-ioexp1"
#define TYPE_ASPEED_2700_INTCIOEXP2 TYPE_ASPEED_INTC "-ast2700-ioexp2"
#define TYPE_ASPEED_2700SSP_INTC TYPE_ASPEED_INTC "-ast2700ssp"
#define TYPE_ASPEED_2700SSP_INTCIO TYPE_ASPEED_INTC "io-ast2700ssp"
#define TYPE_ASPEED_2700TSP_INTC TYPE_ASPEED_INTC "-ast2700tsp"
#define TYPE_ASPEED_2700TSP_INTCIO TYPE_ASPEED_INTC "io-ast2700tsp"

OBJECT_DECLARE_TYPE(AspeedINTCState, AspeedINTCClass, ASPEED_INTC)

#define ASPEED_INTC_MAX_INPIN_GROUPS 10
#define ASPEED_INTC_MAX_OUTPIN_GROUPS 10
/* INT0 to INT127 */
#define ASPEED_INTC_MAX_INPINS 128
#define ASPEED_INTC_MAX_OUTPINS 128

enum {
    ASPEED_INTC_ROUTE_PSP,
    ASPEED_INTC_ROUTE_SSP,
    ASPEED_INTC_ROUTE_TSP,
    ASPEED_INTC_ROUTE_NUM,
};

typedef struct AspeedINTCIRQ {
    int inpin_group_idx;
    int outpin_group_idx;
    int num_outpin_groups;
    uint32_t enable_reg;
    uint32_t status_reg;
    int route;
} AspeedINTCIRQ;

/* A group of input pins. Each interrupt has its own pin. */
typedef struct AspeedINTCInpinGroup {
    AspeedINTCState *intc;
    int inpin_group_idx;
    uint32_t levels;
} AspeedINTCInpinGroup;

struct AspeedINTCState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;

    uint32_t *regs;
    AspeedINTCInpinGroup inpin_groups[ASPEED_INTC_MAX_INPIN_GROUPS];
    qemu_irq outpin_groups[ASPEED_INTC_ROUTE_NUM]
                          [ASPEED_INTC_MAX_OUTPIN_GROUPS];

    uint32_t enable[ASPEED_INTC_ROUTE_NUM][ASPEED_INTC_MAX_INPIN_GROUPS];
    uint32_t mask[ASPEED_INTC_ROUTE_NUM][ASPEED_INTC_MAX_INPIN_GROUPS];
    uint32_t pending[ASPEED_INTC_ROUTE_NUM][ASPEED_INTC_MAX_INPIN_GROUPS];

    uint32_t inpin_levels[BITS_TO_U32S(ASPEED_INTC_MAX_INPINS)];
    qemu_irq output_pins[ASPEED_INTC_ROUTE_NUM][ASPEED_INTC_MAX_OUTPINS];
};

struct AspeedINTCClass {
    SysBusDeviceClass parent_class;

    uint32_t num_lines;
    uint32_t num_inpin_groups;
    uint32_t num_outpin_groups;
    uint32_t num_routes;
    uint32_t num_inpins;
    uint32_t num_outpins;
    uint64_t nr_regs;
    const MemoryRegionOps *reg_ops;
    const AspeedINTCIRQ *irq_table;
    int irq_table_count;
    const char * const *inpin_group_names;
    const char * const *outpin_group_names;
    const char *inpin_name;
    const char * const *outpin_names;
    bool has_group_route_regs;
};

#endif /* ASPEED_INTC_H */
