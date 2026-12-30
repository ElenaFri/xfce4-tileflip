# Diagnostic tool for the window discovery layer. Development only:
# not installed, run it from the build directory inside an X session.
tileflip_windows_dump = executable(
  'tileflip-windows-dump',
  'tileflip-windows-dump.c',
  dependencies: tileflip_discovery_dep,
  install: false,
)

# Verification driver for the tiling engine (tile -> check -> restore).
tileflip_tile_demo = executable(
  'tileflip-tile-demo',
  'tileflip-tile-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Resizable probe window for verification on an isolated display.
tileflip_test_window = executable(
  'tileflip-test-window',
  'tileflip-test-window.c',
  dependencies: gtk_dep,
  install: false,
)

# Verification driver for interactive tiling (resize / move / snap-back).
tileflip_interact_demo = executable(
  'tileflip-interact-demo',
  'tileflip-interact-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Verification driver for the automatic window lifecycle (open / close /
# minimize / workspace moves / fullscreen / workarea changes).
tileflip_flow_demo = executable(
  'tileflip-flow-demo',
  'tileflip-flow-demo.c',
  dependencies: [tileflip_engine_dep, tileflip_prefs_dep],
  install: false,
)

# Verification driver for the configuration system (xfconf round-trip,
# per-workspace preferences, engine application).
tileflip_config_demo = executable(
  'tileflip-config-demo',
  'tileflip-config-demo.c',
  dependencies: [tileflip_engine_dep, tileflip_prefs_dep],
  install: false,
)

# Verification driver for the per-workspace reservation.
tileflip_prefs_demo = executable(
  'tileflip-prefs-demo',
  'tileflip-prefs-demo.c',
  dependencies: [tileflip_engine_dep, tileflip_prefs_dep],
  install: false,
)

# Verification driver: two workspaces tiled independently.
tileflip_multi_demo = executable(
  'tileflip-multi-demo',
  'tileflip-multi-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Verification driver: the layout memory (remembered arrangement).
tileflip_memory_demo = executable(
  'tileflip-memory-demo',
  'tileflip-memory-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# One-shot diagnostics for the xfconf integration. Development only:
# each reproduces one layer of the panel plugin's persistence path.
tileflip_init_probe = executable(
  'tileflip-init-probe',
  'tileflip-init-probe.c',
  dependencies: tileflip_prefs_dep,
  install: false,
)

tileflip_channel_probe = executable(
  'tileflip-channel-probe',
  'tileflip-channel-probe.c',
  dependencies: tileflip_prefs_dep,
  install: false,
)

tileflip_dialog_probe = executable(
  'tileflip-dialog-probe',
  'tileflip-dialog-probe.c',
  link_with: tileflip_dialog_lib,
  dependencies: [tileflip_prefs_dep, gtk_dep, libxfce4panel_dep],
  install: false,
)

# E2E diagnostics for the global shortcut: send a real key press through
# XTest, and detect passive key grabs on the root window.
xtst_dep = dependency('xtst')

# Verification driver for the maximized-window policies (fresh,
# remembered and release paths).
tileflip_maximized_demo = executable(
  'tileflip-maximized-demo',
  'tileflip-maximized-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

tileflip_key = executable(
  'tileflip-key',
  'tileflip-key.c',
  dependencies: [x11_dep, xtst_dep],
  install: false,
)

tileflip_grab_detect = executable(
  'tileflip-grab-detect',
  'tileflip-grab-detect.c',
  dependencies: x11_dep,
  install: false,
)
