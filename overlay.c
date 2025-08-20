#include "overlay.h"
#include <xkbcommon/xkbcommon.h>

static bool in_box(const struct jbox *box, int32_t x, int32_t y) {
	return box->x <= x
		&& box->x + box->width > x
		&& box->y <= y
		&& box->y + box->height > y;
}

static int32_t box_size(const struct jbox *box) {
	return box->width * box->height;
}

static struct joutput *output_from_surface(struct jstate *state,
	struct wl_surface *surface) {
	struct joutput *output;

	wl_list_for_each(output, &state->outputs, link) {
		if (output->surface == surface) {
			return output;
		}
	}

	return NULL;
}

static void handle_active_selection_motion(struct jseat *seat, struct jselection *current_selection) {
	if(seat->state->restrict_selection){
		return;
	}

	int32_t anchor_x = current_selection->anchor_x;
	int32_t anchor_y = current_selection->anchor_y;
	int32_t dist_x = current_selection->x - anchor_x;
	int32_t dist_y = current_selection->y - anchor_y;

	current_selection->has_selection = true;
	int32_t width = abs(dist_x) + 1;
	int32_t height = abs(dist_y) + 1;

	if (seat->state->aspect_ratio) {
		width = max(width, height / seat->state->aspect_ratio);
		height = max(height, width * seat->state->aspect_ratio);
	}

	current_selection->selection.x = dist_x > 0 ? anchor_x : anchor_x - (width - 1);
	current_selection->selection.y = dist_y > 0 ? anchor_y : anchor_y - (height - 1);
	current_selection->selection.width = width;
	current_selection->selection.height = height;
}

static void pointer_handle_enter(void *data, struct wl_pointer *wl_pointer,
		uint32_t serial, struct wl_surface *surface,
		wl_fixed_t surface_x, wl_fixed_t surface_y) {
	struct jseat *seat = data;
	struct joutput *output = output_from_surface(seat->state, surface);

	if (output == NULL) {
		return;
	}

	if (seat->pointer_selection.has_selection) {
		seat_set_outputs_dirty(seat);
	}

	seat->pointer_selection.current_output = output;
	move_seat(seat, surface_x, surface_y, &seat->pointer_selection);

	switch (seat->button_state) {
	case WL_POINTER_BUTTON_STATE_RELEASED:
		seat_update_selection(seat);
		break;
	case WL_POINTER_BUTTON_STATE_PRESSED:
		handle_active_selection_motion(seat, &seat->pointer_selection);
		break;
	}

	seat_set_outputs_dirty(seat);

	if (output->state->cursor_shape_manager) {
		struct wp_cursor_shape_device_v1 *device =
			wp_cursor_shape_manager_v1_get_pointer(
				output->state->cursor_shape_manager, wl_pointer);

		wp_cursor_shape_device_v1_set_shape(device, serial,
			WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR);

		wp_cursor_shape_device_v1_destroy(device);
	}
	else {
		wl_surface_set_buffer_scale(seat->cursor_surface, output->scale);

		wl_surface_attach(seat->cursor_surface,
			wl_cursor_image_get_buffer(output->cursor_image), 0, 0);

		wl_pointer_set_cursor(wl_pointer, serial, seat->cursor_surface,
			output->cursor_image->hotspot_x / output->scale,
			output->cursor_image->hotspot_y / output->scale);

		wl_surface_commit(seat->cursor_surface);
	}
}

static void pointer_handle_leave(void *data, struct wl_pointer *wl_pointer,
		uint32_t serial, struct wl_surface *surface) {
	struct jseat *seat = data;
	seat->pointer_selection.current_output = NULL;
}

static void pointer_handle_motion(void *data, struct wl_pointer *wl_pointer,
		uint32_t time, wl_fixed_t surface_x, wl_fixed_t surface_y) {
	struct jseat *seat = data;

	if (seat->pointer_selection.has_selection) {
		seat_set_outputs_dirty(seat);
	}

	move_seat(seat, surface_x, surface_y, &seat->pointer_selection);

	switch (seat->button_state) {
	case WL_POINTER_BUTTON_STATE_RELEASED:
		seat_update_selection(seat);
		break;
	case WL_POINTER_BUTTON_STATE_PRESSED:
		handle_active_selection_motion(seat, &seat->pointer_selection);
		break;
	}

	if (seat->pointer_selection.has_selection) {
		seat_set_outputs_dirty(seat);
	}
}

