# TileFlip

[![Coverage](https://codecov.io/gh/ElenaFri/xfce4-tileflip/branch/main/graph/badge.svg)](https://codecov.io/gh/ElenaFri/xfce4-tileflip)

A lightweight native XFCE panel plugin for dynamic window tiling.

![TileFlip on panel board](docs/screenshots/bord.png)

Click the button: the windows of the current workspace fill the screen in a
non-overlapping layout. Click again: every window returns to its exact
original place. While tiled, windows stay fully interactive — resize one
and its neighbours follow, drop one onto another and they swap.

Native C, GTK 3, X11 / Xfwm4. No Python, no background daemon.

| Equal split — horizontal | Equal split — vertical | Master + stack | Grid |
| --- | --- | --- | --- |
| ![Equal split, horizontal](docs/screenshots/layout-split-horizontal.png) | ![Equal split, vertical](docs/screenshots/layout-split-vertical.png) | ![Master and stack](docs/screenshots/layout-master-stack.png) | ![Grid](docs/screenshots/layout-grid.png) |

## Features

- **Per-workspace arrangement** — equal split, master + stack or grid;
  horizontal or vertical direction; each workspace keeps its own choice,
  its own manual adjustments, and its own originals to restore.
- **Fills the workarea** — panels excluded, each window's minimum size
  respected, and the invisible CSD shadow of modern GTK/Chromium apps
  (gedit, Zed, Brave…) compensated so the visible content really fills
  its slot. A chosen arrangement that cannot fit falls back to an
  adaptive grid instead of refusing to tile; when even the adaptive grid
  cannot respect every minimum (windows larger than the screen), the
  toggle refuses — the button springs back, the tooltip says why, and
  nothing moves.
- **Exact restore** — original geometries, maximized states and the
  keyboard focus come back exactly, however often you toggle.
- **Interactive** — drag a boundary and the whole grid follows; drop a
  window onto another to swap them.
- **Automatic lifecycle** — windows opened, closed, minimized, fullscreen
  or moved between workspaces are handled live, event-driven, without
  polling.
- **Native preferences** — a GTK 3 dialog, instant apply, xfconf-backed:
  arrangement, direction, spacing, maximized/minimized policies, excluded
  applications, global toggle shortcut.

## Requirements

Runtime: `xfce4-panel` >= 4.14, GTK 3 >= 3.22, X11 with Xfwm4.

Build: `meson`, a C compiler, and the XFCE/GLib development packages
(`xfce4-panel-devel libxfce4util-devel libxfconf-devel libwnck-devel gtk3-devel glib2-devel` on openSUSE; `libxfce4panel-2.0-dev libxfconf-0-dev
libwnck-3-dev libgtk-3-dev libglib2.0-dev` on Debian/Ubuntu).

## Build and install

The panel only loads plugins installed under **its own prefix** — `/usr`
on most distributions:

```sh
meson setup build --prefix=/usr --libdir=lib64   # adjust libdir to your distro
meson compile -C build
meson test -C build
sudo meson install -C build
xfce4-panel -r                                    # the panel caches loaded modules
```

Then: right-click the panel → **Add New Items…** → **TileFlip**.

## Limitations

- Multi-monitor: tiling spans the whole workarea — the union of the
  monitors on a multi-head X session. Equal splits align with the
  monitor seam; odd column counts place one window across two physical
  screens. Per-monitor tiling is not implemented.
- Z-order is not preserved across tile/restore; keyboard focus is.
- X11 only — by design, matching the Xfwm4 target.

The pure core (model, layouts, reconciliation) is GLib-only C with 100%
line and branch coverage; the X-facing layers are verified by the
development drivers in `tools/` on an isolated Xvfb + Xfwm4 bench.
