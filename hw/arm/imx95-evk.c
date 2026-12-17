/*
 * NXP i.MX 95 Evaluation Kit System Emulation
 *
 * Copyright 2025 NXP
 *
 * Author: Simona Toaca, <simona.toaca@nxp.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "system/address-spaces.h"
#include "system/system.h"

#include "hw/arm/boot.h"
#include "hw/arm/fsl-imx95.h"
#include "hw/core/boards.h"
#include "hw/core/loader.h"
#include "hw/core/qdev-properties.h"
#include "system/runstate.h"
#include "system/qtest.h"
#include "system/reset.h"
#include "qemu/datadir.h"
#include "qemu/error-report.h"
#include "qapi/error.h"
#include <libfdt.h>

static void imx95_evk_init(MachineState *machine)
{
    FslImx95State *s;

    if (machine->ram_size > FSL_IMX95_RAM_SIZE_MAX) {
        error_report("RAM size " RAM_ADDR_FMT " above max supported"
                     " (0x%08" PRIx64 ")",
                     machine->ram_size, FSL_IMX95_RAM_SIZE_MAX);
        exit(1);
    }

    s = FSL_IMX95(object_new(TYPE_FSL_IMX95));
    object_property_add_child(OBJECT(machine), "soc", OBJECT(s));
    sysbus_realize(SYS_BUS_DEVICE(s), &error_fatal);

    memory_region_add_subregion(get_system_memory(), FSL_IMX95_RAM_START,
                                machine->ram);

    for (int i = 0; i < FSL_IMX95_NUM_USDHCS; i++) {
        BusState *bus;
        DeviceState *carddev;
        BlockBackend *blk;
        DriveInfo *di = drive_get(IF_SD, i, 0);

        if (!di) {
            continue;
        }

        blk = blk_by_legacy_dinfo(di);
        bus = qdev_get_child_bus(DEVICE(&s->usdhc[i]), "sd-bus");
        carddev = qdev_new(i ? TYPE_SD_CARD : TYPE_EMMC);
        qdev_prop_set_drive_err(carddev, "drive", blk, &error_fatal);
        qdev_realize(carddev, bus, &error_fatal);
    }
}

static void imx95_evk_machine_init(MachineClass *mc)
{
    mc->desc = "NXP i.MX 95 EVK Board";
    mc->init = imx95_evk_init;

    /* Number of A55 cores + the M33 core */
    mc->min_cpus = 2;
    mc->default_cpus = FSL_IMX95_NUM_CPUS + 1;
    mc->max_cpus = FSL_IMX95_NUM_CPUS + 1;
    mc->default_ram_id = "imx95-evk.ram";
}
DEFINE_MACHINE("imx95-evk", imx95_evk_machine_init)
