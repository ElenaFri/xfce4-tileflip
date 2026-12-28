# xfce4-tileflip

> WIP

A lightweight native XFCE panel plugin for dynamic window tiling.

Toggle between free-form and tiled layouts. Windows are automatically arranged, integrated, moved and resized while preserving an easy way back to the original layout.

Written in C; no Python or background desktop framework.

---

## Status

**Milestone 1 — plugin skeleton (done).** The plugin registers with the XFCE
panel, shows a compact clickable toggle button, keeps an internal ON/OFF state,
swaps its icon when toggled and exposes a tooltip describing the current mode.
Window tiling itself is **not** implemented yet.

## Requirements

Runtime: `xfce4-panel` (>= 4.14), GTK 3 (>= 3.22), X11 / Xfwm4.

Build-time development packages:

| Purpose                 | openSUSE               | Debian/Ubuntu                  | Fedora                      |
| ----------------------- | ---------------------- | ------------------------------ | --------------------------- |
| Panel plugin SDK        | `xfce4-panel-devel`    | `libxfce4panel-2.0-dev`        | `xfce4-panel-devel`         |
| XFCE utilities          | `libxfce4util-devel`   | `libxfce4util-dev`             | `libxfce4util-devel`        |
| GTK 3                   | `gtk3-devel`           | `libgtk-3-dev`                 | `gtk3-devel`                |
| GLib 2                  | `glib2-devel`          | `libglib2.0-dev`               | `glib2-devel`               |
| Build system            | `meson` `gcc`          | `meson` `ninja-build` `gcc`    | `meson` `ninja-build` `gcc` |

On openSUSE Tumbleweed:

```sh
sudo zypper install xfce4-panel-devel libxfce4util-devel gtk3-devel glib2-devel meson gcc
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

## Project layout

```
.
├── meson.build              # top-level build: deps + install layout
├── meson_options.txt        # -Dtests=true|false
├── src/
│   ├── tileflip-state.{c,h} # pure ON/OFF model + presentation (GLib only)
│   └── tileflip-plugin.c    # GTK button + panel glue + registration
├── data/
│   └── tileflip.desktop.in  # X-XFCE-PanelPlugin descriptor
└── tests/
    └── test-state.c         # GLib unit tests for the model
```

The GTK/panel layer (`tileflip-plugin.c`) is intentionally thin and only wires
widgets to the model in `tileflip-state.*`. The tiling engine planned for the
next milestone will plug into that same model without touching the panel glue.

## License

GPL-2.0-or-later. See [LICENSE](LICENSE).
