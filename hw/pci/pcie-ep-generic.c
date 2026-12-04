/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * PCIe Endpoint Function device (pcie-ep-generic).
 *
 * Created programmatically by pcie-ep-ctrl and hotplugged onto a PCIe Root
 * Port when the EP driver brings the Link up. Its PCI identity, BAR layout
 * and interrupt capabilities come from a PCIeEPConfig handed over
 * before realize. Because it is realised after machine initialisation,
 * dev->hotplugged is true and pcie_cap_slot_plug_cb() fires the PDC interrupt
 * so pciehp on the RC guest enumerates it.
 *
 * Each BAR aliases normal guest RAM at the address the Endpoint Controller
 * programmed (the Function's dma_alloc_coherent buffer), so the RC host and
 * the Endpoint Function share one address space with no copying. The BAR is
 * a small container holding a low-priority RAM alias, so a capability that
 * owns part of a BAR can overlay its own subregions on top.
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/log.h"
#include "hw/pci/pci.h"
#include "hw/pci/pci_device.h"
#include "hw/pci/pcie.h"
#include "hw/pci/msi.h"
#include "hw/pci/pcie-ep-generic.h"
#include "system/address-spaces.h"
#include "migration/vmstate.h"

/* PCIe / MSI capability offsets in the Endpoint's Configuration Space. */
#define EP_PCIE_CAP_OFFSET  0x80
#define EP_MSI_CAP_OFFSET   0x60

OBJECT_DECLARE_SIMPLE_TYPE(PCIeEPState, PCIE_EP_ENDPOINT)

struct PCIeEPState {
    PCIDevice parent_obj;

    PCIeEPConfig cfg;

    MemoryRegion bar_mr[PCI_STD_NUM_BARS];
    MemoryRegion bar_alias[PCI_STD_NUM_BARS];
};

void pcie_ep_endpoint_set_config(DeviceState *dev,
                                 const PCIeEPConfig *cfg)
{
    PCIeEPState *ep = PCIE_EP_ENDPOINT(dev);

    ep->cfg = *cfg;
}

void pcie_ep_endpoint_raise_irq(DeviceState *dev, uint32_t irq_type,
                                uint32_t irq_num)
{
    PCIDevice *pdev = PCI_DEVICE(dev);
    unsigned nr_vectors;
    unsigned vector;

    /* The Endpoint framework numbers interrupts from 1 */
    if (!irq_num) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "pcie-ep-generic: IRQ number 0 is not valid\n");
        return;
    }
    vector = irq_num - 1;

    switch (irq_type) {
    case PCIE_EP_IRQ_INTX:
        pci_set_irq(pdev, 1);
        pci_set_irq(pdev, 0);
        break;
    case PCIE_EP_IRQ_MSI:
        if (!msi_enabled(pdev)) {
            break;
        }
        nr_vectors = msi_nr_vectors_allocated(pdev);
        if (vector >= nr_vectors) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "pcie-ep-generic: MSI %u is beyond the %u vectors "
                          "the RC enabled\n", irq_num, nr_vectors);
            break;
        }
        msi_notify(pdev, vector);
        break;
    case PCIE_EP_IRQ_MSIX:
        qemu_log_mask(LOG_UNIMP, "pcie-ep-generic: MSI-X is not implemented\n");
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "pcie-ep-generic: unknown IRQ type %u\n", irq_type);
        break;
    }
}

void pcie_ep_endpoint_get_msi_state(DeviceState *dev, PCIeEPMsiState *out)
{
    PCIDevice *pdev = PCI_DEVICE(dev);

    memset(out, 0, sizeof(*out));

    if (msi_enabled(pdev) && pdev->msi_cap) {
        uint16_t ctl = pci_get_word(pdev->config + pdev->msi_cap +
                                    PCI_MSI_FLAGS);
        uint8_t mme = (ctl & PCI_MSI_FLAGS_QSIZE) >> 4;
        MSIMessage m = msi_get_message(pdev, 0);

        out->msi_vectors = 1u << mme;
        out->msi_addr_lo = (uint32_t)m.address;
        out->msi_addr_hi = (uint32_t)(m.address >> 32);
        out->msi_data = m.data;
    }
}

