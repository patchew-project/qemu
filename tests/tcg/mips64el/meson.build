subdir('system')

tests = tcg_tests_mips64

tests += {
  'loongson-insns.c': {
    'cflags': ['-march=loongson3a'],
    'qemu_args': ['-cpu', 'Loongson-3A1000'],
    'protocol': 'tap',
  },
}

if 'qemu-mips64el' in emulators
  tcg_tests += {
    'mips64el-linux-user': {
      'cc': 'mips64el-linux-gnuabi64-gcc',
      'cc_dockerfile': 'debian-all-test-cross',
      'folder': 'mips64el',
      'gdb_arch': 'mips64el',
      'qemu': emulators['qemu-mips64el'],
      'tests': tests,
    }
  }

  tcg_tests += {
    'mips64r6el-linux-user': {
      'cc': 'mipsisa64r6el-linux-gnuabi64-gcc',
      'cc_dockerfile': 'debian-all-test-cross',
      'folder': 'mips64el',
      'gdb_arch': 'mips64el',
      'qemu': emulators['qemu-mips64el'],
      'tests': tcg_tests_mips64r6,
    }
  }
endif
