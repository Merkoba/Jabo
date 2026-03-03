#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon.h>
#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <unistd.h>

#include "common.h"
#include "wayland.h"
#include "render.h"
#include "overlay.h"
#include "utils.h"

extern bool dryrun;
extern bool region_running;
extern bool freeze_mode;

// Include pointer listener from overlay.c
extern const struct wl_pointer_listener pointer_listener;

void output_handle_geometry(void *data, struct wl_output *wl_output,
		int32_t x, int32_t y, int32_t physical_width, int32_t physical_height,
		int32_t subpixel, const char *make, const char *model,
		int32_t transform) {
	struct joutput *output = data;

	output->geometry.x = x;
	output->geometry.y = y;
	output->transform = transform;
}

void output_handle_mode(void *data, struct wl_output *wl_output,
		uint32_t flags, int32_t width, int32_t height, int32_t refresh) {
	struct joutput *output = data;

	if ((flags & WL_OUTPUT_MODE_CURRENT) != 0) {
		output->geometry.width = width;
		output->geometry.height = height;
	}
}

void output_handle_done(void *data, struct wl_output *wl_output) {
	// Na ah
}

void output_handle_scale(void *data, struct wl_output *wl_output,
		int32_t factor) {
	struct joutput *output = data;
	output->scale = factor;
}

void output_handle_name(void *data, struct wl_output *wl_output, const char *name) {
	// Handle output name - not needed for our use case
}

void output_handle_description(void *data, struct wl_output *wl_output, const char *description) {
	// Handle output description - not needed for our use case
}

const struct wl_output_listener output_listener = {
	.geometry = output_handle_geometry,
	.mode = output_handle_mode,
	.done = output_handle_done,
	.scale = output_handle_scale,
	.name = output_handle_name,
	.description = output_handle_description,
};

void layer_surface_handle_configure(void *data,
		struct zwlr_layer_surface_v1 *surface,
		uint32_t serial, uint32_t width, uint32_t height) {
	struct joutput *output = data;
	printf("Surface handle configure\n");

	output->configured = true;
	output->width = width;
	output->height = height;

	// Initialize cursor theme if not already done
	if (!output->cursor_theme) {
		output->cursor_theme = wl_cursor_theme_load(NULL, 24 * output->scale, output->state->shm);

		if (output->cursor_theme) {
			struct wl_cursor *cursor = wl_cursor_theme_get_cursor(output->cursor_theme, "crosshair");

			if (cursor && cursor->image_count > 0) {
				output->cursor_image = cursor->images[0];
			}
		}
	}

	zwlr_layer_surface_v1_ack_configure(surface, serial);
	send_frame(output);
}

static void layer_surface_handle_closed(void *data,
		struct zwlr_layer_surface_v1 *surface) {
	struct joutput *output = data;
	destroy_output(output);
}

const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
	.configure = layer_surface_handle_configure,
	.closed = layer_surface_handle_closed,
};

// XDG Output handling for logical geometry
static void xdg_output_handle_logical_position(void *data,
		struct zxdg_output_v1 *xdg_output, int32_t x, int32_t y) {
	struct joutput *output = data;
	output->logical_geometry.x = x;
	output->logical_geometry.y = y;
}

static void xdg_output_handle_logical_size(void *data,
		struct zxdg_output_v1 *xdg_output, int32_t width, int32_t height) {
	struct joutput *output = data;
	output->logical_geometry.width = width;
	output->logical_geometry.height = height;
}

static void xdg_output_handle_done(void *data, struct zxdg_output_v1 *xdg_output) {
	// No additional work needed
}

static void xdg_output_handle_name(void *data, struct zxdg_output_v1 *xdg_output, const char *name) {
	struct joutput *output = data;
	free(output->logical_geometry.label);
	output->logical_geometry.label = strdup(name);
}

static void xdg_output_handle_description(void *data, struct zxdg_output_v1 *xdg_output, const char *description) {
	// Not needed for our use case
}

static const struct zxdg_output_v1_listener xdg_output_listener = {
	.logical_position = xdg_output_handle_logical_position,
	.logical_size = xdg_output_handle_logical_size,
	.done = xdg_output_handle_done,
	.name = xdg_output_handle_name,
	.description = xdg_output_handle_description,
};

