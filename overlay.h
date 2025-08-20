#ifndef OVERLAY_H
#define OVERLAY_H

#include <wayland-client.h>
#include <wayland-cursor.h>

#include "common.h"
#include "structs.h"
#include "wayland.h"
#include "protocols/generated/cursor-shape-v1-client-protocol.h"

extern const struct wl_pointer_listener pointer_listener;

static void seat_set_outputs_dirty(struct jseat *seat);

static void move_seat(struct jseat *seat, wl_fixed_t surface_x,
		wl_fixed_t surface_y, struct jselection *current_selection);

static void seat_update_selection(struct jseat *seat);

#endif // OVERLAY_H