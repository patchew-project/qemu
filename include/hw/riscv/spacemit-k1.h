/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * SpacemiT K1 SoC
 */

#ifndef HW_SPACEMIT_K1_H
#define HW_SPACEMIT_K1_H

#include "exec/hwaddr.h"
#include "hw/char/serial-mm.h"
#include "hw/core/boards.h"
#include "hw/cpu/cluster.h"
#include "hw/riscv/riscv_hart.h"
#include "system/memory.h"

#define SPACEMIT_K1_NUM_CLUSTERS       2
#define SPACEMIT_K1_HARTS_PER_CLUSTER  4
#define SPACEMIT_K1_NUM_HARTS          8

#define SPACEMIT_K1_TIMEBASE_FREQ       24000000
#define SPACEMIT_K1_PLIC_NUM_SOURCES    160
#define SPACEMIT_K1_PLIC_NUM_PRIORITIES 7
#define SPACEMIT_K1_UART0_IRQ           42
#define SPACEMIT_K1_UART0_CLOCK_FREQ    1843200

enum {
    K1_DEV_SRAM,
    K1_DEV_UART0,
    K1_DEV_PLIC,
    K1_DEV_CLINT,
    K1_DEV_NUM,
};

extern const MemMapEntry spacemit_k1_memmap[K1_DEV_NUM];

#define TYPE_SPACEMIT_K1_SOC "spacemit.k1.soc"
OBJECT_DECLARE_SIMPLE_TYPE(SpacemitK1SoCState, SPACEMIT_K1_SOC)

struct SpacemitK1SoCState {
    DeviceState parent_obj;

    CPUClusterState clusters[SPACEMIT_K1_NUM_CLUSTERS];
    RISCVHartArrayState cpus[SPACEMIT_K1_NUM_CLUSTERS];
    MemoryRegion sram;
    MemoryRegion uart0_mem;
    DeviceState *plic;
    DeviceState *swi;
    DeviceState *mtimer;
    SerialMM *uart0;
};

#endif
