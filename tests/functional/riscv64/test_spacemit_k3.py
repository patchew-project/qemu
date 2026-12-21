#!/usr/bin/env python3
#
# Functional tests for the Spacemit K3 machine that test
# boot media, linux boot and the UFS controller
#
# Copyright 2026 Tenstorrent
#
# Authors:
#   Anirudh Srinivasan
# SPDX-License-Identifier: GPL-2.0-or-later

from qemu_test import Asset, QemuSystemTest
from qemu_test import wait_for_console_pattern
from qemu_test import exec_command_and_wait_for_pattern
import os


class SpacemitK3Machine(QemuSystemTest):
    timeout = 180

    ASSET_NOR = Asset(
        "https://github.com/asrinivasanTT/k3-firmware-images/releases/download/v0.0.1/nor.img",
        "fec3889477304369047853a2d8a86c2104b4ee9314c810bbff738276756101b9",
    )
    ASSET_SD = Asset(
        "https://github.com/asrinivasanTT/k3-firmware-images/releases/download/v0.0.1/sd.img",
        "2bc4f2623a22fa63241ec7a9486e381484028c7d18e1ca7a58a1df1ff7e03050",
    )
    ASSET_UFS = Asset(
        "https://github.com/asrinivasanTT/k3-firmware-images/releases/download/v0.0.1/ufs.img",
        "5d31fb66468c77a8301b826b1a09c111cc6e59738b2345bbc2dbf450ad8eca01",
    )
    # Update Kernel and DTB to use tuxboot kernels once a newer version is
    # available there
    ASSET_KERNEL = Asset(
        "https://github.com/asrinivasanTT/k3-firmware-images/releases/download/v0.0.1/Image",
        "15afb7dec149320352a5bb5e4c6cc038f413a68f658634f501f8d17490f1f615",
    )
    ASSET_DTB = Asset(
        "https://github.com/asrinivasanTT/k3-firmware-images/releases/download/v0.0.1/k3-pico-itx.dtb",
        "44dfd45e10c42e87326654a5b3b1704da82b32bc9d93514da8b719f8859249a6",
    )
    ASSET_ROOTFS = Asset(
        "https://storage.kernelci.org/images/rootfs/buildroot/buildroot-baseline/20260915.0/riscv/rootfs.cpio.gz",
        "6c5716ac36b3bc60bcb9d933c1743c3382dde0d3b45a362776172095a4d4ffc9",
    )

    NOR_DRIVE = "if=mtd,format=raw,snapshot=on"
    SD_DRIVE = "if=sd,format=raw,index=0,snapshot=on"

    def boot_linux(self, firmware_drive):
        """
        Boot the firmware stack (U-Boot SPL, OpenSBI, U-Boot) from specified
        boot media and then boot into Linux that has been sideloaded into
        memory.
        """
        self.set_machine("spacemit-k3")
        self.vm.set_console()
        kernel_path = self.ASSET_KERNEL.fetch()
        dtb_path = self.ASSET_DTB.fetch()
        initrd_path = self.ASSET_ROOTFS.fetch()
        initrd_size = os.path.getsize(initrd_path)

        self.vm.add_args(
            "-drive",
            firmware_drive,
            "-device",
            f"loader,file={kernel_path},addr=0x180000000",
            "-device",
            f"loader,file={dtb_path},addr=0x160000000",
            "-device",
            f"loader,file={initrd_path},addr=0x170000000",
        )
        self.vm.launch()

        wait_for_console_pattern(self, "U-Boot SPL")
        wait_for_console_pattern(self, "OpenSBI")
        wait_for_console_pattern(self, "U-Boot 2022")
        wait_for_console_pattern(self, "=>")

        exec_command_and_wait_for_pattern(
            self, 'setenv bootargs "earlycon=sbi console=ttyS0,115200"', "=>"
        )
        exec_command_and_wait_for_pattern(
            self,
            f"booti 0x180000000 0x170000000:{initrd_size:#x} 0x160000000",
            "Starting kernel",
        )
        wait_for_console_pattern(self, "Linux version")
        wait_for_console_pattern(self, "smp: Brought up 1 node, 8 CPUs")
        wait_for_console_pattern(self, "Run /init")
        wait_for_console_pattern(self, "~ #")

    def scan_ufs(self, firmware_drive):
        """
        Boot the firmware stack from the specified boot media up till U-Boot,
        attach a UFS image, and verify that U-Boot can scan the UFS controller
        and list the ext4 partition contents.
        """
        self.set_machine("spacemit-k3")
        self.vm.set_console()
        ufs_path = self.ASSET_UFS.fetch()

        self.vm.add_args(
            "-drive",
            firmware_drive,
            "-drive",
            f"file={ufs_path},if=scsi,format=raw,snapshot=on",
        )
        self.vm.launch()

        wait_for_console_pattern(self, "U-Boot SPL")
        wait_for_console_pattern(self, "OpenSBI")
        wait_for_console_pattern(self, "U-Boot 2022")
        wait_for_console_pattern(self, "=>")

        exec_command_and_wait_for_pattern(self, "scsi scan", "=>")

        exec_command_and_wait_for_pattern(self, "ext4ls scsi 0:1 /",
                                          "hello.txt")

    def test_spacemit_k3_nor_linux(self):
        nor_path = self.ASSET_NOR.fetch()
        self.boot_linux(f"file={nor_path},{self.NOR_DRIVE}")

    def test_spacemit_k3_sd_linux(self):
        sd_path = self.ASSET_SD.fetch()
        self.boot_linux(f"file={sd_path},{self.SD_DRIVE}")

    def test_spacemit_k3_nor_ufs(self):
        nor_path = self.ASSET_NOR.fetch()
        self.scan_ufs(f"file={nor_path},{self.NOR_DRIVE}")

    def test_spacemit_k3_sd_ufs(self):
        sd_path = self.ASSET_SD.fetch()
        self.scan_ufs(f"file={sd_path},{self.SD_DRIVE}")


if __name__ == "__main__":
    QemuSystemTest.main()
