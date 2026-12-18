#!/usr/bin/env python3
#
# Functional test for the SpacemiT K1 MusePi Pro machine
#
# SPDX-License-Identifier: GPL-2.0-or-later

"""Boot pinned SpacemiT QEMU firmware and Linux assets from a GitHub release."""

from shutil import which

from qemu_test import Asset, QemuSystemTest
from qemu_test import exec_command_and_wait_for_pattern
from qemu_test import wait_for_console_pattern


class SpacemitK1Test(QemuSystemTest):
    """Test the QEMU-configured vendor firmware and Linux boot path."""

    ASSET_IMAGES = Asset(
        'https://github.com/processmission/qemu-machine-images/releases/'
        'download/v1.3.0/riscv64-musepi-pro-v1.3.0.tar.zst',
        '08e0aa5b3837370b328dfa44e32f4ad7f34eba9a5c18d311896de8c8f57a6348')

    def test_linux_boot(self):
        if which('zstd') is None:
            self.skipTest('zstd not found in $PATH')
        archive = self.uncompress(self.ASSET_IMAGES)
        self.archive_extract(archive, format='tar')
        self.set_machine('musepi-pro')
        self.vm.add_args('-m', '8G',
                         '-bios', self.scratch_file('images/fw_dynamic.bin'),
                         '-kernel', self.scratch_file('images/Image'),
                         '-initrd', self.scratch_file('images/rootfs.cpio'),
                         '-dtb',
                         self.scratch_file('images/k1-musepi-pro-qemu.dtb'),
                         '-append',
                         'console=ttyS0,115200 '
                         'earlycon=uart8250,mmio32,0xd4017000,115200 '
                         'rdinit=/init',
                         '-no-reboot')
        self.vm.set_console()
        self.vm.launch()

        panic = 'Kernel panic - not syncing'
        for pattern in ('OpenSBI v1.3',
                        'Machine model: SpacemiT MusePi Pro',
                        'SBI implementation ID=0x1',
                        'smp: Brought up 1 node, 8 CPUs',
                        'K1 MusePi Pro Linux interactive shell',
                        '~ #'):
            wait_for_console_pattern(self, pattern, panic)

        exec_command_and_wait_for_pattern(self, 'uname -a',
                                         'Linux (none) 7.3.7', panic)


if __name__ == '__main__':
    QemuSystemTest.main()
