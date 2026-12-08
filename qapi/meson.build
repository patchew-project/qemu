util_ss.add(files(
  'opts-visitor.c',
  'qapi-clone-visitor.c',
  'qapi-dealloc-visitor.c',
  'qapi-forward-visitor.c',
  'qapi-util.c',
  'qapi-visit-core.c',
  'qobject-input-visitor.c',
  'qobject-output-visitor.c',
  'string-input-visitor.c',
  'string-output-visitor.c',
))
if have_system
  util_ss.add(files('qapi-type-helpers.c'))
endif
if have_system or have_tools or have_ga
  util_ss.add(files(
    'qmp-dispatch.c',
    'qmp-event.c',
    'qmp-registry.c',
  ))
endif

qapi_all_modules = [
  'accelerator',
  'acpi',
  'acpi-hest',
  'audio',
  'authz',
  'block',
  'block-core',
  'block-export',
  'char',
  'common',
  'compat',
  'control',
  'crypto',
  'cryptodev',
  'cxl',
  'dump',
  'ebpf',
  'error',
  'introspect',
  'job',
  'machine',
  'machine-common',
  'machine-s390x',
  'migration',
  'misc',
  'misc-arm',
  'misc-i386',
  'net',
  'pci',
  'pragma',
  'qdev',
  'qom',
  'replay',
  'rocker',
  'run-state',
  'sockets',
  'stats',
  'tpm',
  'trace',
  'transaction',
  'uefi',
  'ui',
  'vfio',
  'virtio',
  'yank',
]

qapi_nonmodule_outputs = [
  'qapi-features.c', 'qapi-features.h',
  'qapi-introspect.c', 'qapi-introspect.h',
  'qapi-type-infos.c', 'qapi-type-infos.h',
  'qapi-types.c', 'qapi-types.h',
  'qapi-visit.h', 'qapi-visit.c',
  'qapi-commands.h', 'qapi-commands.c', 'qapi-commands.trace-events',
  'qapi-init-commands.h', 'qapi-init-commands.c',
  'qapi-init-commands.trace-events',
  'qapi-events.h', 'qapi-events.c',
  'qapi-emit-events.c', 'qapi-emit-events.h',
]

qapi_outputs = qapi_nonmodule_outputs + [
  'qapi-builtin-type-infos.c', 'qapi-builtin-type-infos.h',
  'qapi-builtin-types.c', 'qapi-builtin-visit.c',
  'qapi-builtin-types.h', 'qapi-builtin-visit.h',
]

qapi_inputs = []
foreach module : qapi_all_modules
  qapi_inputs += [ files(module + '.json') ]
  qapi_module_outputs = [
    'qapi-type-infos-@0@.c'.format(module),
    'qapi-type-infos-@0@.h'.format(module),
    'qapi-types-@0@.c'.format(module),
    'qapi-types-@0@.h'.format(module),
    'qapi-visit-@0@.c'.format(module),
    'qapi-visit-@0@.h'.format(module),
    'qapi-events-@0@.c'.format(module),
    'qapi-events-@0@.h'.format(module),
    'qapi-commands-@0@.c'.format(module),
    'qapi-commands-@0@.h'.format(module),
    'qapi-commands-@0@.trace-events'.format(module),
  ]
  qapi_outputs += qapi_module_outputs
endforeach

qapi_files = custom_target('shared QAPI source files',
  output: qapi_outputs,
  input: [ files('qapi-schema.json') ],
  command: [ qapi_gen, '-o', 'qapi', '-b', '@INPUT0@' ],
  depend_files: [ qapi_inputs, qapi_gen_depends ])

i = 0
foreach output : qapi_outputs
  if output.endswith('.h')
    genh += qapi_files[i]
  endif
  if output.endswith('.trace-events')
    qapi_trace_events += qapi_files[i]
  endif
  if output.endswith('.c')
    util_ss.add(qapi_files[i])
  endif
  i = i + 1
endforeach
