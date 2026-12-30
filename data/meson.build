# The plugin uses standard GTK/Adwaita icon names (view-grid-symbolic,
# window-new-symbolic) that are present in every theme, light and dark.
# No custom icon installation needed.

desktop_conf = configuration_data()
desktop_conf.set('MODULE', 'tileflip')

configure_file(
  input: 'tileflip.desktop.in',
  output: 'tileflip.desktop',
  configuration: desktop_conf,
  install: true,
  install_dir: plugin_datadir,
)
