#ifndef WAYLAND_H
#define WAYLAND_H

#include <wayland-client.h>
#include "protocols/generated/wlr-screencopy-unstable-v1-client-protocol.h"
#include "protocols/generated/wlr-layer-shell-unstable-v1-client-protocol.h"
#include "protocols/generated/xdg-output-unstable-v1-client-protocol.h"
#include "protocols/generated/cursor-shape-v1-client-protocol.h"
#include "structs.h"
#include "buffer.h"

extern const struct wl_output_listener output_listener;
extern const struct wl_registry_listener registry_listener;
extern const struct zwlr_screencopy_frame_v1_listener screencopy_frame_listener;
extern const struct zwlr_layer_surface_v1_listener layer_surface_listener;
extern const struct wl_callback_listener output_frame_listener;
extern const struct wl_seat_listener seat_listener;

extern bool freeze_mode;

void save_file(struct joutput *output);
void send_frame(struct joutput *output);
void destroy_output(struct joutput *output);


#endif // WAYLAND_H
