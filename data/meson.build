desktop_conf = configuration_data()
desktop_conf.set('MODULE', 'tileflip')

# Produce tileflip.desktop and install it where the "Add New Items" dialog scans.
configure_file(
  input: 'tileflip.desktop.in',
  output: 'tileflip.desktop',
  configuration: desktop_conf,
  install: true,
  install_dir: plugin_datadir,
)
