/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * PCIe Endpoint Function device definitions.
 */

#ifndef HW_PCI_PCIE_EP_GENERIC_H
#define HW_PCI_PCIE_EP_GENERIC_H

#include "hw/pci/pci.h"
#include "hw/core/qdev.h"

#define TYPE_PCIE_EP_ENDPOINT "pcie-ep-generic"

/*
 * IRQ type codes written by the EP driver to the controller's IRQ_TYPE
 * register. They match PCI_IRQ_INTX / _MSI / _MSIX in include/linux/pci.h.
 */
#define PCIE_EP_IRQ_INTX    1
#define PCIE_EP_IRQ_MSI     2
#define PCIE_EP_IRQ_MSIX    4

typedef struct PCIeEPBarConfig {
    bool enabled;
    uint64_t phys; /* guest-RAM address the BAR aliases */
    uint64_t size;
    uint32_t flags; /* PCI_BASE_ADDRESS_* flags */
} PCIeEPBarConfig;

typedef struct PCIeEPConfig {
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t subsys_vendor_id;
    uint16_t subsys_id;
    uint8_t base_class;
    uint8_t sub_class;
    uint8_t progif;
    uint8_t rev_id;
    uint8_t interrupt_pin;

    PCIeEPBarConfig bar[PCI_STD_NUM_BARS];

    uint8_t num_msi;
} PCIeEPConfig;

typedef struct PCIeEPMsiState {
    uint32_t msi_vectors;    /* 0 if MSI not enabled by the RC */
    uint32_t msi_addr_lo;
    uint32_t msi_addr_hi;
    uint32_t msi_data;
} PCIeEPMsiState;

/* Set the Endpoint config configured by the EP guest */
void pcie_ep_endpoint_set_config(DeviceState *dev,
                                 const PCIeEPConfig *cfg);

/* Deliver an interrupt (type = PCIE_EP_IRQ_*) from the Function to the RC */
void pcie_ep_endpoint_raise_irq(DeviceState *dev, uint32_t irq_type,
                                uint32_t irq_num);

/* Read the live MSI negotiation state for the readback registers */
void pcie_ep_endpoint_get_msi_state(DeviceState *dev, PCIeEPMsiState *out);

#endif /* HW_PCI_PCIE_EP_GENERIC_H */
