# SPDX-License-Identifier: GPL-2.0-or-later

foreach endian, arch : {'big': 'microblaze', 'little': 'microblazeel'}
  if 'qemu-' + arch in emulators
    tcg_tests += {
      arch + '-linux-user': {
        'cc': 'microblaze-linux-musl-gcc',
        'cc_alt': [arch + '-linux-gnu-gcc'],
        'folder': 'microblaze',
        'gdb_arch': 'microblaze',
        'qemu': emulators['qemu-' + arch],
        'tests': [{
          'reverse-load.S': {'cflags': ['-nostdlib', '-m' + endian + '-endian']},
        }],
      },
    }
  endif
endforeach
