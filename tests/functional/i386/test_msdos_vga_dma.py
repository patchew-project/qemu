#!/usr/bin/env python3
#
# Functional test: floppy DMA into the VGA text window (B800h) on isapc,
# from MS-DOS 6.22 QBasic: "DEF SEG = &HB800" then 'BLOAD "PICTURE.PIC", 0'.
#
# MS-DOS reads the whole sectors of the file straight to the BLOAD address,
# so the ISA DMA controller writes to VGA memory. (FreeDOS does not: it
# reads into a bounce buffer for segments from A000h up.)
#
# MS-DOS is not redistributed: the archive is fetched at test time and
# checked against a pinned hash. Unpacking it needs a 7z tool on the host.
#
# SPDX-License-Identifier: GPL-2.0-or-later

import struct

from qemu_test import QemuSystemTest, Asset
from qemu_test import skipIfMissingCommands, skipUntrustedTest
from qemu_test.archive import find_7z_tool
from qemu_test.display_vga import VgaText
from qemu_test.input_keyboard import keyboard_type_text
from qemu_test.msdos import msdos_boot_floppy

MSDOS_MEMBER = 'Microsoft MS-DOS 6.22 Plus Enhanced Tools (3.5)/Disk1.img'

# Loop forever, so QBasic does not draw over the picture
PROGRAM = (b'DEF SEG = &HB800\r\n'
           b'BLOAD "PICTURE.PIC", 0\r\n'
           b'DO: LOOP\r\n')


def picture_file():
    '''
    A BSAVE format file: a 0FDh identifier, then segment, offset and length
    (little endian words), the data, and a 1Ah end-of-file byte.
    '''
    data = VgaText.colour_bar_cells().ljust(4096, b'\0')
    return struct.pack('<BHHH', 0xFD, 0xB800, 0, len(data)) + data + b'\x1a'


@skipIfMissingCommands('mcopy')
# MS-DOS is a binary from an abandonware archive
@skipUntrustedTest()
class IsaPcMsDosVgaDma(QemuSystemTest):
    '''Boot MS-DOS on isapc, run QBasic, BLOAD a picture into B800h.'''

    # Third-party abandonware site, not redistributed by this repository
    ASSET_MSDOS = Asset(
        ('https://winworldpc.com/download/'
         'c38fc38d-68c2-bbe2-80a6-4b11c3a4c2ac/'
         'from/c39ac2af-c381-c2bf-1b25-11c3a4e284a2'),
        '3e5916663284e39e793ef1dbec61c7893b20ece3a7a2847946f0b6624603d76f')

    def write_file(self, name, content):
        path = self.scratch_file(name)
        with open(path, 'wb') as fobj:
            fobj.write(content)
        return path

    def test_isapc_qbasic_bload_into_b800(self):
        if find_7z_tool() is None:
            self.skipTest('a 7z tool is needed to unpack MS-DOS')
        base = self.archive_extract(self.ASSET_MSDOS, format='7z',
                                    member=MSDOS_MEMBER)
        boot = msdos_boot_floppy(
            self, base, [self.write_file('T.BAS', PROGRAM),
                         self.write_file('PICTURE.PIC', picture_file())])

        self.set_machine('isapc')
        # The default -vga none would leave isapc without an ISA VGA
        self.vm.add_args('-vga', 'std',
                         '-drive', f'file={boot},format=raw,if=floppy,'
                                   'index=0')
        self.vm.launch()

        vga = VgaText(self)
        vga.wait_for_line('A:\\>')
        keyboard_type_text(self.vm, 'QBASIC /RUN T.BAS\n')
        vga.wait_for_colour_bars()


if __name__ == '__main__':
    QemuSystemTest.main()
