/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * QEMU PCIe Endpoint Controller device.
 *
 * Platform device that gives the guest an MMIO register interface for an
 * Endpoint Controller. The Linux pci-ep-generic.c EPC driver binds to it and
 * drives the usual Endpoint framework flow. It writes the PCI Header, sizes
 * the BARs, programs MSI and finally brings the Link up.
 *
 * Everything happens inside a single QEMU instance. When the driver brings
 * the Link up, this controller creates a pcie-ep-generic PCI Function and
 * hotplugs it onto a Root Port named by the "target-bus" property, so the same
 * guest that runs the controller also enumerates the Endpoint as a host. The
 * Endpoint BARs and the outbound DMA window are plain aliases into guest RAM,
 * so both sides share one address space with no copying and no IPC.
 *
 * Register layout matches the PCI_EPC_GEN_* offsets in the Linux kernel driver:
 * drivers/pci/controller/pci-ep-generic.c.
 */

#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/log.h"
#include "qemu/units.h"
#include "qemu/main-loop.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/pcie-ep-ctrl.h"
#include "hw/pci/pci.h"
#include "hw/pci/pci_bus.h"
#include "hw/pci/pci_bridge.h"
#include "hw/pci/pcie-ep-generic.h"
#include "hw/core/hotplug.h"
#include "system/address-spaces.h"
#include "migration/vmstate.h"
#include "qapi/error.h"

/*
 * Register offsets (must match PCI_EPC_GEN_* in pci-ep-generic.c)
 *
 * The register file is a plain scratchpad. Nothing happens until the driver
 * writes an opcode to EPCTRL_CMD, at which point the controller acts on the
 * staged values.
 */

/* Firmware-initialised, read-only from the driver's perspective */
#define EPCTRL_CAPS         0x00
#define   EPCTRL_CAP_INTX               (1u << 0)
#define   EPCTRL_CAP_MSI                (1u << 1)
#define   EPCTRL_CAP_MSIX               (1u << 2)
#define   EPCTRL_CAP_LINKUP_NOTIFY      (1u << 3)
#define   EPCTRL_CAP_DYN_INBOUND_MAP    (1u << 4)
#define   EPCTRL_CAP_SUBRANGE           (1u << 5)
#define EPCTRL_MAX_FUNC                 0x04
#define EPCTRL_LINKUP                   0x08

/* Scratchpad registers staged by the driver */
#define EPCTRL_BAR_NO                   0x10
#define EPCTRL_IRQ_TYPE                 0x14
#define EPCTRL_IRQ_NUM                  0x18
#define EPCTRL_HDR_VID                  0x30
#define EPCTRL_HDR_DID                  0x34
#define EPCTRL_HDR_SVID                 0x38
#define EPCTRL_HDR_SSID                 0x3c
#define EPCTRL_HDR_CLASS                0x40
#define EPCTRL_HDR_REV                  0x44
#define EPCTRL_HDR_INTPIN               0x48
#define EPCTRL_BAR_PHYS_LO              0x50
#define EPCTRL_BAR_PHYS_HI              0x54
#define EPCTRL_BAR_SIZE_LO              0x58
#define EPCTRL_BAR_SIZE_HI              0x5c
#define EPCTRL_BAR_FLAGS                0x60
#define EPCTRL_MAP_PHYS_LO              0x70
#define EPCTRL_MAP_PHYS_HI              0x74
#define EPCTRL_MAP_PCI_LO               0x78
#define EPCTRL_MAP_PCI_HI               0x7c
#define EPCTRL_MAP_SIZE_LO              0x80
#define EPCTRL_MAP_SIZE_HI              0x84
#define EPCTRL_MSI_COUNT                0x90
#define EPCTRL_MSIX_BAR                 0x94
#define EPCTRL_MSIX_OFFSET              0x98
#define EPCTRL_MSI                      0xa0
#define EPCTRL_MSIX                     0xa4
#define EPCTRL_MSI_ADDR_LO              0xb0
#define EPCTRL_MSI_ADDR_HI              0xb4
#define EPCTRL_MSI_DATA                 0xb8

