# MS-DOS boot floppy for functional tests.
#
# SPDX-License-Identifier: GPL-2.0-or-later

import shutil
from subprocess import check_call, DEVNULL

AUTOEXEC_BAT = b'@ECHO OFF\r\nPROMPT $P$G\r\n'


def msdos_boot_floppy(test, base_path, paths):
    '''
    Copy the MS-DOS 6.22 setup disk 1 image @base_path, make it boot to a
    bare A:\\> prompt instead of running Setup, and add the host files
    @paths. Return the path of the new image. Needs mtools.
    '''
    boot = test.scratch_file('msdos.img')
    shutil.copyfile(base_path, boot)
    autoexec = test.scratch_file('AUTOEXEC.BAT')
    with open(autoexec, 'wb') as fobj:
        fobj.write(AUTOEXEC_BAT)
    config = test.scratch_file('CONFIG.SYS')
    with open(config, 'wb'):
        pass
    # -o: overwrite the files of the image
    check_call(['mcopy', '-o', '-i', boot, autoexec, config, *paths, '::'],
               stdin=DEVNULL)
    return boot
