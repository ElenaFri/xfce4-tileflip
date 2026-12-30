test_state = executable(
  'test-state',
  'test-state.c',
  dependencies: tileflip_core_dep,
  install: false,
)

test('state', test_state, args: ['--tap'], protocol: 'tap')

test_window = executable(
  'test-window',
  'test-window.c',
  dependencies: tileflip_core_dep,
  install: false,
)

test('window', test_window, args: ['--tap'], protocol: 'tap')

test_layout = executable(
  'test-layout',
  'test-layout.c',
  dependencies: tileflip_core_dep,
  install: false,
)

test('layout', test_layout, args: ['--tap'], protocol: 'tap')

test_layout_branches = executable(
  'test-layout-branches',
  'test-layout-branches.c',
  dependencies: tileflip_core_dep,
  install: false,
)

test('layout-branches', test_layout_branches, args: ['--tap'], protocol: 'tap')

test_reconcile = executable(
  'test-reconcile',
  'test-reconcile.c',
  dependencies: tileflip_core_dep,
  install: false,
)

test('reconcile', test_reconcile, args: ['--tap'], protocol: 'tap')

test_config = executable(
  'test-config',
  'test-config.c',
  dependencies: tileflip_core_dep,
  install: false,
)

test('config', test_config, args: ['--tap'], protocol: 'tap')
