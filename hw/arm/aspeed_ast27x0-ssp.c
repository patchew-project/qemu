/*
 * ASPEED Ast27x0 SSP Coprocessor
 *
 * Copyright (C) 2025 ASPEED Technology Inc.
 *
 * This code is licensed under the GPL version 2 or later.  See
 * the COPYING file in the top-level directory.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/qdev-clock.h"
#include "hw/misc/unimp.h"
#include "hw/arm/aspeed_soc.h"
#include "hw/arm/aspeed_coprocessor.h"

#define AST2700_SSP_SDRAM_SIZE (512 * MiB)

/* INTC output pin group 0 is connected to NVIC160 */
#define ASPEED_INTC_GROUP_NVIC_BASE 160

static const hwaddr aspeed_soc_ast27x0ssp_memmap[] = {
    [ASPEED_DEV_SDRAM]     =  0x00000000,
    [ASPEED_DEV_SRAM0]     =  0x70000000,
    [ASPEED_DEV_INTC]      =  0x72100000,
    [ASPEED_DEV_PRIC0]     =  0x72140000,
    [ASPEED_DEV_SCU]       =  0x72C02000,
    [ASPEED_DEV_TIMER1]    =  0x72C10000,
    [ASPEED_DEV_UART4]     =  0x72C1A000,
    [ASPEED_DEV_IPC0]      =  0x72C1C000,
    [ASPEED_DEV_FMC]       =  0x74000000,
    [ASPEED_DEV_PRIC1]     =  0x74100000,
    [ASPEED_DEV_SCUIO]     =  0x74C02000,
    [ASPEED_DEV_OTP]       =  0x74C07000,
    [ASPEED_DEV_INTCIO]    =  0x74C18000,
    [ASPEED_DEV_UART0]     =  0x74C33000,
    [ASPEED_DEV_UART1]     =  0x74C33100,
    [ASPEED_DEV_UART2]     =  0x74C33200,
    [ASPEED_DEV_UART3]     =  0x74C33300,
    [ASPEED_DEV_UART5]     =  0x74C33400,
    [ASPEED_DEV_UART6]     =  0x74C33500,
    [ASPEED_DEV_UART7]     =  0x74C33600,
    [ASPEED_DEV_UART8]     =  0x74C33700,
    [ASPEED_DEV_UART9]     =  0x74C33800,
    [ASPEED_DEV_UART10]    =  0x74C33900,
    [ASPEED_DEV_UART11]    =  0x74C33A00,
    [ASPEED_DEV_UART12]    =  0x74C33B00,
    [ASPEED_DEV_IPC1]      =  0x74C39000,
};

static const UnimplementedDeviceConfig aspeed_soc_ast27x0ssp_unimp_devs[] = {
    { "timerctrl", "aspeed.timerctrl", 0x72C10000, 0x200, -1000 },
    { "ipc0", "aspeed.ipc0", 0x72C1C000, 0x1000, -1000 },
    { "ipc1", "aspeed.ipc1", 0x74C39000, 0x1000, -1000 },
    { "pric0", "aspeed.pric0", 0x72140000, 0x1000, -1000 },
    { "pric1", "aspeed.pric1", 0x74100000, 0x1000, -1000 },
    { "otp", "aspeed.otp", 0x74C07000, 0x800, -1000 },
    { }
};

static void aspeed_soc_ast27x0ssp_init(Object *obj)
{
    Aspeed27x0CoprocessorState *a = ASPEED27X0SSP_COPROCESSOR(obj);
    AspeedCoprocessorState *s = ASPEED_COPROCESSOR(obj);

    object_initialize_child(obj, "armv7m", &a->armv7m, TYPE_ARMV7M);
    s->sysclk = qdev_init_clock_in(DEVICE(s), "sysclk", NULL, NULL, 0);
}

