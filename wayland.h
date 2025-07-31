#ifndef WAYLAND_H
#define WAYLAND_H

#include <wayland-client.h>
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"
#include "structs.h"
#include "buffer.h"

extern const struct wl_output_listener output_listener;
extern const struct wl_registry_listener registry_listener;
extern const struct zwlr_screencopy_frame_v1_listener screencopy_frame_listener;

void save_file(struct joutput *output);

#endif // WAYLAND_H
