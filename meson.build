project(
  'jabo',
  'c',
  version: '3.0.1',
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
  language: 'c',
)

wayland_client = dependency('wayland-client')
wayland_protocols = dependency('wayland-protocols', version: '>=1.39')
cairo = dependency('cairo')
libpng = dependency('libpng')
libjpeg = dependency('libjpeg')
libwebp = dependency('libwebp')
libsystemd = dependency('libsystemd')
xkbcommon = dependency('xkbcommon')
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
  protocol_dir / 'staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml',
  protocol_dir / 'staging/ext-image-capture-source/ext-image-capture-source-v1.xml',
  protocol_dir / 'staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml',
  protocol_dir / 'unstable/xdg-output/xdg-output-unstable-v1.xml',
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
  'src/annot.c',
  'src/capture.c',
  'src/conf.c',
  'src/geom.c',
  'src/glue.c',
  'src/image.c',
  'src/json.c',
  'src/notify.c',
  'src/region.c',
  'src/render.c',
  'src/shm.c',
  'src/clipboard.c',
  protocol_sources,
  dependencies: [wayland_client, xkbcommon, cairo, libpng, libjpeg, libwebp, libsystemd, libm],
  install: true,
)

# Draws the region overlay into PNG files, for working on its look.
executable(
  'jabo-preview',
  'tools/preview.c',
  'src/annot.c',
  'src/render.c',
  'src/image.c',
  include_directories: 'src',
  dependencies: [cairo, libpng, libjpeg, libwebp, libm],
  install: false,
)

# The parts that can be checked without a screen: pixels and rectangles.
test(
  'image',
  executable(
    'test-image',
    'tests/test_image.c',
    'src/image.c',
    include_directories: 'src',
    dependencies: [libpng, libjpeg, libwebp, libm],
    install: false,
  ),
)

test(
  'annot',
  executable(
    'test-annot',
    'tests/test_annot.c',
    'src/annot.c',
    include_directories: 'src',
    dependencies: [cairo, libm],
    install: false,
  ),
)

test(
  'geom',
  executable(
    'test-geom',
    'tests/test_geom.c',
    'src/geom.c',
    include_directories: 'src',
    dependencies: [libm],
    install: false,
  ),
)

test(
  'glue',
  executable(
    'test-glue',
    'tests/test_glue.c',
    'src/glue.c',
    'src/json.c',
    include_directories: 'src',
    install: false,
  ),
)

test(
  'conf',
  executable(
    'test-conf',
    'tests/test_conf.c',
    'src/conf.c',
    include_directories: 'src',
    install: false,
  ),
)

install_man('data/jabo.1')

# Completions, each where its shell looks for them.
install_data(
  'data/completions/jabo.fish',
  install_dir: datadir / 'fish' / 'vendor_completions.d',
)

install_data(
  'data/completions/jabo.bash',
  rename: 'jabo',
  install_dir: datadir / 'bash-completion' / 'completions',
)

install_data(
  'data/completions/_jabo',
  install_dir: datadir / 'zsh' / 'site-functions',
)

# What puts jabo into the launcher.
configure_file(
  input: 'data/jabo.desktop.in',
  output: 'jabo.desktop',
  configuration: {'BINDIR': bindir},
  install: true,
  install_dir: datadir / 'applications',
)