#define EPCTRL_CMD                      0xf0
#define   EPCTRL_CMD_WRITE_HEADER       0x01
#define   EPCTRL_CMD_SET_BAR            0x02
#define   EPCTRL_CMD_CLEAR_BAR          0x03
#define   EPCTRL_CMD_MAP                0x04
#define   EPCTRL_CMD_UNMAP              0x05
#define   EPCTRL_CMD_SET_MSI            0x06
#define   EPCTRL_CMD_SET_MSIX           0x07
#define   EPCTRL_CMD_RAISE_IRQ          0x08
#define   EPCTRL_CMD_START              0x09
#define   EPCTRL_CMD_STOP               0x0a

#define EPCTRL_CTRL_SIZE                0x1000
#define EPCTRL_MSI_VECTORS_MAX          32

/*
 * Capabilities advertised to the driver.
 *
 * TODO: Support EPCTRL_CAP_MSIX
 */
#define EPCTRL_CAPS_ALL  (EPCTRL_CAP_MSI | \
                          EPCTRL_CAP_DYN_INBOUND_MAP | EPCTRL_CAP_SUBRANGE)

static inline uint32_t epctrl_reg_read(PCIeEPCtrlState *s, unsigned off)
{
    return s->regs[off / 4];
}

static inline void epctrl_reg_write(PCIeEPCtrlState *s, unsigned off,
                                     uint32_t val)
{
    s->regs[off / 4] = val;
}

/* Multiple Message Capable can only express a power of two up to 32 */
static uint32_t epctrl_msi_count(PCIeEPCtrlState *s)
{
    uint32_t n = epctrl_reg_read(s, EPCTRL_MSI_COUNT);

    if (n > EPCTRL_MSI_VECTORS_MAX) {
        n = EPCTRL_MSI_VECTORS_MAX;
    }

    return n ? pow2ceil(n) : 0;
}

static void epctrl_ob_unmap_slot(PCIeEPCtrlState *s, int slot)
{
    MemoryRegion *alias = s->ob_map[slot].alias;

    if (!alias) {
        return;
    }

    memory_region_del_subregion(&s->ob_mr, alias);
    object_unparent(OBJECT(alias));
    g_free(alias);
    s->ob_map[slot].alias = NULL;
    s->ob_map[slot].win_off = 0;
}

static void epctrl_ob_map(PCIeEPCtrlState *s, uint64_t win_off,
                          uint64_t pci_addr, uint64_t size)
{
    MemoryRegion *alias;
    char *name;
    int slot = -1;
    int i;

    /* Reuse a slot already mapping this window offset, replacing its alias. */
    for (i = 0; i < EPCTRL_OB_MAP_MAX; i++) {
        if (s->ob_map[i].alias && s->ob_map[i].win_off == win_off) {
            epctrl_ob_unmap_slot(s, i);
            slot = i;
            break;
        }
    }
    /* Otherwise take the first free slot. */
    if (slot < 0) {
        for (i = 0; i < EPCTRL_OB_MAP_MAX; i++) {
            if (!s->ob_map[i].alias) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "pcie-ep-ctrl: outbound map table full\n");
        return;
    }

    alias = g_new0(MemoryRegion, 1);
    name = g_strdup_printf("pcie-ep-ob-map%d", slot);
    memory_region_init_alias(alias, OBJECT(s), name, get_system_memory(),
                             pci_addr, size);
    g_free(name);
    memory_region_add_subregion(&s->ob_mr, win_off, alias);

    s->ob_map[slot].alias = alias;
    s->ob_map[slot].win_off = win_off;
}

static void epctrl_ob_unmap(PCIeEPCtrlState *s, uint64_t win_off)
{
    int i;

    for (i = 0; i < EPCTRL_OB_MAP_MAX; i++) {
        if (s->ob_map[i].alias && s->ob_map[i].win_off == win_off) {
            epctrl_ob_unmap_slot(s, i);
            return;
        }
    }
}

