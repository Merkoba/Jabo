project(
  'jabo',
  'c',
  version: '2.0.0',
  license: 'GPL-3.0-or-later',
  meson_version: '>=0.60.0',
  default_options: [
    'c_std=c11',
    'warning_level=2',
    'buildtype=release',
  ],
)

cc = meson.get_compiler('c')
prefix = get_option('prefix')
bindir = prefix / get_option('bindir')
datadir = prefix / get_option('datadir')

add_project_arguments(
  '-D_GNU_SOURCE',
  '-DJABO_VERSION="@0@"'.format(meson.project_version()),
  '-DJABO_DATADIR="@0@"'.format(datadir / 'jabo'),
  '-DJABO_PLAYER="@0@"'.format(get_option('player')),
  language: 'c',
)

wayland_client = dependency('wayland-client')
wayland_protocols = dependency('wayland-protocols', version: '>=1.39')
cairo = dependency('cairo')
libpng = dependency('libpng')
libsystemd = dependency('libsystemd')
threads = dependency('threads')
libm = cc.find_library('m', required: false)

# Wayland protocol glue, generated from the XML descriptions.
scanner = find_program('wayland-scanner', native: true)
protocol_dir = wayland_protocols.get_variable('pkgdatadir')

protocols = [
  protocol_dir / 'stable/xdg-shell/xdg-shell.xml',
  protocol_dir / 'stable/viewporter/viewporter.xml',
  protocol_dir / 'stable/tablet/tablet-v2.xml',
  protocol_dir / 'staging/cursor-shape/cursor-shape-v1.xml',
  protocol_dir / 'staging/ext-data-control/ext-data-control-v1.xml',
  meson.current_source_dir() / 'protocols/wlr-layer-shell-unstable-v1.xml',
]

protocol_sources = []

foreach xml : protocols
  name = xml.split('/')[-1].replace('.xml', '')

  protocol_sources += custom_target(
    name + '-code',
    input: xml,
    output: name + '-protocol.c',
    command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  )

  protocol_sources += custom_target(
    name + '-header',
    input: xml,
    output: name + '-client-protocol.h',
    command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
endforeach

executable(
  'jabo',
  'src/main.c',
  'src/image.c',
  'src/kwin.c',
  'src/region.c',
  'src/render.c',
  'src/shm.c',
  'src/clipboard.c',
  'src/sound.c',
  protocol_sources,
  dependencies: [wayland_client, cairo, libpng, libsystemd, threads, libm],
  install: true,
)

# Draws the region overlay into PNG files, for working on its look.
executable(
  'jabo-preview',
  'tools/preview.c',
  'src/render.c',
  'src/image.c',
  include_directories: 'src',
  dependencies: [cairo, libpng, libm],
  install: false,
)

# The capture sound is synthesised during the build.
mksound = executable(
  'mksound',
  'tools/mksound.c',
  dependencies: libm,
  native: true,
  install: false,
)

custom_target(
  'capture-sound',
  output: 'capture.wav',
  command: [mksound, '@OUTPUT@'],
  install: true,
  install_dir: datadir / 'jabo',
)

# KWin only lets a program take screenshots when an installed desktop file
# names its exact binary and asks for the screenshot interface.
configure_file(
  input: 'data/jabo.desktop.in',
  output: 'jabo.desktop',
  configuration: {'BINDIR': bindir},
  install: true,
  install_dir: datadir / 'applications',
)
