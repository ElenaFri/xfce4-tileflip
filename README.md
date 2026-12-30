# TileFlip

[![Coverage](https://codecov.io/gh/ElenaFri/xfce4-tileflip/branch/main/graph/badge.svg)](https://codecov.io/gh/ElenaFri/xfce4-tileflip)

A lightweight native XFCE panel plugin for dynamic window tiling.

<img src="docs/screenshots/bord.png" alt="TileFlip on panel board" width="600">

Click the button: the windows of the current workspace are arranged in a
non-overlapping layout. Click again: every window returns to its exact
original place. While tiled, windows stay fully interactive — resize one and
its neighbours follow, drop one onto another and they swap.

Native C, GTK 3, X11 / Xfwm4. No Python, no background daemon.

## Screenshots

| Tiled: 2 windows | Tiled: 4 windows | Tiled: 8 windows |
| --- | --- | --- |
| ![2 windows tiled](docs/screenshots/tile-2-windows.png) | ![4 windows tiled](docs/screenshots/tile-4-windows.png) | ![8 windows tiled](docs/screenshots/tile-8-windows.png) |

| After manual adjustments (resized, swapped) |
| --- |
| ![4 windows after manual adjustments](docs/screenshots/tile-4-interactive.png) |

## Requirements

Runtime: `xfce4-panel` >= 4.14, GTK 3 >= 3.22, X11 with Xfwm4.

Build-time development packages (pick the names for your distribution):

| Purpose          | openSUSE             | Debian/Ubuntu               | Fedora              |
| ---------------- | -------------------- | ---------------------------- | ------------------- |
| Panel plugin SDK | `xfce4-panel-devel`  | `libxfce4panel-2.0-dev`      | `xfce4-panel-devel` |
| XFCE utilities   | `libxfce4util-devel` | `libxfce4util-dev`           | `libxfce4util-devel` |
| Configuration    | `libxfconf-devel`    | `libxfconf-0-dev`            | `xfconf-devel`      |
| Window discovery | `libwnck-devel`      | `libwnck-3-dev`              | `libwnck-devel`     |
| GTK 3            | `gtk3-devel`         | `libgtk-3-dev`               | `gtk3-devel`        |
| GLib 2           | `glib2-devel`        | `libglib2.0-dev`             | `glib2-devel`       |
| Build system     | `meson` `gcc`        | `meson` `ninja-build` `gcc`  | `meson` `gcc`       |

## Build

```sh
meson setup build
meson compile -C build
meson test -C build
```

## Install

The panel only discovers plugins installed under the **same prefix** as the
running `xfce4-panel` — on most distributions, `/usr`. Pass `--libdir=lib64`
if your distribution keeps 64-bit libraries there.

```sh
meson setup build --prefix=/usr --libdir=lib64   # adjust libdir to your distro
sudo meson install -C build
xfce4-panel -r
```

This installs two files — the loadable module
`${libdir}/xfce4/panel/plugins/libtileflip.so` and the panel descriptor
`${datadir}/xfce4/panel/plugins/tileflip.desktop`.

**Note:** the panel keeps loaded modules in memory; after every reinstall,
restart it (`xfce4-panel -r`).

Then: right-click the panel → **Panel** → **Add New Items…** → search for
**TileFlip** → **Add**.

## How it works

- **Discovery** — an event-driven layer (libwnck / EWMH, no polling) tracks
  the tiling candidates of the current workspace: ordinary application
  windows, excluding the desktop, docks, panels, dialogs and skip-tasklist
  windows.
- **Layout** — 2 windows side by side; 3 as one large area plus two stacked;
  4 as a balanced 2x2 grid; more as an adaptive grid that minimizes empty
  cells and respects each window's minimum size (`WM_NORMAL_HINTS`). The
  available area is the EWMH workarea, so panels are excluded.
- **Engine** — original geometries and maximized states are saved before
  anything moves, and restored exactly on deactivation. All changes go
  through EWMH requests that Xfwm4 honors; the window manager stays in
  charge.
- **Interactive** — once a drag or resize settles (~300 ms), the layout
  reconciles: a moved boundary shifts for the whole grid (neighbours give
  or take space, down to their minimum), a window dropped onto another
  swaps with it, a window dropped outside snaps back. Manual adjustments
  are never reset. Mid-drag, the engine never intervenes.
- **Lifecycle** — while tiled, everything reconciles automatically: a new
  window takes half of the largest one (unless disabled), a window that
  closes, gets minimized, goes fullscreen or moves to another workspace
  hands its space to its best neighbour, and everything that comes back
  is re-integrated. Newcomers keep their pre-tiling geometry for the
  final restore. Screen, monitor or panel changes trigger a full
  relayout.
- **Preferences** — the plugin's context menu opens a native GTK 3
  dialog: layout strategy (adaptive, master-stack, grid), gap between
  windows, outer margin, minimum dimensions, automatic integration,
  dialog exclusions, maximized/minimized policies, WM_CLASS exclusions,
  a global toggle shortcut — and an independent switch and layout
  override per workspace. Everything persists through the plugin's own
  xfconf channel (instant apply), survives sessions, and missing or
  deleted settings fall back to safe defaults. Visual preferences
  apply on the next activation: changing them never rearranges the
  current layout.

The pure logic (model, window records, layouts, interactive reconciliation)
is GLib-only C, unit-tested with 100% line coverage. The X-facing layers
(discovery, engine, panel glue) are exercised by verification drivers on an
isolated Xvfb + Xfwm4 bench.

## Development tools

Built in `build/tools/`, not installed:

```sh
build/tools/tileflip-windows-dump 10      # list tracked windows, watch events
build/tools/tileflip-tile-demo           # tile -> check -> restore
build/tools/tileflip-interact-demo       # resize / swap / snap-back scenario
build/tools/tileflip-flow-demo           # open / close / minimize / move scenario
build/tools/tileflip-config-demo         # xfconf round-trip, per-workspace settings
```

## Limitations

- New windows opened while tiled are integrated by halving the largest
  window; they are not placed in the layout's empty cells, when there are
  any.
- Only single-monitor setups; the workarea of the active desktop is used.
- Z-order and keyboard focus are not preserved across tile/restore.
- Minimized windows are never moved; maximized and fullscreen ones are
  released from the layout by default and re-integrated when they return
  to normal (configurable policies for maximized and minimized).
- Visual preferences (layout, gap, margin) apply on the next activation of
  the tiling, never mid-layout.
- Screen, monitor or panel changes trigger a full relayout: manual
  adjustments cannot survive a change of the available area itself.
- The EWMH maximize-horizontally/vertically distinction is not modeled.
- X11 only — by design, matching the Xfwm4 target.
- A single managed window is invisible to libwnck until a second window
  exists (the window manager only publishes its stacking list with two
  windows or more): tiling with one window does nothing until another
  window appears.
