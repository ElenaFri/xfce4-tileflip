test_state = executable(
  'test-state',
  'test-state.c',
  dependencies: tileflip_core_dep,
  install: false,
)

test('state', test_state, args: ['--tap'], protocol: 'tap')
