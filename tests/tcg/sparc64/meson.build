tests = []

tests += tcg_tests['multiarch-linux-user']['tests']

if 'qemu-sparc64' in emulators
  tcg_tests += {
    'sparc64-linux-user': {
      'cc': 'sparc64-linux-gnu-gcc',
      'cc_dockerfile': 'debian-all-test-cross',
      'folder': 'sparc64',
      'gdb_arch': 'sparc64',
      'qemu': emulators['qemu-sparc64'],
      'tests': tests,
    }
  }
endif
