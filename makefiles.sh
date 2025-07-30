#!/usr/bin/env bash

# ----------------

wayland-scanner client-header wlr-screencopy-unstable-v1.xml wlr-screencopy-unstable-v1-client-protocol.h

wayland-scanner private-code wlr-screencopy-unstable-v1.xml wlr-screencopy-unstable-v1-protocol.c

# ----------------

wayland-scanner client-header /usr/share/wayland-protocols/unstable/xdg-output/xdg-output-unstable-v1.xml xdg-output-unstable-v1-client-protocol.h

wayland-scanner private-code /usr/share/wayland-protocols/staging/xdg-output/xdg-output-unstable-v1.xml xdg-output-unstable-v1-client-protocol.c