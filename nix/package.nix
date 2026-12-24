{
  lib,
  stdenv,
  meson,
  ninja,
  pkg-config,
  wayland-scanner,
  wayland,
  wayland-protocols,
  libxkbcommon,
  cairo,
  libpng,
  libjpeg,
  libwebp,
  systemd,
}:

stdenv.mkDerivation {
  pname = "jabo";
  version = "3.0.1";

  src = lib.fileset.toSource {
    root = ../.;
    fileset = lib.fileset.unions [
      ../meson.build
      ../src
      ../tools
      ../tests
      ../data
      ../protocols
    ];
  };

  nativeBuildInputs = [
    meson
    ninja
    pkg-config
    wayland-scanner
  ];

  buildInputs = [
    wayland
    wayland-protocols
    libxkbcommon
    cairo
    libpng
    libjpeg
    libwebp
    systemd
  ];

  doCheck = true;

  meta = {
    description = "Screenshot tool for river and the glue desktop";
    license = lib.licenses.gpl3Plus;
    platforms = lib.platforms.linux;
    mainProgram = "jabo";
  };
}
