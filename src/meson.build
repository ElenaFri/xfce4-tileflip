# GTK-free core model (state, window records, layout), shared between the
# panel plugin, the discovery layer, the tiling engine and the unit tests.
tileflip_core = static_library(
  'tileflip-core',
  'tileflip-state.c',
  'tileflip-window.c',
  'tileflip-layout.c',
  'tileflip-reconcile.c',
  'tileflip-config.c',
  c_args: ['-DG_LOG_DOMAIN="TileFlip"'],
  dependencies: [glib_dep, m_dep],
  pic: true, # linked into the shared module below
  install: false,
)

tileflip_core_dep = declare_dependency(
  link_with: tileflip_core,
  include_directories: include_directories('.'),
  dependencies: [glib_dep, m_dep],
)

# Event-driven window discovery (libwnck). Not linked into the panel
# plugin: it is consumed by the tiling engine and the diagnostic tool.
tileflip_discovery = static_library(
  'tileflip-discovery',
  'tileflip-window-list.c',
  dependencies: [tileflip_core_dep, gtk_dep, libwnck_dep],
  pic: true,
  install: false,
)

tileflip_discovery_dep = declare_dependency(
  link_with: tileflip_discovery,
  include_directories: include_directories('.'),
  dependencies: [tileflip_core_dep, gtk_dep, libwnck_dep],
)

# The tiling engine: consumes the discovery list, computes layouts with the
# core and applies them through EWMH. Not linked into the shared module
# below: consumed by the panel plugin glue and the verification tools.
tileflip_engine = static_library(
  'tileflip-engine',
  'tileflip-tiler.c',
  dependencies: [tileflip_core_dep, tileflip_discovery_dep, x11_dep],
  pic: true,
  install: false,
)

tileflip_engine_dep = declare_dependency(
  link_with: tileflip_engine,
  include_directories: include_directories('.'),
  dependencies: [tileflip_discovery_dep, m_dep],
)

# The xfconf persistence (no GTK): shared by the plugin and the tools.
tileflip_prefs = static_library(
  'tileflip-prefs',
  'tileflip-prefs.c',
  dependencies: [tileflip_core_dep, xfconf_dep],
  pic: true,
  install: false,
)

tileflip_prefs_dep = declare_dependency(
  link_with: tileflip_prefs,
  include_directories: include_directories('.'),
  dependencies: [tileflip_core_dep, xfconf_dep],
)

# The GTK preferences dialog: compiled into the panel plugin; the static
# copy below builds the exact same dialog code for the persistence probe.
tileflip_dialog_lib = static_library(
  'tileflip-dialog',
  'tileflip-dialog.c',
  dependencies: [gtk_dep, libxfce4panel_dep, xfconf_dep, tileflip_core_dep],
  pic: true,
  install: false,
)

# The loadable panel plugin: produces libtileflip.so in the panel plugins dir.
shared_module(
  'tileflip',
  'tileflip-plugin.c',
  'tileflip-dialog.c',
  name_prefix: 'lib',
  dependencies: [
    gtk_dep,
    libxfce4panel_dep,
    libxfce4util_dep,
    xfconf_dep,
    tileflip_engine_dep,
    tileflip_core_dep,
    tileflip_prefs_dep,
  ],
  install: true,
  install_dir: plugin_libdir,
)
