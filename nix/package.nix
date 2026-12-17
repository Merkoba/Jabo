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
  version = "2.0.0";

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

  # The binary must not be wrapped: KWin authorises screenshots by comparing
  # the caller's executable with the Exec= line of the installed desktop file.

  meta = {
    description = "Screenshot tool for KDE Plasma on Wayland";
    license = lib.licenses.gpl3Plus;
    platforms = lib.platforms.linux;
    mainProgram = "jabo";
  };
}
