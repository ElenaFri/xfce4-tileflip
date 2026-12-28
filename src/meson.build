# GTK-free core model, shared between the panel plugin and the unit tests.
tileflip_core = static_library(
  'tileflip-core',
  'tileflip-state.c',
  dependencies: glib_dep,
  pic: true, # linked into the shared module below
  install: false,
)

tileflip_core_dep = declare_dependency(
  link_with: tileflip_core,
  include_directories: include_directories('.'),
  dependencies: glib_dep,
)

# The loadable panel plugin: produces libtileflip.so in the panel plugins dir.
shared_module(
  'tileflip',
  'tileflip-plugin.c',
  name_prefix: 'lib',
  dependencies: [
    gtk_dep,
    libxfce4panel_dep,
    libxfce4util_dep,
    tileflip_core_dep,
  ],
  install: true,
  install_dir: plugin_libdir,
)
