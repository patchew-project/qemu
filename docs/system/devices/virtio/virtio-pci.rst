..
   SPDX-License-Identifier: GPL-2.0-or-later

.. _virtio_pci:

VirtIO PCI
==========

This document explains the setup and usage of the additional pci
properties for virtio devices.

PCI Express Device Serial Number
--------------------------------

The ``pci-express-device-serial-number`` property sets the 64-bit
Device Serial Number reported by a virtio-pci endpoint attached
behind a PCI Express port. Assign a unique value to each endpoint
and keep it when moving the endpoint to a different PCI address.

The capability is omitted when the property is unset, set to ``0``,
or set to ``0xffffffffffffffff``.

The following example assigns a serial number to a virtio-scsi
controller behind a PCI Express root port on Q35.

.. code-block:: shell

   serial_opt=pci-express-device-serial-number=0x52540012020100a1

   qemu-system-x86_64 -machine q35 \
       -device pcie-root-port,id=rp0,bus=pcie.0,chassis=1 \
       -device virtio-scsi-pci-non-transitional,bus=rp0,"$serial_opt"
