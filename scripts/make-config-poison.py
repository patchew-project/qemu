#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later

import sys


# These switches are handled separately.
EXCLUDED = (
    b'CONFIG_TCG',
    b'CONFIG_USER_ONLY',
    b'CONFIG_SOFTMMU',
    b'TARGET_NOT_USING_LEGACY_LDST_PHYS_API',
    b'TARGET_NOT_USING_LEGACY_NATIVE_ENDIAN_API',
)


def main():
    define = b'#define '
    identifiers = set()
    for filename in sys.argv[1:]:
        with open(filename, 'rb') as header:
            for line in header:
                if not line.startswith(define):
                    continue
                if any(excluded in line for excluded in EXCLUDED):
                    continue
                definition = line[len(define):].rstrip(b'\r\n')
                identifiers.add(definition.split(b' ', 1)[0])

    for identifier in sorted(identifiers):
        sys.stdout.buffer.write(b'#pragma GCC poison ' + identifier + b'\n')


if __name__ == '__main__':
    main()