static void aspeed_soc_ast27x0ssp_realize(DeviceState *dev_soc, Error **errp)
{
    Aspeed27x0CoprocessorState *a = ASPEED27X0SSP_COPROCESSOR(dev_soc);
    AspeedCoprocessorState *s = ASPEED_COPROCESSOR(dev_soc);
    AspeedCoprocessorClass *sc = ASPEED_COPROCESSOR_GET_CLASS(s);
    AspeedINTCClass *intcio;
    AspeedINTCClass *intc;
    DeviceState *armv7m;
    MemoryRegion *mr;
    g_autofree char *sdram_name = NULL;
    qemu_irq irq;
    int i;

    if (!clock_has_source(s->sysclk)) {
        error_setg(errp, "sysclk clock must be wired up by the board code");
        return;
    }

    if (!a->scu) {
        error_setg(errp, TYPE_ASPEED27X0SSP_COPROCESSOR
                   ": 'scu' link is not set");
        return;
    }

    if (!a->scuio) {
        error_setg(errp, TYPE_ASPEED27X0SSP_COPROCESSOR
                   ": 'scuio' link is not set");
        return;
    }

    if (!a->fmc) {
        error_setg(errp, TYPE_ASPEED27X0SSP_COPROCESSOR
                   ": 'fmc' link is not set");
        return;
    }

    if (!a->dram) {
        error_setg(errp, TYPE_ASPEED27X0SSP_COPROCESSOR
                   ": 'dram' link is not set");
        return;
    }

    if (!a->intc) {
        error_setg(errp, TYPE_ASPEED27X0SSP_COPROCESSOR
                   ": 'intc' link is not set");
        return;
    }

    if (!a->intcio) {
        error_setg(errp, TYPE_ASPEED27X0SSP_COPROCESSOR
                   ": 'intcio' link is not set");
        return;
    }

    intc = ASPEED_INTC_GET_CLASS(a->intc);
    intcio = ASPEED_INTC_GET_CLASS(a->intcio);

    for (i = 0; i < ASPEED_UARTS_NUM; i++) {
        if (!a->uart[i]) {
            error_setg(errp, TYPE_ASPEED27X0SSP_COPROCESSOR
                       ": 'uart%d' link is not set", i);
            return;
        }
    }

    /* AST27X0 SSP Core */
    armv7m = DEVICE(&a->armv7m);
    qdev_prop_set_uint32(armv7m, "num-irq", 256);
    qdev_prop_set_string(armv7m, "cpu-type",
                         aspeed_soc_cpu_type(sc->valid_cpu_types));
    qdev_connect_clock_in(armv7m, "cpuclk", s->sysclk);
    object_property_set_link(OBJECT(&a->armv7m), "memory",
                             OBJECT(s->memory), &error_abort);
    /*
     * The SSP starts in a powered-down state and can be powered up
     * by setting the SSP Control Register through the SCU
     * (System Control Unit)
     */
    object_property_set_bool(OBJECT(&a->armv7m), "start-powered-off", true,
                             &error_abort);
    sysbus_realize(SYS_BUS_DEVICE(&a->armv7m), &error_abort);

    /* SDRAM */
    sdram_name = g_strdup_printf("aspeed.sdram.%d",
                                 CPU(a->armv7m.cpu)->cpu_index);
    if (!memory_region_init_ram(&s->sdram, OBJECT(s), sdram_name,
                                AST2700_SSP_SDRAM_SIZE, errp)) {
        return;
    }
    memory_region_add_subregion(s->memory,
                                sc->memmap[ASPEED_DEV_SDRAM],
                                &s->sdram);

    /* SRAM */
    memory_region_init_alias(&s->sram_alias, OBJECT(s), "sram.alias",
                             s->sram, 0, memory_region_size(s->sram));
    memory_region_add_subregion(s->memory, sc->memmap[ASPEED_DEV_SRAM0],
                                &s->sram_alias);

    /* SCU */
    memory_region_init_alias(&a->scu_alias, OBJECT(a), "scu.alias",
                             &a->scu->parent_obj.iomem, 0,
                             memory_region_size(&a->scu->parent_obj.iomem));
    memory_region_add_subregion(s->memory, sc->memmap[ASPEED_DEV_SCU],
                                &a->scu_alias);

    /* SCUIO */
    memory_region_init_alias(&a->scuio_alias, OBJECT(a), "scuio.alias",
                             &a->scuio->iomem, 0,
                             memory_region_size(&a->scuio->iomem));
    memory_region_add_subregion(s->memory, sc->memmap[ASPEED_DEV_SCUIO],
                                &a->scuio_alias);

    /*
     * DRAM remap aliases used by PSP to access SSP SDRAM:
     * - remap[0] maps PSP DRAM at 0x400000000 (size: 0x1A77E000) to
     *   SSP SDRAM offset 0x5880000
     * - remap[1] maps PSP DRAM at 0x42C000000 (size: 0x05880000) to
     *   SSP SDRAM offset 0x0
     */
    memory_region_init_alias(&a->dram_remap[0], OBJECT(a), "ssp.dram.remap1",
                             a->dram, 0, 0x1a77e000);
    memory_region_init_alias(&a->dram_remap[1], OBJECT(a), "ssp.dram.remap2",
                             a->dram, 0x2c000000, 0x05880000);
    memory_region_add_subregion(&s->sdram, 0, &a->dram_remap[1]);
    memory_region_add_subregion(&s->sdram,
                                memory_region_size(&a->dram_remap[1]),
                                &a->dram_remap[0]);

    /* INTC */
    mr = sysbus_mmio_get_region(SYS_BUS_DEVICE(a->intc), 0);
    memory_region_init_alias(&a->intc_alias, OBJECT(a), "intc.alias", mr, 0,
                             memory_region_size(mr));
    memory_region_add_subregion(s->memory, sc->memmap[ASPEED_DEV_INTC],
                                &a->intc_alias);

    /* INTCIO */
    mr = sysbus_mmio_get_region(SYS_BUS_DEVICE(a->intcio), 0);
    memory_region_init_alias(&a->intcio_alias, OBJECT(a), "intcio.alias", mr, 0,
                             memory_region_size(mr));
    memory_region_add_subregion(s->memory, sc->memmap[ASPEED_DEV_INTCIO],
                                &a->intcio_alias);

    /* INTCIO -> INTC */
    for (i = 0; i < intcio->num_outpin_groups; i++) {
        irq = qdev_get_gpio_in_named(DEVICE(a->intc),
                        intc->inpin_group_names[ASPEED_INTC_ROUTE_SSP], i);
        qdev_connect_gpio_out_named(DEVICE(a->intcio),
                        intcio->outpin_group_names[ASPEED_INTC_ROUTE_SSP],
                        i, irq);
    }

    /* INTC -> NVIC0 - NVIC127 */
    for (i = 0; i < intc->num_outpins; i++) {
        irq = qdev_get_gpio_in(armv7m, i);
        qdev_connect_gpio_out_named(DEVICE(a->intc),
                                    intc->outpin_names[ASPEED_INTC_ROUTE_SSP],
                                    i, irq);
    }

    /* INTC -> NVIC160 - NVIC169 */
    for (i = 0; i < intc->num_outpin_groups; i++) {
        irq = qdev_get_gpio_in(armv7m, ASPEED_INTC_GROUP_NVIC_BASE + i);
        qdev_connect_gpio_out_named(DEVICE(a->intc),
                        intc->outpin_group_names[ASPEED_INTC_ROUTE_SSP],
                        i, irq);
    }

    /* UART */
    for (i = 0; i < ASPEED_UARTS_NUM; i++) {
        g_autofree char *name = g_strdup_printf("uart%d.alias", i);

        mr = sysbus_mmio_get_region(SYS_BUS_DEVICE(a->uart[i]), 0);
        memory_region_init_alias(&a->uart_alias[i], OBJECT(a), name,
                                 mr, 0, memory_region_size(mr));
        memory_region_add_subregion(s->memory,
                                    sc->memmap[ASPEED_DEV_UART0 + i],
                                    &a->uart_alias[i]);
    }

    /* FMC */
    memory_region_init_alias(&a->fmc_alias, OBJECT(a), "fmc.alias",
                             &a->fmc->mmio, 0,
                             memory_region_size(&a->fmc->mmio));
    memory_region_add_subregion(s->memory, sc->memmap[ASPEED_DEV_FMC],
                                &a->fmc_alias);

    /* Unimplemented devices */
    create_unimplemented_devices(OBJECT(s), s->memory, sc->unimp_devs);
}

