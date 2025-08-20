#!/usr/bin/env bash

gcc -o "$1" \
  jabo.c \
  utils.c \
  wayland.c \
  overlay.c \
  write_png.c \
  write_jpg.c \
  version.c \
  box.c \
  buffer.c \
  pool-buffer.c \
  render.c \
  common.c \
  protocols/generated/wlr-layer-shell-unstable-v1-protocol.c \
  protocols/generated/wlr-screencopy-unstable-v1-protocol.c \
  protocols/generated/xdg-shell-protocol.c \
  protocols/generated/xdg-output-unstable-v1-protocol.c \
  protocols/generated/cursor-shape-v1-protocol.c \
  protocols/generated/tablet-unstable-v2-protocol.c \
  -lwayland-client -lm $(pkg-config --cflags --libs pixman-1) \
  -lpng -ljpeg -lcairo -lwayland-cursor -lxkbcommon &&

if [ "$1" = "jabo" ]; then
  mv jabo /home/yo/path/jabo
fi