static void handle_selection_start(struct jseat *seat,
				   struct jselection *current_selection) {
	struct jstate *state = seat->state;

	if (state->single_point) {
		state->result.x = current_selection->x;
		state->result.y = current_selection->y;
		state->result.width = state->result.height = 1;
		state->running = false;
	}
	else if (state->restrict_selection) {
		if (current_selection->has_selection) {
			state->result = current_selection->selection;
			state->running = false;
		}
	}
	else {
		current_selection->anchor_x = current_selection->x;
		current_selection->anchor_y = current_selection->y;
	}
}

static void handle_selection_end(struct jseat *seat,
				 struct jselection *current_selection) {
	struct jstate *state = seat->state;

	if (state->single_point || state->restrict_selection) {
		return;
	}

	if (current_selection->has_selection) {
		state->result = current_selection->selection;

		// Update global crop variables
		extern int crop_x, crop_y, crop_width, crop_height;
		crop_x = current_selection->selection.x;
		crop_y = current_selection->selection.y;
		crop_width = current_selection->selection.width;
		crop_height = current_selection->selection.height;
	}

	state->running = false;
	extern bool region_running;
	region_running = false;
}

static void pointer_handle_button(void *data, struct wl_pointer *wl_pointer,
		uint32_t serial, uint32_t time, uint32_t button,
		uint32_t button_state) {
	struct jseat *seat = data;

	if (seat->touch_selection.has_selection) {
		return;
	}

	seat->button_state = button_state;

	switch (button_state) {
	case WL_POINTER_BUTTON_STATE_PRESSED:
		handle_selection_start(seat, &seat->pointer_selection);
		break;
	case WL_POINTER_BUTTON_STATE_RELEASED:
		handle_selection_end(seat, &seat->pointer_selection);
		break;
	}
}

static void set_output_dirty(struct joutput *output) {
	output->dirty = true;

	if (output->frame_callback) {
		return;
	}

	output->frame_callback = wl_surface_frame(output->surface);

	wl_callback_add_listener(output->frame_callback,
		&output_frame_listener, output);

	wl_surface_commit(output->surface);
}

static void seat_set_outputs_dirty(struct jseat *seat) {
	struct joutput *output;

	wl_list_for_each(output, &seat->state->outputs, link) {
		if (box_intersect(&output->logical_geometry,
			&seat->pointer_selection.selection) ||
				box_intersect(&output->logical_geometry,
			&seat->touch_selection.selection)) {
			set_output_dirty(output);
		}
	}
}

static void move_seat(struct jseat *seat, wl_fixed_t surface_x,
		wl_fixed_t surface_y,
		struct jselection *current_selection) {
	int x = wl_fixed_to_int(surface_x) +
		current_selection->current_output->logical_geometry.x;

	int y = wl_fixed_to_int(surface_y) + current_selection->current_output->logical_geometry.y;

	if (seat->state->edit_anchor) {
		current_selection->anchor_x += x - current_selection->x;
		current_selection->anchor_y += y - current_selection->y;
	}

	current_selection->x = x;
	current_selection->y = y;
}

static void seat_update_selection(struct jseat *seat) {
	seat->pointer_selection.has_selection = false;

	struct jbox *box;

	wl_list_for_each(box, &seat->state->boxes, link) {
		if (in_box(box, seat->pointer_selection.x,
			   seat->pointer_selection.y)) {
			if (seat->pointer_selection.has_selection &&
				box_size(
					&seat->pointer_selection.selection) <
					box_size(box)) {
				continue;
			}

			seat->pointer_selection.selection = *box;
			seat->pointer_selection.has_selection = true;
		}
	}
}

static void pointer_handle_axis(void *data, struct wl_pointer *wl_pointer,
		uint32_t time, uint32_t axis, wl_fixed_t value) {
	// Handle scroll wheel if needed
}

static void pointer_handle_frame(void *data, struct wl_pointer *wl_pointer) {
	// Handle pointer frame - groups related events
}

static void pointer_handle_axis_source(void *data, struct wl_pointer *wl_pointer,
		uint32_t axis_source) {
	// Handle axis source info
}

static void pointer_handle_axis_stop(void *data, struct wl_pointer *wl_pointer,
		uint32_t time, uint32_t axis) {
	// Handle axis stop event
}

static void pointer_handle_axis_discrete(void *data, struct wl_pointer *wl_pointer,
		uint32_t axis, int32_t discrete) {
	// Handle discrete axis events
}

const struct wl_pointer_listener pointer_listener = {
	.enter = pointer_handle_enter,
	.leave = pointer_handle_leave,
	.motion = pointer_handle_motion,
	.button = pointer_handle_button,
	.axis = pointer_handle_axis,
	.frame = pointer_handle_frame,
	.axis_source = pointer_handle_axis_source,
	.axis_stop = pointer_handle_axis_stop,
	.axis_discrete = pointer_handle_axis_discrete,
};