static const Property aspeed_27x0_coprocessor_properties[] = {
    DEFINE_PROP_LINK("scu", Aspeed27x0CoprocessorState, scu,
                     TYPE_ASPEED_2700_SCU, Aspeed2700SCUState *),
    DEFINE_PROP_LINK("scuio", Aspeed27x0CoprocessorState, scuio,
                     TYPE_ASPEED_SCU, AspeedSCUState *),
    DEFINE_PROP_LINK("fmc", Aspeed27x0CoprocessorState, fmc, TYPE_ASPEED_SMC,
                     AspeedSMCState *),
    DEFINE_PROP_LINK("dram", Aspeed27x0CoprocessorState, dram,
                     TYPE_MEMORY_REGION, MemoryRegion *),
    DEFINE_PROP_LINK("intc", Aspeed27x0CoprocessorState, intc,
                     TYPE_ASPEED_INTC, AspeedINTCState *),
    DEFINE_PROP_LINK("intcio", Aspeed27x0CoprocessorState, intcio,
                     TYPE_ASPEED_INTC, AspeedINTCState *),
    DEFINE_PROP_LINK("uart0", Aspeed27x0CoprocessorState, uart[0],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart1", Aspeed27x0CoprocessorState, uart[1],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart2", Aspeed27x0CoprocessorState, uart[2],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart3", Aspeed27x0CoprocessorState, uart[3],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart4", Aspeed27x0CoprocessorState, uart[4],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart5", Aspeed27x0CoprocessorState, uart[5],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart6", Aspeed27x0CoprocessorState, uart[6],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart7", Aspeed27x0CoprocessorState, uart[7],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart8", Aspeed27x0CoprocessorState, uart[8],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart9", Aspeed27x0CoprocessorState, uart[9],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart10", Aspeed27x0CoprocessorState, uart[10],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart11", Aspeed27x0CoprocessorState, uart[11],
                     TYPE_SERIAL_MM, SerialMM *),
    DEFINE_PROP_LINK("uart12", Aspeed27x0CoprocessorState, uart[12],
                     TYPE_SERIAL_MM, SerialMM *),
};

