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
  dependencies: [gtk_dep, x11_dep],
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

# One-shot diagnostic: what our EXACT discovery construction sees.
tileflip_wnck_probe = executable(
  'tileflip-wnck-probe',
  'tileflip-wnck-probe.c',
  dependencies: tileflip_discovery_dep,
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

# Reproduction driver: a maximized CSD window (Zed/Brave) tiled must fill
# its slot once its shadow re-appears (no side margins).
tileflip_csdmax_demo = executable(
  'tileflip-csdmax-demo',
  'tileflip-csdmax-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Verification driver: an infeasible chosen arrangement falls back to the
# adaptive layout instead of refusing to tile.
tileflip_fallback_demo = executable(
  'tileflip-fallback-demo',
  'tileflip-fallback-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Reproduction driver: a maximized window in an equal split must get an
# equal slot, not a smaller leftover (the Zed case).
tileflip_maxsplit_demo = executable(
  'tileflip-maxsplit-demo',
  'tileflip-maxsplit-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Verification driver for the "tiling fills the workarea" contract:
# a hint-constrained window keeps its constrained size, the neighbours
# absorb the freed space.
tileflip_fill_demo = executable(
  'tileflip-fill-demo',
  'tileflip-fill-demo.c',
  dependencies: [tileflip_engine_dep, x11_dep],
  install: false,
)

# Verification driver for the edge-case contracts: a lone window fills
# the workarea, the keyboard focus is restored on disable, and a
# WM_TRANSIENT_FOR satellite is excluded like a dialog.
tileflip_edge_demo = executable(
  'tileflip-edge-demo',
  'tileflip-edge-demo.c',
  dependencies: [tileflip_engine_dep, gtk_dep],
  install: false,
)

# Verification driver for the Columns/Rows arrangements (horizontal vs
# vertical), the dialog's layout orientations.
tileflip_orientation_demo = executable(
  'tileflip-orientation-demo',
  'tileflip-orientation-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Verification driver for PER-WORKSPACE orientation (each workspace keeps
# its own horizontal/vertical arrangement, persisted in xfconf).
tileflip_ws_orientation_demo = executable(
  'tileflip-ws-orientation-demo',
  'tileflip-ws-orientation-demo.c',
  dependencies: [tileflip_engine_dep, tileflip_prefs_dep],
  install: false,
)

# Verification driver for the client-side-decoration (CSD) shadow gap:
# a GTK header-bar window keeps its _GTK_FRAME_EXTENTS compensated so the
# visible content fills its slot.
tileflip_csd_demo = executable(
  'tileflip-csd-demo',
  'tileflip-csd-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Verification driver with REAL applications (xfce4-terminal, thunar):
# genuine size hints, the fill-the-workarea contract.
tileflip_realapps_demo = executable(
  'tileflip-realapps-demo',
  'tileflip-realapps-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Verification driver for the workspace & desktop lifecycle: pinned
# (sticky) windows keep their tile, the desktop count can change while
# tiling, a second workspace tiles independently, and migrated windows
# still restore exactly.
tileflip_wslife_demo = executable(
  'tileflip-wslife-demo',
  'tileflip-wslife-demo.c',
  dependencies: [tileflip_engine_dep, gtk_dep],
  install: false,
)

# One-shot diagnostic: walk the X window tree / XTest-click a window.
tileflip_xclick = executable(
  'tileflip-xclick',
  'tileflip-xclick.c',
  dependencies: [x11_dep, xtst_dep],
  install: false,
)

# Screenshot generator for the README (spawns probes, tiles, captures).
tileflip_layout_shot = executable(
  'tileflip-layout-shot',
  'tileflip-layout-shot.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Verification driver for the "Spacing (px)" setting: the space between
# the windows must match the setting, even through the remembered layout.
tileflip_gap_demo = executable(
  'tileflip-gap-demo',
  'tileflip-gap-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Reproduction driver: resizing with a spacing set — the neighbour must
# follow the dragged edge through the gap.
tileflip_gapresize_demo = executable(
  'tileflip-gapresize-demo',
  'tileflip-gapresize-demo.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# Demonstration driver for the README video (floating -> tile -> drag
# -> restore, with pauses).
tileflip_showcase = executable(
  'tileflip-showcase',
  'tileflip-showcase.c',
  dependencies: tileflip_engine_dep,
  install: false,
)

# The demo video driver: floating → tile → drag (cursor follows) →
# restore, with pauses sized for a screen recording.
tileflip_video = executable(
  'tileflip-video',
  'tileflip-video.c',
  dependencies: [tileflip_engine_dep, gtk_dep, x11_dep, xtst_dep],
  install: false,
)

# One-shot diagnostic: animate an edge drag on one window — the cursor
# follows the dragged edge, like a real user (screen recordings).
tileflip_drag = executable(
  'tileflip-drag',
  'tileflip-drag.c',
  dependencies: [gtk_dep, libwnck_dep, x11_dep, xtst_dep],
  install: false,
)

# Reproduction driver: a floating CSD window dragged while tiled, then
# restored — must come back to its exact original geometry.
tileflip_csddrag_demo = executable(
  'tileflip-csddrag-demo',
  'tileflip-csddrag-demo.c',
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