static void epctrl_ob_unmap_all(PCIeEPCtrlState *s)
{
    int i;

    for (i = 0; i < EPCTRL_OB_MAP_MAX; i++) {
        epctrl_ob_unmap_slot(s, i);
    }
}

static PCIBus *epctrl_find_bus(const char *id, Error **errp)
{
    PCIDevice *pdev;

    if (pci_qdev_find_device(id, &pdev) < 0) {
        error_setg(errp, "pcie-ep-ctrl: target-bus '%s' not found", id);
        return NULL;
    }
    if (!object_dynamic_cast(OBJECT(pdev), TYPE_PCI_BRIDGE)) {
        error_setg(errp, "pcie-ep-ctrl: target-bus '%s' is not a PCI bridge",
                   id);
        return NULL;
    }
    return pci_bridge_get_sec_bus(PCI_BRIDGE(pdev));
}

static void epctrl_build_config(PCIeEPCtrlState *s, PCIeEPConfig *cfg)
{
    uint32_t cls = epctrl_reg_read(s, EPCTRL_HDR_CLASS);
    int i;

    memset(cfg, 0, sizeof(*cfg));

    cfg->vendor_id = epctrl_reg_read(s, EPCTRL_HDR_VID);
    cfg->device_id = epctrl_reg_read(s, EPCTRL_HDR_DID);
    cfg->subsys_vendor_id = epctrl_reg_read(s, EPCTRL_HDR_SVID);
    cfg->subsys_id = epctrl_reg_read(s, EPCTRL_HDR_SSID);
    cfg->rev_id = epctrl_reg_read(s, EPCTRL_HDR_REV);
    cfg->interrupt_pin = epctrl_reg_read(s, EPCTRL_HDR_INTPIN);

    cfg->base_class = (cls >> 16) & 0xff;
    cfg->sub_class = (cls >> 8) & 0xff;
    cfg->progif = cls & 0xff;

    for (i = 0; i < EPCTRL_MAX_BARS && i < PCI_STD_NUM_BARS; i++) {
        if (s->bar_size[i] == 0) {
            continue;
        }
        cfg->bar[i].enabled = true;
        cfg->bar[i].phys = s->bar_phys[i];
        cfg->bar[i].size = s->bar_size[i];
        cfg->bar[i].flags = s->bar_flags[i];
    }

    cfg->num_msi = epctrl_msi_count(s);
}

static void epctrl_do_hotplug(PCIeEPCtrlState *s)
{
    PCIeEPConfig cfg;
    Error *local_err = NULL;
    DeviceState *dev;
    PCIBus *bus;

    if (s->endpoint) {
        return;
    }

    bus = epctrl_find_bus(s->target_bus, &local_err);
    if (!bus) {
        error_report_err(local_err);
        return;
    }

    epctrl_build_config(s, &cfg);

    dev = qdev_new(TYPE_PCIE_EP_ENDPOINT);
    dev->hotplugged = true;
    pcie_ep_endpoint_set_config(dev, &cfg);

    if (!qdev_realize_and_unref(dev, &bus->qbus, &local_err)) {
        error_reportf_err(local_err,
                          "pcie-ep-ctrl: endpoint realize failed: ");
        return;
    }

    s->endpoint = dev;
}

static void epctrl_do_unplug(PCIeEPCtrlState *s)
{
    const HotplugHandler *hp;
    Error *local_err = NULL;

    if (!s->endpoint) {
        return;
    }

    hp = qdev_get_hotplug_handler(s->endpoint);
    if (hp) {
        hotplug_handler_unplug_request(hp, s->endpoint, &local_err);
        if (local_err) {
            error_reportf_err(local_err,
                              "pcie-ep-ctrl: endpoint unplug failed: ");
        }
    }

    s->endpoint = NULL;
    epctrl_ob_unmap_all(s);
}

/*
 * Link up/down runs qdev_realize, which must not happen inline from the MMIO
 * write handler, so CMD_START / CMD_STOP schedule this bottom half instead.
 */
