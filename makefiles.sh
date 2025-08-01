#!/usr/bin/env bash

# ----------------

wayland-scanner client-header protocols/wlr-screencopy-unstable-v1.xml protocols/generated/wlr-screencopy-unstable-v1-client-protocol.h
wayland-scanner private-code protocols/wlr-screencopy-unstable-v1.xml protocols/generated/wlr-screencopy-unstable-v1-protocol.c

# ----------------

wayland-scanner client-header protocols/wlr-layer-shell-unstable-v1.xml protocols/generated/wlr-layer-shell-unstable-v1-client-protocol.h
wayland-scanner private-code protocols/wlr-layer-shell-unstable-v1.xml protocols/generated/wlr-layer-shell-unstable-v1-protocol.c

# ----------------

wayland-scanner client-header /usr/share/wayland-protocols/unstable/xdg-output/xdg-output-unstable-v1.xml protocols/generated/xdg-output-unstable-v1-client-protocol.h
wayland-scanner private-code /usr/share/wayland-protocols/unstable/xdg-output/xdg-output-unstable-v1.xml protocols/generated/xdg-output-unstable-v1-protocol.c

# ----------------

wayland-scanner client-header /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml protocols/generated/xdg-shell-client-protocol.h
wayland-scanner private-code /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml protocols/generated/xdg-shell-protocol.c

# ----------------

wayland-scanner client-header /usr/share/wayland-protocols/staging/cursor-shape/cursor-shape-v1.xml protocols/generated/cursor-shape-v1-client-protocol.h
wayland-scanner private-code /usr/share/wayland-protocols/staging/cursor-shape/cursor-shape-v1.xml protocols/generated/cursor-shape-v1-protocol.c

# ----------------

wayland-scanner client-header /usr/share/wayland-protocols/unstable/tablet/tablet-unstable-v2.xml protocols/generated/tablet-unstable-v2-client-protocol.h
wayland-scanner private-code /usr/share/wayland-protocols/unstable/tablet/tablet-unstable-v2.xml protocols/generated/tablet-unstable-v2-protocol.c