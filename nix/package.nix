{
  lib,
  stdenv,
  meson,
  ninja,
  pkg-config,
  wayland-scanner,
  wayland,
  wayland-protocols,
  cairo,
  libpng,
  systemd,
  pipewire,
}:

stdenv.mkDerivation {
  pname = "jabo";
  version = "2.0.0";

  src = lib.fileset.toSource {
    root = ../.;
    fileset = lib.fileset.unions [
      ../meson.build
      ../meson_options.txt
      ../src
      ../tools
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
    cairo
    libpng
    systemd
  ];

  # The binary must not be wrapped: KWin authorises screenshots by comparing
  # the caller's executable with the Exec= line of the installed desktop file.
  mesonFlags = [
    (lib.mesonOption "player" "${pipewire}/bin/pw-play")
  ];

  meta = {
    description = "Screenshot tool for KDE Plasma on Wayland";
    license = lib.licenses.gpl3Plus;
    platforms = lib.platforms.linux;
    mainProgram = "jabo";
  };
}