static void epctrl_link_bh(void *opaque)
{
    PCIeEPCtrlState *s = opaque;

    if (s->started && !s->endpoint) {
        epctrl_do_hotplug(s);
    } else if (!s->started && s->endpoint) {
        epctrl_do_unplug(s);
    }

    /* Reflect live link state in the read-only LINKUP register */
    epctrl_reg_write(s, EPCTRL_LINKUP, s->endpoint ? 1 : 0);
}

static void epctrl_dispatch_cmd(PCIeEPCtrlState *s, uint32_t cmd)
{
    switch (cmd) {
    case EPCTRL_CMD_WRITE_HEADER:
        /*
         * Header fields are consumed from the register file when the
         * Endpoint is materialised at CMD_START. Nothing to do here.
         */
        break;

    case EPCTRL_CMD_SET_BAR: {
        uint32_t bar_no = epctrl_reg_read(s, EPCTRL_BAR_NO);

        if (bar_no >= EPCTRL_MAX_BARS) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "pcie-ep-ctrl: CMD_SET_BAR bad bar_no %u\n", bar_no);
            break;
        }
        s->bar_phys[bar_no] =
            (uint64_t)epctrl_reg_read(s, EPCTRL_BAR_PHYS_HI) << 32 |
                       epctrl_reg_read(s, EPCTRL_BAR_PHYS_LO);
        s->bar_size[bar_no] =
            (uint64_t)epctrl_reg_read(s, EPCTRL_BAR_SIZE_HI) << 32 |
                       epctrl_reg_read(s, EPCTRL_BAR_SIZE_LO);
        s->bar_flags[bar_no] = epctrl_reg_read(s, EPCTRL_BAR_FLAGS);
        break;
    }

    case EPCTRL_CMD_CLEAR_BAR: {
        uint32_t bar_no = epctrl_reg_read(s, EPCTRL_BAR_NO);

        if (bar_no >= EPCTRL_MAX_BARS) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "pcie-ep-ctrl: CMD_CLEAR_BAR bad bar_no %u\n",
                          bar_no);
            break;
        }
        s->bar_phys[bar_no]  = 0;
        s->bar_size[bar_no]  = 0;
        s->bar_flags[bar_no] = 0;
        break;
    }

    case EPCTRL_CMD_MAP: {
        uint64_t local_phys =
            (uint64_t)epctrl_reg_read(s, EPCTRL_MAP_PHYS_HI) << 32 |
                       epctrl_reg_read(s, EPCTRL_MAP_PHYS_LO);
        uint64_t pci_addr =
            (uint64_t)epctrl_reg_read(s, EPCTRL_MAP_PCI_HI) << 32 |
                       epctrl_reg_read(s, EPCTRL_MAP_PCI_LO);
        uint64_t map_size =
            (uint64_t)epctrl_reg_read(s, EPCTRL_MAP_SIZE_HI) << 32 |
                       epctrl_reg_read(s, EPCTRL_MAP_SIZE_LO);
        uint64_t win_off;

        if (map_size == 0) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "pcie-ep-ctrl: CMD_MAP with zero size\n");
            break;
        }
        if (local_phys < s->ob_base ||
            local_phys >= s->ob_base + s->ob_size) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "pcie-ep-ctrl: outbound map addr 0x%" PRIx64
                          " outside window [0x%" PRIx64 "+0x%" PRIx64 "]\n",
                          local_phys, s->ob_base, s->ob_size);
            break;
        }
        win_off = local_phys - s->ob_base;
        if (map_size > s->ob_size - win_off) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "pcie-ep-ctrl: outbound map [0x%" PRIx64 "+0x%"
                          PRIx64 "] exceeds window [0x%" PRIx64 "+0x%"
                          PRIx64 "]\n",
                          local_phys, map_size, s->ob_base, s->ob_size);
            break;
        }
        epctrl_ob_map(s, win_off, pci_addr, map_size);
        break;
    }

    case EPCTRL_CMD_UNMAP: {
        uint64_t local_phys =
            (uint64_t)epctrl_reg_read(s, EPCTRL_MAP_PHYS_HI) << 32 |
                       epctrl_reg_read(s, EPCTRL_MAP_PHYS_LO);
        uint64_t win_off;

        if (local_phys < s->ob_base ||
            local_phys >= s->ob_base + s->ob_size) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "pcie-ep-ctrl: outbound unmap addr 0x%" PRIx64
                          " outside window [0x%" PRIx64 "+0x%" PRIx64 "]\n",
                          local_phys, s->ob_base, s->ob_size);
            break;
        }
        win_off = local_phys - s->ob_base;
        epctrl_ob_unmap(s, win_off);
        break;
    }

    case EPCTRL_CMD_SET_MSI:
        /*
         * The count is consumed at CMD_START. Seed the negotiated register so
         * a get_msi() before the RC enables MSI returns a plausible count.
         */
        epctrl_reg_write(s, EPCTRL_MSI, epctrl_msi_count(s));
        break;

    case EPCTRL_CMD_SET_MSIX:
        qemu_log_mask(LOG_UNIMP,
                      "pcie-ep-ctrl: MSI-X is not implemented\n");
        break;

    case EPCTRL_CMD_RAISE_IRQ:
        if (s->endpoint) {
            pcie_ep_endpoint_raise_irq(s->endpoint,
                                       epctrl_reg_read(s, EPCTRL_IRQ_TYPE),
                                       epctrl_reg_read(s, EPCTRL_IRQ_NUM));
        }
        break;

    case EPCTRL_CMD_START:
        s->started = true;
        qemu_bh_schedule(s->link_bh);
        break;

    case EPCTRL_CMD_STOP:
        s->started = false;
        qemu_bh_schedule(s->link_bh);
        break;

    default:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "pcie-ep-ctrl: unknown command 0x%"PRIx32"\n", cmd);
        break;
    }
}

