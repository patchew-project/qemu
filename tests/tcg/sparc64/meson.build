# SPDX-License-Identifier: GPL-2.0-or-later

if 'qemu-sparc64' in emulators
  tcg_tests += {
    'sparc64-linux-user': {
      'cc': 'sparc64-linux-gnu-gcc',
      'cc_dockerfile': 'debian-all-test-cross',
      'folder': 'sparc64',
      'gdb_arch': 'sparc:v9',
      'qemu': emulators['qemu-sparc64'],
      'tests': [
        {
          'fnadd.c': {
            'cflags': ['-mcpu=niagara3'],
            'qemu_args': ['-cpu', 'Sun-UltraSparc-T2,+vis3'],
          },
        },
      ],
    },
  }
endif
