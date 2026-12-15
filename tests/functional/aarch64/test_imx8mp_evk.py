#!/usr/bin/env python3
#
# Functional tests that boot a Linux kernel on the iMX8MP-EVK
# machine, tests SD and PCIe (storage and networking)
#
# SPDX-License-Identifier: GPL-2.0-or-later

from qemu_test import (
    LinuxKernelTest,
    Asset,
    exec_command_and_wait_for_pattern,
    skipIfMissingCommands,
)


class Imx8mpEvkMachine(LinuxKernelTest):

    ASSET_KERNEL = Asset(
        'https://storage.tuxboot.com/kernels/20261110/6.18.54/arm64/Image.gz',
        'e297f12682af7e88735a0aae38e6fbd137192b516ab5f0fc1a81c4bcc3992e80')
    ASSET_DTB = Asset(
        'https://storage.tuxboot.com/kernels/20261110/6.18.54/arm64/dtbs/freescale/imx8mp-evk.dtb',
        '705508513473bce9bf2b5a742cd186f4f792eb5cf5672ed939ee39e19169b8e5')
    ASSET_ROOTFS_EXT4 = Asset(
        'https://storage.tuxboot.com/buildroot/20241119/arm64/rootfs.ext4.zst',
        'a1acaaae2068df4648d04ff75f532aaa8c5edcd6b936122b6f0db4848a07b465')

    @skipIfMissingCommands('zstd')
    def setUp(self):
        super().setUp()

        self.kernel_path = self.uncompress(self.ASSET_KERNEL)
        self.dtb_path = self.ASSET_DTB.fetch()
        self.rootfs_path = self.uncompress(self.ASSET_ROOTFS_EXT4)

    def test_aarch64_imx8mp_evk_usdhc(self):
        self.require_accelerator("tcg")
        self.set_machine('imx8mp-evk')
        self.vm.set_console(console_index=1)
        self.vm.add_args('-kernel', self.kernel_path,
                         '-dtb', self.dtb_path,
                         '-append', 'root=/dev/mmcblk2 init=/bin/sh',
                         '-drive', f'file={self.rootfs_path},if=sd,bus=2,'
                                    'format=raw,id=mmcblk2,snapshot=on')

        self.vm.launch()
        self.wait_for_console_pattern('mmc2: new high speed SD card at address')
        self.wait_for_console_pattern('EXT4-fs (mmcblk2): mounted filesystem')
        self.wait_for_console_pattern('sh-5.2#')

    def test_aarch64_imx8mp_evk_pcie_virtio_blk(self):
        self.require_accelerator("tcg")
        self.set_machine('imx8mp-evk')
        self.require_device("virtio-blk-pci")
        self.vm.set_console(console_index=1)
        self.vm.add_args('-kernel', self.kernel_path,
                         '-dtb', self.dtb_path,
                         '-append', 'root=/dev/vda init=/bin/sh',
                         '-drive', f'file={self.rootfs_path},if=none,'
                                    'format=raw,id=virtio0,snapshot=on',
                         '-device',
                         'virtio-blk-pci,drive=virtio0,iommu_platform=on'
                         )

        self.vm.launch()
        self.wait_for_console_pattern('virtio_blk virtio0: [vda]')
        self.wait_for_console_pattern('EXT4-fs (vda): mounted filesystem')
        self.wait_for_console_pattern('sh-5.2#')

    def test_aarch64_imx8mp_evk_pcie_e1000(self):
        self.require_accelerator("tcg")
        self.require_netdev("user")
        self.require_device("e1000")
        self.set_machine('imx8mp-evk')
        self.vm.set_console(console_index=1)
        self.vm.add_args('-kernel', self.kernel_path,
                         '-dtb', self.dtb_path,
                         '-append', 'root=/dev/mmcblk2 init=/bin/sh',
                         '-drive', f'file={self.rootfs_path},if=sd,bus=2,'
                                    'format=raw,id=mmcblk2,snapshot=on',
                         '-device', 'e1000,netdev=n0',
                         '-netdev', 'user,id=n0')

        self.vm.launch()
        self.wait_for_console_pattern('e1000 0000:01:00.0 eth1:')
        self.wait_for_console_pattern('sh-5.2#')
        exec_command_and_wait_for_pattern(self,
                                          "ip link set eth1 up", "#")
        exec_command_and_wait_for_pattern(self,
                                          "ip addr add 10.0.2.15/24 dev eth1",
                                          "#")
        exec_command_and_wait_for_pattern(self,
                                          "ping -c 3 10.0.2.2",
                                          "64 bytes from 10.0.2.2")

if __name__ == '__main__':
    LinuxKernelTest.main()