static uint64_t pcie_ep_ctrl_read(void *opaque, hwaddr addr, unsigned size)
{
    PCIeEPCtrlState *s = opaque;
    PCIeEPMsiState st;

    if ((addr & 3) || addr / 4 >= EPCTRL_REG_COUNT) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: bad read offset 0x%"HWADDR_PRIx"\n",
                      __func__, addr);
        return 0;
    }

    /*
     * MSI negotiation state is owned by the Endpoint's Configuration Space, so
     * compute it live from the Endpoint when it exists. Before the Endpoint is
     * created (or if the RC has not enabled MSI yet), fall through to the value
     * the MSI_COUNT write seeded.
     */
    if (s->endpoint) {
        pcie_ep_endpoint_get_msi_state(s->endpoint, &st);

        switch (addr) {
        case EPCTRL_MSI:
            if (st.msi_vectors) {
                return st.msi_vectors;
            }
            break;
        case EPCTRL_MSI_ADDR_LO:
            if (st.msi_vectors) {
                return st.msi_addr_lo;
            }
            break;
        case EPCTRL_MSI_ADDR_HI:
            if (st.msi_vectors) {
                return st.msi_addr_hi;
            }
            break;
        case EPCTRL_MSI_DATA:
            if (st.msi_vectors) {
                return st.msi_data;
            }
            break;
        default:
            break;
        }
    }

    return epctrl_reg_read(s, addr);
}

static void pcie_ep_ctrl_write(void *opaque, hwaddr addr, uint64_t value,
                                unsigned size)
{
    PCIeEPCtrlState *s = opaque;

    if ((addr & 3) || addr / 4 >= EPCTRL_REG_COUNT) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: bad write offset 0x%"HWADDR_PRIx"\n",
                      __func__, addr);
        return;
    }

    /* Read-only registers */
    switch (addr) {
    case EPCTRL_CAPS:
    case EPCTRL_MAX_FUNC:
    case EPCTRL_LINKUP:
    case EPCTRL_MSI:
    case EPCTRL_MSIX:
    case EPCTRL_MSI_ADDR_LO:
    case EPCTRL_MSI_ADDR_HI:
    case EPCTRL_MSI_DATA:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: write to read-only register 0x%"HWADDR_PRIx"\n",
                      __func__, addr);
        return;
    }

    if (addr == EPCTRL_CMD) {
        epctrl_dispatch_cmd(s, (uint32_t)value);
        return;
    }

    /* Everything else is plain scratchpad, consumed at CMD_* dispatch time */
    epctrl_reg_write(s, addr, (uint32_t)value);
}