void handle_global(void *data, struct wl_registry *registry,
		uint32_t name, const char *interface, uint32_t version) {
	struct jstate *state = data;

	if (strcmp(interface, wl_shm_interface.name) == 0) {
		state->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
	}
	else if (strcmp(interface, zxdg_output_manager_v1_interface.name) == 0) {
		uint32_t bind_version = (version > 2) ? 2 : version;

		state->xdg_output_manager = wl_registry_bind(registry, name,
			&zxdg_output_manager_v1_interface, bind_version);
	}
	else if (strcmp(interface, wl_output_interface.name) == 0) {
		struct joutput *output = calloc(1, sizeof(struct joutput));

		output->state = state;
		output->scale = 1;

		output->wl_output =  wl_registry_bind(registry, name,
			&wl_output_interface, version);

		wl_output_add_listener(output->wl_output, &output_listener, output);

		// Set up XDG output for logical geometry
		if (state->xdg_output_manager) {
			output->xdg_output = zxdg_output_manager_v1_get_xdg_output(
				state->xdg_output_manager, output->wl_output);
			zxdg_output_v1_add_listener(output->xdg_output, &xdg_output_listener, output);
		}

		wl_list_insert(&state->outputs, &output->link);
	}
	else if (strcmp(interface, zwlr_screencopy_manager_v1_interface.name) == 0) {
		// Bind to version 1 to avoid protocol version mismatches
		state->screencopy_manager = wl_registry_bind(registry, name,
			&zwlr_screencopy_manager_v1_interface, 1);
	}
	else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
		state->layer_shell = wl_registry_bind(registry, name,
			&zwlr_layer_shell_v1_interface, version);
	}
	else if (strcmp(interface, wl_compositor_interface.name) == 0) {
		state->compositor = wl_registry_bind(registry, name,
			&wl_compositor_interface, version);
	}
	else if (strcmp(interface, wl_seat_interface.name) == 0) {
		// Create a basic seat for input handling
		struct jseat *seat = calloc(1, sizeof(struct jseat));
		seat->state = state;
		seat->wl_seat = wl_registry_bind(registry, name, &wl_seat_interface, 7);
		wl_seat_add_listener(seat->wl_seat, &seat_listener, seat);
		wl_list_insert(&state->seats, &seat->link);
	}
	else if (strcmp(interface, wp_cursor_shape_manager_v1_interface.name) == 0) {
		state->cursor_shape_manager = wl_registry_bind(registry, name,
			&wp_cursor_shape_manager_v1_interface, version);
	}
}

void handle_global_remove(void *data, struct wl_registry *registry,
		uint32_t name) {
	// re moves
}

const struct wl_registry_listener registry_listener = {
	.global = handle_global,
	.global_remove = handle_global_remove,
};

void screencopy_frame_handle_buffer(void *data,
		struct zwlr_screencopy_frame_v1 *frame, uint32_t format, uint32_t width,
		uint32_t height, uint32_t stride) {
	struct joutput *output = data;

	output->buffer =
		create_buffer(output->state->shm, format, width, height, stride);

	if (output->buffer == NULL) {
		exit(EXIT_FAILURE);
	}

	zwlr_screencopy_frame_v1_copy(frame, output->buffer->wl_buffer);
}

void screencopy_frame_handle_flags(void *data,
		struct zwlr_screencopy_frame_v1 *frame, uint32_t flags) {
	struct joutput *output = data;
	output->screencopy_frame_flags = flags;
}

void screencopy_frame_handle_ready(void *data,
		struct zwlr_screencopy_frame_v1 *frame, uint32_t tv_sec_hi,
		uint32_t tv_sec_lo, uint32_t tv_nsec) {
	struct joutput *output = data;
	++output->state->n_done;

	if (output->buffer && output->buffer->data) {
		if (freeze_mode) {
			// Store as frozen frame for region selection
			output->frozen_buffer = output->buffer;
			output->has_frozen_frame = true;
			output->buffer = NULL; // Don't free it, we're storing it

			printf("Stored frozen frame for output (format: %d, %dx%d)\n",
				output->frozen_buffer->format,
				output->frozen_buffer->width,
				output->frozen_buffer->height);
		}
		else {
			// Normal capture - save the file
			if (!dryrun) {
				save_file(output);
			}
		}
	}

	zwlr_screencopy_frame_v1_destroy(frame);
	output->screencopy_frame = NULL;
}void screencopy_frame_handle_failed(void *data,
		struct zwlr_screencopy_frame_v1 *frame) {
	struct joutput *output = data;
	exit(EXIT_FAILURE);
}

const struct zwlr_screencopy_frame_v1_listener screencopy_frame_listener = {
	.buffer = screencopy_frame_handle_buffer,
	.flags = screencopy_frame_handle_flags,
	.ready = screencopy_frame_handle_ready,
	.failed = screencopy_frame_handle_failed,
};

void output_frame_handle_done(void *data, struct wl_callback *callback,
		uint32_t time) {
	struct joutput *output = data;
	wl_callback_destroy(callback);
	output->frame_callback = NULL;

	if (output->dirty) {
		send_frame(output);
	}
}

