/*
 * ASPEED Coprocessor
 *
 * Copyright (C) 2025 ASPEED Technology Inc.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef ASPEED_COPROCESSOR_H
#define ASPEED_COPROCESSOR_H

#include "qom/object.h"
#include "hw/arm/aspeed_soc.h"

struct AspeedCoprocessorState {
    DeviceState parent;

    MemoryRegion *memory;
    MemoryRegion sdram;
    MemoryRegion *sram;
    MemoryRegion sram_alias;
    MemoryRegion uart_alias;
    Clock *sysclk;

    SerialMM *uart;
    int uart_dev;
};

#define TYPE_ASPEED_COPROCESSOR "aspeed-coprocessor"
OBJECT_DECLARE_TYPE(AspeedCoprocessorState, AspeedCoprocessorClass,
                    ASPEED_COPROCESSOR)

struct AspeedCoprocessorClass {
    DeviceClass parent_class;

    /** valid_cpu_types: NULL terminated array of a single CPU type. */
    const char * const *valid_cpu_types;
    const hwaddr *memmap;
    const UnimplementedDeviceConfig *unimp_devs;
};

struct Aspeed27x0CoprocessorState {
    AspeedCoprocessorState parent;
    ARMv7MState armv7m;

    /*
     * SCU, SCUIO, FMC, INTC, INTCIO and UART are not owned by this
     * coprocessor: they are shared with the main PSP SoC, and only aliased
     * into this coprocessor's own address space here.
     */
    MemoryRegion scu_alias;
    MemoryRegion scuio_alias;
    MemoryRegion fmc_alias;
    MemoryRegion intc_alias;
    MemoryRegion intcio_alias;
    MemoryRegion uart_alias[ASPEED_UARTS_NUM];
    MemoryRegion dram_remap[2];
    MemoryRegion *dram;
    Aspeed2700SCUState *scu;
    AspeedSCUState *scuio;
    AspeedSMCState *fmc;
    AspeedINTCState *intc;
    AspeedINTCState *intcio;
    SerialMM *uart[ASPEED_UARTS_NUM];
};

#define TYPE_ASPEED27X0SSP_COPROCESSOR "aspeed27x0ssp-coprocessor"
OBJECT_DECLARE_SIMPLE_TYPE(Aspeed27x0CoprocessorState,
                           ASPEED27X0SSP_COPROCESSOR)

#define TYPE_ASPEED27X0TSP_COPROCESSOR "aspeed27x0tsp-coprocessor"
DECLARE_OBJ_CHECKERS(Aspeed27x0CoprocessorState, AspeedCoprocessorClass,
                     ASPEED27X0TSP_COPROCESSOR, TYPE_ASPEED27X0TSP_COPROCESSOR)

#endif /* ASPEED_COPROCESSOR_H */
