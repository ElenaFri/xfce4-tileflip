project(
  'xfce4-tileflip',
  'c',
  version: '0.1.0',
  license: 'GPL-2.0-or-later',
  meson_version: '>= 0.56.0',
  default_options: [
    'c_std=gnu11',
    'warning_level=2',
    'buildtype=debugoptimized',
  ],
)

# Translation domain: the gettext catalog the plugin installs.
gettext_package = 'xfce4-tileflip'
localedir = get_option('prefix') / get_option('datadir') / 'locale'
add_project_arguments(
  '-DGETTEXT_PACKAGE="' + gettext_package + '"',
  '-DLOCALEDIR="' + localedir + '"',
  language: 'c',
)

# --- Dependencies (from the installed XFCE 4.20 panel SDK) ---
glib_dep          = dependency('glib-2.0',          version: '>= 2.50')
gtk_dep           = dependency('gtk+-3.0',          version: '>= 3.22')
libxfce4panel_dep = dependency('libxfce4panel-2.0', version: '>= 4.14')
libxfce4util_dep  = dependency('libxfce4util-1.0',  version: '>= 4.14')
libwnck_dep       = dependency('libwnck-3.0')
x11_dep           = dependency('x11')
xfconf_dep        = dependency('libxfconf-0')

# libm for the layout math (log), not pulled in by glib.
m_dep = meson.get_compiler('c').find_library('m', required: false)

# --- Install layout (mirrors where the running panel looks for plugins) ---
plugin_libdir  = get_option('libdir')  / 'xfce4' / 'panel' / 'plugins'
plugin_datadir = get_option('datadir') / 'xfce4' / 'panel' / 'plugins'

subdir('src')
subdir('data')
subdir('po')
subdir('tools')

if get_option('tests')
  subdir('tests')
endif

summary(
  {
    'prefix'      : get_option('prefix'),
    'plugin .so'  : get_option('prefix') / plugin_libdir,
    'plugin .desktop' : get_option('prefix') / plugin_datadir,
    'unit tests'  : get_option('tests'),
  },
  section: 'TileFlip',
)
