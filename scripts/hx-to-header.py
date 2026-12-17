#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later

import sys


def hxtoh(source):
    in_rst = False
    seen_name = False

    for line in source:
        # The shell reader skipped a final line without a newline.
        if not line.endswith(b'\n'):
            break
        line = line[:-1].removesuffix(b'\r').strip(b' \t')

        if line.startswith(b'HXCOMM'):
            continue
        if line.startswith(b'SRST'):
            if in_rst:
                raise SystemExit('Error: SRST inside another RST')
            seen_name = False
            in_rst = True
            continue
        if line.startswith(b'ERST'):
            if not in_rst:
                raise SystemExit('Error: ERST already outside RST')
            in_rst = False
            continue

        # HMP entries need an intervening documentation block.
        if line.startswith(b'.name'):
            if seen_name:
                raise SystemExit(
                    'Error: Seen another .name, maybe missing docs?'
                )
            seen_name = True
        if not in_rst:
            sys.stdout.buffer.write(line + b'\n')


def main():
    if len(sys.argv) < 3:
        print(f'Usage: {sys.argv[0]} -h FILE', file=sys.stderr)
        return 2

    try:
        with open(sys.argv[2], 'rb') as source:
            if sys.argv[1] != '-h':
                return 1
            hxtoh(source)
    except OSError as error:
        print(f'Error: {error}', file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