static void aspeed_soc_ast27x0ssp_class_init(ObjectClass *klass,
                                             const void *data)
{
    static const char * const valid_cpu_types[] = {
        ARM_CPU_TYPE_NAME("cortex-m4"), /* TODO: cortex-m4f */
        NULL
    };
    DeviceClass *dc = DEVICE_CLASS(klass);
    AspeedCoprocessorClass *sc = ASPEED_COPROCESSOR_CLASS(dc);

    /* Reason: The Aspeed Coprocessor can only be instantiated from a board */
    dc->user_creatable = false;
    dc->realize = aspeed_soc_ast27x0ssp_realize;
    device_class_set_props(dc, aspeed_27x0_coprocessor_properties);

    sc->valid_cpu_types = valid_cpu_types;
    sc->memmap = aspeed_soc_ast27x0ssp_memmap;
    sc->unimp_devs = aspeed_soc_ast27x0ssp_unimp_devs;
}

static const TypeInfo aspeed_soc_ast27x0ssp_types[] = {
    {
        .name           = TYPE_ASPEED27X0SSP_COPROCESSOR,
        .parent         = TYPE_ASPEED_COPROCESSOR,
        .instance_size  = sizeof(Aspeed27x0CoprocessorState),
        .instance_init  = aspeed_soc_ast27x0ssp_init,
        .class_init     = aspeed_soc_ast27x0ssp_class_init,
    },
};

DEFINE_TYPES(aspeed_soc_ast27x0ssp_types)
