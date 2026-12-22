#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later

import sys


# These switches are handled separately.
EXCLUDED = (
    'CONFIG_TCG',
    'CONFIG_USER_ONLY',
    'CONFIG_SOFTMMU',
    'TARGET_NOT_USING_LEGACY_LDST_PHYS_API',
    'TARGET_NOT_USING_LEGACY_NATIVE_ENDIAN_API',
)


def main():
    define = '#define '
    identifiers = set()
    for filename in sys.argv[1:]:
        with open(filename, 'r', encoding='utf-8') as header:
            for line in header:
                if not line.startswith(define):
                    continue
                if any(excluded in line for excluded in EXCLUDED):
                    continue
                definition = line[len(define):].rstrip('\n')
                identifiers.add(definition.split(' ', 1)[0])

    for identifier in sorted(identifiers):
        print(f'#pragma GCC poison {identifier}')


if __name__ == '__main__':
    main()