static void pcie_ep_endpoint_realize(PCIDevice *pdev, Error **errp)
{
    PCIeEPState *ep = PCIE_EP_ENDPOINT(pdev);
    PCIeEPConfig *cfg = &ep->cfg;
    int i;

    /* Apply PCI identity from the staged Header. */
    pci_config_set_vendor_id(pdev->config, cfg->vendor_id);
    pci_config_set_device_id(pdev->config, cfg->device_id);
    pci_config_set_revision(pdev->config, cfg->rev_id);
    pci_config_set_class(pdev->config, (uint16_t)(cfg->base_class << 8) |
                                                   cfg->sub_class);
    pci_config_set_prog_interface(pdev->config, cfg->progif);
    pci_set_word(pdev->config + PCI_SUBSYSTEM_VENDOR_ID, cfg->subsys_vendor_id);
    pci_set_word(pdev->config + PCI_SUBSYSTEM_ID, cfg->subsys_id);
    pci_config_set_interrupt_pin(pdev->config,
                                 cfg->interrupt_pin ? cfg->interrupt_pin : 1);

    if (pcie_endpoint_cap_init(pdev, EP_PCIE_CAP_OFFSET) < 0) {
        error_setg(errp, "pcie-ep-generic: failed to init PCIe capability");
        return;
    }

    if (cfg->num_msi > 0) {
        if (msi_init(pdev, EP_MSI_CAP_OFFSET, cfg->num_msi,
                     true, false, errp) < 0) {
            goto err_pcie_cap;
        }
    }

    /*
     * BARs alias guest RAM at the controller-programmed address. The alias
     * goes into a container at low priority, leaving room for a capability
     * that owns part of a BAR to overlay its own subregions.
     */
    for (i = 0; i < PCI_STD_NUM_BARS; i++) {
        char name[32];

        if (!cfg->bar[i].enabled || cfg->bar[i].size == 0) {
            continue;
        }

        snprintf(name, sizeof(name), "pcie-ep-bar%d", i);
        memory_region_init(&ep->bar_mr[i], OBJECT(ep), name, cfg->bar[i].size);

        snprintf(name, sizeof(name), "pcie-ep-bar%d-ram", i);
        memory_region_init_alias(&ep->bar_alias[i], OBJECT(ep), name,
                                 get_system_memory(), cfg->bar[i].phys,
                                 cfg->bar[i].size);
        memory_region_add_subregion_overlap(&ep->bar_mr[i], 0,
                                            &ep->bar_alias[i], -1);

        pci_register_bar(pdev, i,
                         cfg->bar[i].flags & (PCI_BASE_ADDRESS_MEM_TYPE_64  |
                                              PCI_BASE_ADDRESS_MEM_PREFETCH |
                                              PCI_BASE_ADDRESS_SPACE),
                         &ep->bar_mr[i]);
    }

    return;

    /*
     * QEMU does not call ->exit on realize failure, so undo the capabilities
     * here. BAR regions are owned by this object and freed on finalise.
     */
err_pcie_cap:
    pcie_cap_exit(pdev);
}

static void pcie_ep_endpoint_exit(PCIDevice *pdev)
{
    msi_uninit(pdev);
    pcie_cap_exit(pdev);
}

/*
 * The Endpoint is created programmatically at runtime and mirrors live EP
 * state, so it is not migratable.
 */
static const VMStateDescription vmstate_pcie_ep_endpoint = {
    .name = "pcie-ep-generic",
    .unmigratable = 1,
};

static void pcie_ep_endpoint_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    PCIDeviceClass *k = PCI_DEVICE_CLASS(oc);

    k->realize = pcie_ep_endpoint_realize;
    k->exit = pcie_ep_endpoint_exit;
    /* Placeholder identity, overwritten in realize() from staged config */
    k->vendor_id = PCI_VENDOR_ID_REDHAT;
    k->device_id = 0x0001;
    k->class_id = PCI_CLASS_OTHERS;

    dc->desc = "PCIe Endpoint Function (dynamically configured)";
    dc->vmsd = &vmstate_pcie_ep_endpoint;
    /*
     * Created programmatically by pcie-ep-ctrl at link-up, not via -device:
     * its PCI identity and BAR layout are only known at runtime.
     */
    dc->user_creatable = false;
}

static const TypeInfo pcie_ep_endpoint_info = {
    .name = TYPE_PCIE_EP_ENDPOINT,
    .parent = TYPE_PCI_DEVICE,
    .instance_size = sizeof(PCIeEPState),
    .class_init = pcie_ep_endpoint_class_init,
    .interfaces = (const InterfaceInfo[]) {
        { INTERFACE_PCIE_DEVICE },
        { }
    },
};

static void pcie_ep_generic_register_types(void)
{
    type_register_static(&pcie_ep_endpoint_info);
}
type_init(pcie_ep_generic_register_types)
