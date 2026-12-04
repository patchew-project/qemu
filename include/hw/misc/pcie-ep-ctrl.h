/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU PCIe Endpoint Controller device
 */

#ifndef HW_MISC_PCIE_EP_CTRL_H
#define HW_MISC_PCIE_EP_CTRL_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

/* Maximum number of standard BARs on a PCI Function */
#define EPCTRL_MAX_BARS 6

/* Number of 32-bit registers in the ctrl MMIO region */
#define EPCTRL_REG_COUNT (0x100 / 4)

/* Maximum number of concurrent outbound mappings */
#define EPCTRL_OB_MAP_MAX 16

#define TYPE_PCIE_EP_CTRL   "pcie-ep-ctrl"
OBJECT_DECLARE_SIMPLE_TYPE(PCIeEPCtrlState, PCIE_EP_CTRL)

/* One active outbound mapping: an alias into system RAM added to ob_mr. */
typedef struct EPCtrlObMap {
    MemoryRegion *alias; /* NULL when the slot is free */
    uint64_t win_off; /* byte offset within the outbound window */
} EPCtrlObMap;

struct PCIeEPCtrlState {
    SysBusDevice parent_obj;

    /* ctrl MMIO register file */
    MemoryRegion ctrl_mr;
    /* outbound DMA window (container of per-mapping aliases) */
    MemoryRegion ob_mr;

    /* Properties */
    uint64_t ob_size;
    char    *target_bus;   /* id of the RC Root Port to hotplug the EP onto */

    /*
     * Absolute CPU address where the machine mapped the outbound window.
     * Set after placement (the arm virt platform bus assigns it), used to
     * translate guest-programmed addresses into window offsets.
     */
    uint64_t ob_base;

    /* Active outbound mappings */
    EPCtrlObMap ob_map[EPCTRL_OB_MAP_MAX];

    /* The hotplugged PCI Endpoint, NULL until CMD_START */
    DeviceState *endpoint;
    QEMUBH      *link_bh;

    /* BAR configuration tracked as the EP driver programs it */
    uint64_t bar_phys[EPCTRL_MAX_BARS];
    uint64_t bar_size[EPCTRL_MAX_BARS];
    uint32_t bar_flags[EPCTRL_MAX_BARS];

    bool started; /* set when CMD_START has been issued (not migrated) */

    /* Register state */
    uint32_t regs[EPCTRL_REG_COUNT];
};

#endif /* HW_MISC_PCIE_EP_CTRL_H */