static const MemoryRegionOps pcie_ep_ctrl_ops = {
    .read  = pcie_ep_ctrl_read,
    .write = pcie_ep_ctrl_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static void pcie_ep_ctrl_reset(DeviceState *dev)
{
    PCIeEPCtrlState *s = PCIE_EP_CTRL(dev);

    memset(s->regs, 0, sizeof(s->regs));
    epctrl_reg_write(s, EPCTRL_CAPS, EPCTRL_CAPS_ALL);
    epctrl_reg_write(s, EPCTRL_MAX_FUNC, 1);
}

static void pcie_ep_ctrl_realize(DeviceState *dev, Error **errp)
{
    PCIeEPCtrlState *s = PCIE_EP_CTRL(dev);

    if (!s->target_bus) {
        error_setg(errp, "pcie-ep-ctrl: 'target-bus' property is required");
        return;
    }

    memory_region_init_io(&s->ctrl_mr, OBJECT(s), &pcie_ep_ctrl_ops, s,
                          "pcie-ep-ctrl", EPCTRL_CTRL_SIZE);

    memory_region_init(&s->ob_mr, OBJECT(s), "pcie-ep-ob", s->ob_size);

    epctrl_reg_write(s, EPCTRL_CAPS, EPCTRL_CAPS_ALL);
    epctrl_reg_write(s, EPCTRL_MAX_FUNC, 1);

    s->link_bh = qemu_bh_new_guarded(epctrl_link_bh, s,
                                     &dev->mem_reentrancy_guard);
}

static void pcie_ep_ctrl_unrealize(DeviceState *dev)
{
    PCIeEPCtrlState *s = PCIE_EP_CTRL(dev);

    epctrl_ob_unmap_all(s);
    if (s->link_bh) {
        qemu_bh_delete(s->link_bh);
        s->link_bh = NULL;
    }
}

static void pcie_ep_ctrl_instance_init(Object *obj)
{
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);
    PCIeEPCtrlState *s = PCIE_EP_CTRL(obj);

    sysbus_init_mmio(sbd, &s->ctrl_mr);
    sysbus_init_mmio(sbd, &s->ob_mr);
}

/*
 * The controller mirrors live Endpoint state that is built at runtime, so it
 * is not migratable.
 */
static const VMStateDescription vmstate_pcie_ep_ctrl = {
    .name = "pcie-ep-ctrl",
    .unmigratable = 1,
};

static const Property pcie_ep_ctrl_props[] = {
    DEFINE_PROP_UINT64("outbound-size", PCIeEPCtrlState, ob_size, 16 * MiB),
    DEFINE_PROP_STRING("target-bus", PCIeEPCtrlState, target_bus),
};

static void pcie_ep_ctrl_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    set_bit(DEVICE_CATEGORY_MISC, dc->categories);
    dc->realize = pcie_ep_ctrl_realize;
    dc->unrealize = pcie_ep_ctrl_unrealize;
    dc->vmsd = &vmstate_pcie_ep_ctrl;
    dc->user_creatable = true;
    device_class_set_legacy_reset(dc, pcie_ep_ctrl_reset);
    device_class_set_props(dc, pcie_ep_ctrl_props);
}

static const TypeInfo pcie_ep_ctrl_info = {
    .name = TYPE_PCIE_EP_CTRL,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(PCIeEPCtrlState),
    .instance_init = pcie_ep_ctrl_instance_init,
    .class_init = pcie_ep_ctrl_class_init,
};

static void pcie_ep_ctrl_register_types(void)
{
    type_register_static(&pcie_ep_ctrl_info);
}
type_init(pcie_ep_ctrl_register_types)
