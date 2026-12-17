#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later

import os
from pathlib import Path
import subprocess
import sys


def git_describe(source_dir):
    if not (Path(source_dir) / '.git').exists():
        return b''

    try:
        result = subprocess.run(
            ['git', 'describe', '--match', 'v*', '--dirty'],
            cwd=source_dir, stdout=subprocess.PIPE, check=False,
        )
    except OSError:
        return b''

    return result.stdout.rstrip(b'\r\n')


def main():
    source_dir, pkgversion, version = sys.argv[1:]
    pkgversion = os.fsencode(pkgversion) or git_describe(source_dir)
    fullversion = os.fsencode(version)
    if pkgversion:
        fullversion += b' (%s)' % pkgversion

    sys.stdout.buffer.write(
        b'#define QEMU_PKGVERSION "%s"\n'
        b'#define QEMU_FULL_VERSION "%s"\n' % (pkgversion, fullversion)
    )


if __name__ == '__main__':
    main()
