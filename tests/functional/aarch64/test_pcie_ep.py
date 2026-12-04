#!/usr/bin/env python3
#
# Functional test for the emulated PCIe Endpoint Controller and Function
# based on tests/functional/aarch64/test_device_passthrough.py
#
# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
#
# Author: Manivannan Sadhasivam <manivannan.sadhasivam@oss.qualcomm.com>
#
# SPDX-License-Identifier: GPL-2.0-or-later

from os.path import join

from qemu_test import LinuxKernelTest, Asset
from qemu_test import exec_command_and_wait_for_pattern


class Aarch64PcieEndpoint(LinuxKernelTest):

    # The Endpoint Controller driver this device is programmed by is not
    # upstream yet, so the guest kernel is a custom build. Both the kernel and
    # the root filesystem are produced by:
    #
    #   https://github.com/Mani-Sadhasivam/qemu-ep-artifacts
    #   $ ./build.sh
    ASSET_PCIE_EP_STACK = Asset(
        ('https://github.com/Mani-Sadhasivam/qemu-ep-artifacts/'
         'releases/download/build/pcie-ep-stack.tar.xz'),
        'f0848c460538116dfe6058854be801077c6940ccaf849629c7d4b9f5d9e70598')

    # Subtests that cannot pass in this environment are excluded so that the
    # run is deterministic:
    #
    #   BAR_SUBRANGE_TEST  needs BAR write sizes the test function does not
    #                      accept for every BAR
    #   LEGACY_IRQ_TEST    INTx is not routed on the virt machine
    #   MSIX_TEST          the controller does not implement MSI-X
    #   DOORBELL_TEST      the controller does not implement a doorbell
    #   DMA variant        DMA engine is not emulated
    #
    # MSI_TEST is left in and reports as skipped, because only one MSI
    # interrupt is configured below.
    SELFTEST_FILTER = ('-T BAR_SUBRANGE_TEST -T LEGACY_IRQ_TEST'
                       ' -T MSIX_TEST -T DOORBELL_TEST -V dma')

    # Six BAR tests, the consecutive BAR test and the three memcpy transfers
    # pass. MSI_TEST is skipped because it wants a second MSI vector.
    SELFTEST_RESULT = 'Totals: pass:10 fail:0 xfail:0 xpass:0 skip:1 error:0'

    def test_pcie_ep(self):
        self.set_machine('virt')
        self.require_accelerator('tcg')
        self.require_device('pcie-ep-ctrl')

        self.archive_extract(self.ASSET_PCIE_EP_STACK, format='tar')
        stack = self.scratch_file('pcie-ep-stack')

        self.vm.add_args('-cpu', 'cortex-a57')
        self.vm.add_args('-m', '1G')
        self.vm.add_args('-no-reboot')
        # The Root Port the controller hotplugs the Function onto.
        self.vm.add_args('-device', 'pcie-root-port,id=rp0,bus=pcie.0,'
                                    'chassis=1,slot=1,hotplug=on')
        self.vm.add_args('-device', 'pcie-ep-ctrl,target-bus=rp0')
        self.vm.add_args('-append', 'console=ttyAMA0')

        self.launch_kernel(join(stack, 'Image'),
                           initrd=join(stack, 'rootfs.cpio.gz'),
                           wait_for='EP_GUEST_READY')

        prompt = 'ep-sh# '

        # The controller is registered with the Endpoint framework, which
        # names it after its device tree node.
        exec_command_and_wait_for_pattern(
            self, 'ls /sys/kernel/config/pci_ep/controllers', 'pcie-ep')

        # Build a test Function and bind it to the controller.
        for cmd in ('cd /sys/kernel/config/pci_ep',
                    'CTRL=$(ls controllers/ | head -n 1)',
                    'mkdir functions/pci_epf_test/ep0',
                    'echo 0x104c > functions/pci_epf_test/ep0/vendorid',
                    'echo 0xb00d > functions/pci_epf_test/ep0/deviceid',
                    'echo 1 > functions/pci_epf_test/ep0/msi_interrupts',
                    'ln -s functions/pci_epf_test/ep0 controllers/$CTRL/'):
            exec_command_and_wait_for_pattern(self, cmd, prompt)

        # Starting the link hotplugs the Function onto the Root Port.
        exec_command_and_wait_for_pattern(
            self, 'echo 1 > controllers/$CTRL/start', prompt)

        # Wait for the host side of the same kernel to bind its driver.
        exec_command_and_wait_for_pattern(
            self,
            'for i in $(seq 30); do [ -e /dev/pci-endpoint-test.0 ]'
            ' && break; sleep 1; done',
            prompt)

        # Report whether the device node turned up. printf assembles the token
        # so that the shell echoing this command back cannot match it, and a
        # link that never came up fails here instead of timing out the test.
        exec_command_and_wait_for_pattern(
            self,
            "printf 'EP_DEV_%s\\n' $([ -e /dev/pci-endpoint-test.0 ]"
            " && echo READY || echo MISSING)",
            'EP_DEV_READY', 'EP_DEV_MISSING')

        exec_command_and_wait_for_pattern(
            self, 'pci_endpoint_test ' + self.SELFTEST_FILTER,
            self.SELFTEST_RESULT)


if __name__ == '__main__':
    LinuxKernelTest.main()