void send_frame(struct joutput *output) {
	struct jstate *state = output->state;

	if (!output->configured) {
		return;
	}

	int32_t buffer_width = output->width * output->scale;
	int32_t buffer_height = output->height * output->scale;

	output->current_buffer = get_next_buffer(state->shm, output->buffers,
		buffer_width, buffer_height);

	if (output->current_buffer == NULL) {
		return;
	}

	output->current_buffer->busy = true;

	cairo_identity_matrix(output->current_buffer->cairo);
	cairo_scale(output->current_buffer->cairo, output->scale, output->scale);
	render(output);

	output->frame_callback = wl_surface_frame(output->surface);

	wl_callback_add_listener(output->frame_callback,
		&output_frame_listener, output);

	wl_surface_attach(output->surface, output->current_buffer->buffer, 0, 0);
	wl_surface_damage(output->surface, 0, 0, output->width, output->height);
	wl_surface_set_buffer_scale(output->surface, output->scale);
	wl_surface_commit(output->surface);
	output->dirty = false;
}

const struct wl_callback_listener output_frame_listener = {
	.done = output_frame_handle_done,
};

// Basic keyboard handling for region selection
static void keyboard_handle_keymap(void *data, struct wl_keyboard *wl_keyboard,
		const uint32_t format, const int32_t fd, const uint32_t size) {
	struct jseat *seat = data;

	if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
		char *keymap_string = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);

		if (keymap_string != MAP_FAILED) {
			struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);

			if (context) {
				seat->xkb_keymap = xkb_keymap_new_from_string(context, keymap_string,
					XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);

				if (seat->xkb_keymap) {
					seat->xkb_state = xkb_state_new(seat->xkb_keymap);
				}

				xkb_context_unref(context);
			}
			munmap(keymap_string, size);
		}
	}

	close(fd);
}

static void keyboard_handle_enter(void *data, struct wl_keyboard *wl_keyboard,
		uint32_t serial, struct wl_surface *surface, struct wl_array *keys) {
	// Handle keyboard focus
}

static void keyboard_handle_leave(void *data, struct wl_keyboard *wl_keyboard,
		uint32_t serial, struct wl_surface *surface) {
	// Handle keyboard focus loss
}

static void keyboard_handle_key(void *data, struct wl_keyboard *wl_keyboard,
		const uint32_t serial, const uint32_t time, const uint32_t key,
		const uint32_t key_state) {
	// Handle key press/release
	if (key_state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		if (key == KEY_ESC) {
			extern bool region_running;
			region_running = false;
		}
	}
}

static void keyboard_handle_modifiers(void *data, struct wl_keyboard *wl_keyboard,
		const uint32_t serial, const uint32_t mods_depressed,
		const uint32_t mods_latched, const uint32_t mods_locked,
		const uint32_t group) {
	// Handle modifier keys
}

static void keyboard_handle_repeat_info(void *data, struct wl_keyboard *wl_keyboard,
		int32_t rate, int32_t delay) {
	// Handle key repeat info - not needed for our use case
}

static const struct wl_keyboard_listener keyboard_listener = {
	.keymap = keyboard_handle_keymap,
	.enter = keyboard_handle_enter,
	.leave = keyboard_handle_leave,
	.key = keyboard_handle_key,
	.modifiers = keyboard_handle_modifiers,
	.repeat_info = keyboard_handle_repeat_info,
};

// Basic seat handling
static void seat_handle_capabilities(void *data, struct wl_seat *wl_seat,
		uint32_t capabilities) {
	struct jseat *seat = data;

	if (capabilities & WL_SEAT_CAPABILITY_KEYBOARD) {
		seat->wl_keyboard = wl_seat_get_keyboard(wl_seat);
		wl_keyboard_add_listener(seat->wl_keyboard, &keyboard_listener, seat);
	}

	if (capabilities & WL_SEAT_CAPABILITY_POINTER) {
		seat->wl_pointer = wl_seat_get_pointer(wl_seat);
		wl_pointer_add_listener(seat->wl_pointer, &pointer_listener, seat);

		// Create cursor surface
		seat->cursor_surface = wl_compositor_create_surface(seat->state->compositor);
	}
	// TODO: Add touch handling for touch interaction
}

static void seat_handle_name(void *data, struct wl_seat *wl_seat, const char *name) {
	// Handle seat name - not needed for our use case
}

const struct wl_seat_listener seat_listener = {
	.capabilities = seat_handle_capabilities,
	.name = seat_handle_name,
};

void destroy_output(struct joutput *output) {
	if (output == NULL) {
		return;
	}

	wl_list_remove(&output->link);
	finish_buffer(&output->buffers[0]);
	finish_buffer(&output->buffers[1]);

	if (output->cursor_theme) {
		wl_cursor_theme_destroy(output->cursor_theme);
	}

	if (output->layer_surface) {
		zwlr_layer_surface_v1_destroy(output->layer_surface);
	}

	if (output->xdg_output) {
		zxdg_output_v1_destroy(output->xdg_output);
	}

	if (output->surface) {
		wl_surface_destroy(output->surface);
	}

	if (output->frame_callback) {
		wl_callback_destroy(output->frame_callback);
	}

	wl_output_destroy(output->wl_output);
	free(output->logical_geometry.label);
	free(output);
}