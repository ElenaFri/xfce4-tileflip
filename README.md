# xfce4-tileflip

[![Coverage](https://codecov.io/gh/ElenaFri/xfce4-tileflip/branch/main/graph/badge.svg)](https://codecov.io/gh/ElenaFri/xfce4-tileflip)

> WIP

A lightweight native XFCE panel plugin for dynamic window tiling.

Toggle between free-form and tiled layouts. Windows are automatically arranged, integrated, moved and resized while preserving an easy way back to the original layout.

Written in C; no Python or background desktop framework.

---

## Status

**Milestone 1 — plugin skeleton (done).** The plugin registers with the XFCE
panel, shows a compact clickable toggle button, keeps an internal ON/OFF state,
swaps its icon when toggled and exposes a tooltip describing the current mode.

**Milestone 2 — window discovery (done).** An event-driven layer tracks the
tiling-candidate windows of the current screen: window ID, title, geometry,
minimized/maximized state, workspace and window type, with unsuitable windows
(desktop, docks, panels, dialogs, …) filtered out. Refreshes are driven by
X/EWMH events through libwnck — no polling.

**Milestone 3 — initial tiling engine (done).** Activating the plugin tiles
the eligible windows of the current workspace into a non-overlapping layout
(side by side, 1+2, 2x2 grid, adaptive grid for more), inside the EWMH
workarea (panels excluded). Original geometries and maximized states are
saved before any modification and restored exactly when deactivating.
Everything is applied through EWMH messages honored by Xfwm4.

**Milestone 4 — interactive tiling (done).** While tiled, the user can drag
and resize windows with the mouse; the layout reconciles after each gesture
(boundary lines move for the whole grid, drops swap windows, minimum sizes
and the workarea are enforced) without ever fighting Xfwm4 mid-drag.

## Requirements

Runtime: `xfce4-panel` (>= 4.14), GTK 3 (>= 3.22), X11 / Xfwm4.

Build-time development packages:

| Purpose                 | openSUSE               | Debian/Ubuntu                  | Fedora                      |
| ----------------------- | ---------------------- | ------------------------------ | --------------------------- |
| Panel plugin SDK        | `xfce4-panel-devel`    | `libxfce4panel-2.0-dev`        | `xfce4-panel-devel`         |
| XFCE utilities          | `libxfce4util-devel`   | `libxfce4util-dev`             | `libxfce4util-devel`        |
| Window discovery (EWMH) | `libwnck-devel`        | `libwnck-3-dev`                | `libwnck-devel`             |
| GTK 3                   | `gtk3-devel`           | `libgtk-3-dev`                 | `gtk3-devel`                |
| GLib 2                  | `glib2-devel`          | `libglib2.0-dev`               | `glib2-devel`               |
| Build system            | `meson` `gcc`          | `meson` `ninja-build` `gcc`    | `meson` `ninja-build` `gcc` |

On openSUSE Tumbleweed:

```sh
sudo zypper install xfce4-panel-devel libxfce4util-devel libwnck-devel \
                    gtk3-devel glib2-devel meson gcc
```

## Build

```sh
meson setup build
meson compile -C build
```

## Test

The ON/OFF model is pure, GTK-free C and is covered by unit tests:

```sh
meson test -C build
```

## Coverage

The same tests can be run with coverage instrumentation:

```sh
meson setup build -Db_coverage=true
meson compile -C build
meson test -C build
gcovr --root . --exclude 'tests/' --exclude 'tools/' \
      --exclude 'src/tileflip-plugin.c' \
      --exclude 'src/tileflip-window-list.c' \
      --exclude 'src/tileflip-tiler.c' \
      --html-details build/coverage-html/index.html
```

The report covers the code exercised by the unit tests — the pure core
(`tileflip-state.c`, `tileflip-window.c`, `tileflip-layout.c`). The GTK/panel
wrapper, the discovery layer and the tiling engine are driven by a live
panel/X session and are excluded from the report rather than counted as 0%.
They are exercised by the verification drivers below.

## Window discovery

`src/tileflip-window-list.c` wraps [libwnck](https://gitlab.gnome.org/GNOME/libwnck),
the EWMH introspection library historically used by the XFCE tasklist and
pager. It keeps a list of tiling candidates — windows of type *normal* that
do not set `_NET_WM_STATE_SKIP_TASKLIST` — and refreshes it on X/EWMH
events (opened, closed, geometry, state, workspace, type changed) relayed
through the GLib main loop. It is passive: it never modifies windows.

A diagnostic tool shows what it sees. Run it from a terminal inside your
X session:

```sh
build/tools/tileflip-windows-dump 10   # snapshot, then watch events for 10 s
build/tools/tileflip-windows-dump --watch
```

Example output:

```
  1  0x2b00003 "Terminal" type=normal pos=(0,30) size=815x571 minimized=no maximized=no workspace=3
  2  0x90d970 "Downloads - Thunar" type=normal pos=(647,393) size=871x516 minimized=yes maximized=no workspace=2
8 of 11 X windows tracked (tiling candidates: type=normal; excluded: desktop, docks, panels, …)
```

### Known limitations

- Only `WNCK_WINDOW_NORMAL` windows without skip-tasklist are tracked.
  Dialogs, utilities and toolbars are excluded, even though some could in
  principle be tiled.
- `maximized` is a single boolean (both directions); the EWMH
  maximize-horizontally/vertically distinction is not recorded yet.
- Geometry is the outer (frame) geometry as reported by libwnck, i.e.
  including Xfwm4 decorations.
- Sticky windows (pinned to all workspaces) report `workspace=-1`.
- libwnck obtains its X connection through GDK; the discovery layer opens
  a display if its host has not (a GTK host like the panel always has one).
- X11 only — by design, matching the Xfwm4 target.
- libxfce4windowing (the XFCE 4.20 successor) is not available on the
  Ubuntu release the CI runs on; libwnck remains the portable choice and
  a migration is tracked as future work.

## Tiling engine

Activating the plugin tiles the eligible (non-minimized) windows of the
current workspace; deactivating restores every window to its exact
original geometry and maximized state.

- **Layout** (`src/tileflip-layout.c`, pure, unit-tested): 2 windows side
  by side, 3 windows as one large area plus two stacked, 4 windows as a
  balanced 2x2 grid, 5+ windows as an adaptive grid chosen to minimize
  empty cells while respecting the largest window minimum size
  (from `WM_NORMAL_HINTS`).
- **Engine** (`src/tileflip-tiler.c`): computes the available area from the
  EWMH workarea (`_NET_WORKAREA`, panels excluded), unmaximizes maximized
  windows (waiting for the WM to confirm, so the saved geometry is the true
  pre-maximize floating geometry), then requests each tiled geometry with
  `_NET_MOVERESIZE_WINDOW` via libwnck. Xfwm4 stays fully in charge: no
  window is moved behind its back.
- **Plugin**: the panel button drives the engine on toggle; removing the
  plugin while tiled restores first.

Layouts verified with 2, 3, 4, 5 and 8 windows on an isolated Xvfb display
running a dedicated Xfwm4 (no overlap, nothing beyond the workarea, exact
restore, 5 toggle cycles without drift):

| 2 windows | 4 windows | 8 windows |
| --- | --- | --- |
| ![2 windows tiled](docs/screenshots/tile-2-windows.png) | ![4 windows tiled](docs/screenshots/tile-4-windows.png) | ![8 windows tiled](docs/screenshots/tile-8-windows.png) |

## Interactive tiling

While tiling is active, the engine watches the tiled windows and reconciles
the layout after every user gesture — once the gesture has settled (no
geometry event for ~300 ms), never during a drag:

- **Resizing** a window moves the boundary LINE it lies on, for the whole
  grid: the shrinking side gives space (down to its minimum), the growing
  side takes it. Corner drags move two lines at once. This keeps the
  tiling gapless and non-overlapping whatever the user does.
- **Moving** a window onto another swaps the two; dropping it outside the
  layout snaps it back to its place.
- The user's resize is honored as far as the constraints allow: an edge
  moves less than requested when a neighbour would go below its minimum,
  never more.
- Manual adjustments are kept: the layout is never reset automatically.
- A window the user maximizes or minimizes is left alone; new windows
  opened while tiled are not integrated yet (future milestone).

Verified with 2 to 8 windows on the isolated Xvfb bench (resize redistribution,
swap, snap-back, minimums, bounds, exact restore):

![4 windows after manual adjustments](docs/screenshots/tile-4-interactive.png)

The geometry reconciliation itself is a pure module (`src/tileflip-reconcile.c`)
with line-based semantics, unit-tested at 100%.

Verification drivers (development only, built in `build/tools/`):

```sh
build/tools/tileflip-windows-dump 10        # discovery diagnostic
build/tools/tileflip-tile-demo --cycles 5    # tile -> check -> restore
build/tools/tileflip-interact-demo          # interactive scenario verification
```

### Known limitations

- New windows opened while tiled are not integrated yet (next milestone).
- The layout is computed once per activation; interactive adjustments are
  reconciled as described above, but there is no keyboard-driven resize yet.
- Z-order and keyboard focus are not preserved across tile/restore.
- The unmaximize wait is bounded (~3 s); a window that refuses to
  unmaximize is tiled best-effort with a warning.
- Minimized windows are left completely untouched, in geometry and state.
- Single monitor only (the EWMH workarea of the active desktop is used as
  a single rectangle).

## Continuous integration

GitHub Actions ([`.github/workflows/ci.yml`](.github/workflows/ci.yml)) runs on
every push and pull request: dependency install, meson build, unit tests,
the module-only build path (`-Dtests=false`) and a `gcovr` coverage report
uploaded to Codecov. The `CODECOV_TOKEN` secret is only required for private
repositories. The actions are pinned by full commit SHA (security hardening);
Dependabot (`.github/dependabot.yml`) opens a weekly grouped pull request to
bump them, updating the SHAs and their `# vX.Y.Z` comments.

## Install

The panel only discovers plugins installed under the **same prefix** as the
running `xfce4-panel`. On most distributions that is `/usr` (with a `lib64`
library directory on 64-bit openSUSE/Fedora):

```sh
# openSUSE / Fedora (lib64)
meson setup build --prefix=/usr --libdir=lib64
sudo meson install -C build

# Debian/Ubuntu (multiarch libdir, usually auto-detected)
meson setup build --prefix=/usr
sudo meson install -C build
```

This installs two files:

- `${libdir}/xfce4/panel/plugins/libtileflip.so` — the loadable module
- `${datadir}/xfce4/panel/plugins/tileflip.desktop` — the panel descriptor

### Add it to the panel

1. Right-click the panel → **Panel** → **Add New Items…**
2. Search for **TileFlip** and click **Add**.

Click the button to toggle the mode; the icon and tooltip change accordingly.
If TileFlip does not appear in the list, restart the panel so it rescans the
plugin directory:

```sh
xfce4-panel -r
```

**Important:** after reinstalling the plugin (`sudo meson install`), the panel
keeps the previously loaded module in memory — always restart it:

```sh
sudo meson install -C build && xfce4-panel -r
```

## Project layout

```
.
├── meson.build              # top-level build: deps + install layout
├── meson_options.txt        # -Dtests=true|false
├── src/
│   ├── tileflip-state.{c,h}   # pure ON/OFF model (GLib only)
│   ├── tileflip-window.{c,h}  # pure window record (GLib only)
│   ├── tileflip-layout.{c,h}  # pure layout computation (GLib only)
│   ├── tileflip-reconcile.{c,h} # pure interactive reconciliation (GLib only)
│   ├── tileflip-window-list.{c,h}      # event-driven discovery (libwnck)
│   ├── tileflip-tiler.{c,h}  # tiling engine (EWMH via libwnck/Xlib)
│   └── tileflip-plugin.c    # GTK button + panel glue + registration
├── tools/
│   ├── tileflip-windows-dump.c # diagnostic: list tracked windows
│   ├── tileflip-tile-demo.c    # verification: tile -> check -> restore
│   ├── tileflip-interact-demo.c # verification: interactive gestures
│   └── tileflip-test-window.c  # resizable probe for isolated testing
├── data/
│   └── tileflip.desktop.in  # X-XFCE-PanelPlugin descriptor
└── tests/
    ├── test-state.c         # unit tests for the model
    ├── test-window.c        # unit tests for the window record
    ├── test-layout.c        # unit tests for the layouts
    └── test-reconcile.c     # unit tests for interactive reconciliation
```

The GTK/panel layer (`tileflip-plugin.c`) is intentionally thin and only wires
widgets to the model in `tileflip-state.*`. The discovery layer is likewise
independent of the panel UI. The tiling engine planned for the next milestone
will consume the discovery list and plug into the same model.

## License

GPL-2.0-or-later. See [LICENSE](LICENSE).
