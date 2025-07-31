#!/usr/bin/env bash
gcc -o jabo jabo.c utils.c wayland.c write_png.c write_jpg.c version.c box.c buffer.c wlr-screencopy-unstable-v1-protocol.c xdg-output-unstable-v1-client-protocol.c -lwayland-client -lm $(pkg-config --cflags --libs pixman-1) -lpng -ljpeg &&
mv jabo /home/yo/path/jabo