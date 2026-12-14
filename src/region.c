/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <linux/input-event-codes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>

#include "cursor-shape-v1-client-protocol.h"
#include "image.h"
#include "kwin.h"
#include "region.h"
#include "render.h"
#include "shm.h"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

/* A click that moves less than this many pixels is not a selection. */
#define MIN_DRAG 3

struct region;

struct output {
	struct wl_list link;
	struct region *rg;
	struct wl_output *wl_output;
	char *name;

	struct image *shot;      /* the frozen monitor */
	uint32_t *backdrop;      /* its darkened twin */
	cairo_surface_t *bright; /* cairo view of shot */

	struct wl_surface *surface;
	struct zwlr_layer_surface_v1 *layer;
	struct wp_viewport *viewport;
	int logical_w, logical_h;
	bool configured;

	struct shm_buffer buffers[2];
	struct wl_callback *frame;
	bool dirty;
	struct rectlist presented; /* what the last committed frame drew */
};

struct seat {
	struct wl_list link;
	struct region *rg;
	struct wl_seat *wl_seat;
	struct wl_pointer *pointer;
	struct wl_keyboard *keyboard;
	struct wp_cursor_shape_device_v1 *shape;
};

struct region {
	struct wl_display *display;
	struct wl_registry *registry;
	struct wl_compositor *compositor;
	struct wl_shm *shm;
	struct zwlr_layer_shell_v1 *layer_shell;
	struct wp_viewporter *viewporter;
	struct wp_cursor_shape_manager_v1 *shape_manager;
	struct wl_list outputs;
	struct wl_list seats;
	const char *font;

	/* Where the pointer is, in the pixels of the output it is over. */
	struct output *focus;
	double px, py;

	/* The rectangle being dragged: an anchor and the corner that follows
	 * the pointer, both inclusive, on a single output. */
	struct output *target;
	bool dragging, moving;
	int ax, ay, cx, cy;

	bool done, cancelled, failed;
	struct rect result;
};

/* ------------------------------------------------------------------------
 * Drawing
 * --------------------------------------------------------------------- */

static void output_draw(struct output *o);

static struct rect drag_rect(const struct region *rg) {
	int x0 = rg->ax < rg->cx ? rg->ax : rg->cx;
	int y0 = rg->ay < rg->cy ? rg->ay : rg->cy;

	return (struct rect){
		x0, y0, abs(rg->cx - rg->ax) + 1, abs(rg->cy - rg->ay) + 1,
	};
}

static void restore(struct output *o, struct shm_buffer *buf, struct rect r) {
	int w = o->shot->width;

	for (int y = r.y; y < r.y + r.h; y++) {
		memcpy((uint32_t *)buf->data + (size_t)y * w + r.x,
			o->backdrop + (size_t)y * w + r.x, (size_t)r.w * 4);
	}
}

static void frame_done(void *data, struct wl_callback *callback, uint32_t time) {
	struct output *o = data;
	(void)time;

	wl_callback_destroy(callback);
	o->frame = NULL;

	if (o->dirty) {
		output_draw(o);
	}
}

static const struct wl_callback_listener frame_listener = {
	.done = frame_done,
};

static void buffer_release(void *data, struct wl_buffer *wl_buffer) {
	struct shm_buffer *buf = data;
	struct output *o = buf->owner;
	(void)wl_buffer;

	buf->busy = false;

	if (o->dirty && !o->frame && !o->rg->done) {
		output_draw(o);
	}
}

static const struct wl_buffer_listener buffer_listener = {
	.release = buffer_release,
};

static void output_draw(struct output *o) {
	struct region *rg = o->rg;

	if (!o->configured || !o->surface) {
		return;
	}

	struct shm_buffer *buf = NULL;

	for (int i = 0; i < 2; i++) {
		if (!o->buffers[i].busy) {
			buf = &o->buffers[i];
			break;
		}
	}

	if (!buf) {
		/* Both are with the compositor; buffer_release picks this up. */
		o->dirty = true;
		return;
	}

	int w = o->shot->width, h = o->shot->height;

	if (!buf->wl) {
		if (!shm_buffer_init(buf, rg->shm, w, h)) {
			complain("could not allocate a %dx%d overlay buffer", w, h);
			rg->failed = rg->done = true;
			return;
		}

		buf->owner = o;
		wl_buffer_add_listener(buf->wl, &buffer_listener, buf);
	}

	o->dirty = false;

	struct render_state state = {
		.width = w,
		.height = h,
		.scale = (double)w / o->logical_w,
		.bright = o->bright,
		.font = rg->font,
	};

	if (rg->dragging && rg->target == o) {
		state.selecting = true;
		state.sel = drag_rect(rg);
	}
	else if (!rg->dragging && rg->focus == o) {
		state.hover = true;
		state.hover_x = rg->px;
		state.hover_y = rg->py;
	}

	/* Put back the backdrop wherever this buffer last had ornaments. Only
	 * those areas and the ones about to be drawn differ from it. */
	bool full = buf->fresh;

	cairo_surface_flush(buf->surface);

	if (full) {
		memcpy(buf->data, o->backdrop, (size_t)w * h * 4);
	}
	else {
		for (int i = 0; i < buf->drawn.n; i++) {
			restore(o, buf, buf->drawn.r[i]);
		}
	}

	cairo_surface_mark_dirty(buf->surface);

	struct rectlist now;
	render_bounds(buf->cr, &state, &now);

	if (now.n > 0) {
		cairo_save(buf->cr);

		for (int i = 0; i < now.n; i++) {
			cairo_rectangle(buf->cr, now.r[i].x, now.r[i].y, now.r[i].w, now.r[i].h);
		}

		cairo_clip(buf->cr);
		render_draw(buf->cr, &state);
		cairo_restore(buf->cr);
		cairo_surface_flush(buf->surface);
	}

	wl_surface_attach(o->surface, buf->wl, 0, 0);

	if (full) {
		wl_surface_damage_buffer(o->surface, 0, 0, w, h);
	}
	else {
		for (int i = 0; i < o->presented.n; i++) {
			struct rect r = o->presented.r[i];
			wl_surface_damage_buffer(o->surface, r.x, r.y, r.w, r.h);
		}

		for (int i = 0; i < now.n; i++) {
			struct rect r = now.r[i];
			wl_surface_damage_buffer(o->surface, r.x, r.y, r.w, r.h);
		}
	}

	o->frame = wl_surface_frame(o->surface);
	wl_callback_add_listener(o->frame, &frame_listener, o);
	wl_surface_commit(o->surface);

	buf->busy = true;
	buf->fresh = false;
	buf->drawn = now;
	o->presented = now;
}

static void output_schedule(struct output *o) {
	if (!o) {
		return;
	}

	if (o->frame) {
		o->dirty = true;
	}
	else {
		output_draw(o);
	}
}

/* ------------------------------------------------------------------------
 * Layer surfaces
 * --------------------------------------------------------------------- */

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *layer,
		uint32_t serial, uint32_t width, uint32_t height) {
	struct output *o = data;

	zwlr_layer_surface_v1_ack_configure(layer, serial);

	if (width == 0 || height == 0) {
		return;
	}

	o->logical_w = (int)width;
	o->logical_h = (int)height;
	o->configured = true;

	/* The buffer is the monitor's real pixels; the viewport stretches it
	 * over the logical size, so it lands 1:1 at any scale factor. */
	wp_viewport_set_destination(o->viewport, o->logical_w, o->logical_h);
	output_schedule(o);
}

static void layer_closed(void *data, struct zwlr_layer_surface_v1 *layer) {
	struct output *o = data;
	(void)layer;

	/* The monitor went away under us. Nothing sensible is left to select. */
	o->rg->cancelled = o->rg->done = true;
}

static const struct zwlr_layer_surface_v1_listener layer_listener = {
	.configure = layer_configure,
	.closed = layer_closed,
};

static void output_show(struct output *o) {
	struct region *rg = o->rg;

	o->surface = wl_compositor_create_surface(rg->compositor);
	o->viewport = wp_viewporter_get_viewport(rg->viewporter, o->surface);

	o->layer = zwlr_layer_shell_v1_get_layer_surface(rg->layer_shell, o->surface,
		o->wl_output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "jabo");

	zwlr_layer_surface_v1_add_listener(o->layer, &layer_listener, o);

	zwlr_layer_surface_v1_set_anchor(o->layer,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);

	zwlr_layer_surface_v1_set_exclusive_zone(o->layer, -1);
	zwlr_layer_surface_v1_set_keyboard_interactivity(o->layer, 1);
	wl_surface_commit(o->surface);
}

static void output_destroy(struct output *o) {
	if (o->frame) {
		wl_callback_destroy(o->frame);
	}

	shm_buffer_finish(&o->buffers[0]);
	shm_buffer_finish(&o->buffers[1]);

	if (o->viewport) {
		wp_viewport_destroy(o->viewport);
	}

	if (o->layer) {
		zwlr_layer_surface_v1_destroy(o->layer);
	}

	if (o->surface) {
		wl_surface_destroy(o->surface);
	}

	if (o->bright) {
		cairo_surface_destroy(o->bright);
	}

	if (wl_output_get_version(o->wl_output) >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
		wl_output_release(o->wl_output);
	}
	else {
		wl_output_destroy(o->wl_output);
	}

	image_free(o->shot);
	free(o->backdrop);
	free(o->name);
	wl_list_remove(&o->link);
	free(o);
}

/* ------------------------------------------------------------------------
 * wl_output: only the name matters, it is how KWin identifies a monitor
 * --------------------------------------------------------------------- */

static void output_geometry(void *data, struct wl_output *wl_output, int32_t x, int32_t y,
		int32_t pw, int32_t ph, int32_t subpixel, const char *make, const char *model,
		int32_t transform) {
	(void)data, (void)wl_output, (void)x, (void)y, (void)pw, (void)ph;
	(void)subpixel, (void)make, (void)model, (void)transform;
}

static void output_mode(void *data, struct wl_output *wl_output, uint32_t flags,
		int32_t width, int32_t height, int32_t refresh) {
	(void)data, (void)wl_output, (void)flags, (void)width, (void)height, (void)refresh;
}

static void output_done(void *data, struct wl_output *wl_output) {
	(void)data, (void)wl_output;
}

static void output_scale(void *data, struct wl_output *wl_output, int32_t factor) {
	(void)data, (void)wl_output, (void)factor;
}

static void output_name(void *data, struct wl_output *wl_output, const char *name) {
	struct output *o = data;
	(void)wl_output;

	free(o->name);
	o->name = strdup(name);
}

static void output_description(void *data, struct wl_output *wl_output, const char *text) {
	(void)data, (void)wl_output, (void)text;
}

static const struct wl_output_listener output_listener = {
	.geometry = output_geometry,
	.mode = output_mode,
	.done = output_done,
	.scale = output_scale,
	.name = output_name,
	.description = output_description,
};

/* ------------------------------------------------------------------------
 * Pointer
 * --------------------------------------------------------------------- */

static struct output *output_from_surface(struct region *rg, struct wl_surface *surface) {
	struct output *o;

	wl_list_for_each(o, &rg->outputs, link) {
		if (o->surface == surface) {
			return o;
		}
	}

	return NULL;
}

static void pointer_moved(struct region *rg, wl_fixed_t sx, wl_fixed_t sy) {
	struct output *o = rg->focus;

	if (!o || !o->configured) {
		return;
	}

	rg->px = wl_fixed_to_double(sx) * o->shot->width / o->logical_w;
	rg->py = wl_fixed_to_double(sy) * o->shot->height / o->logical_h;

	if (!rg->dragging) {
		output_schedule(o);
		return;
	}

	/* A drag belongs to the monitor it started on. The implicit grab keeps
	 * events coming from there, with coordinates that may leave its edges. */
	if (o != rg->target) {
		return;
	}

	int nx = clampi((int)floor(rg->px), 0, o->shot->width - 1);
	int ny = clampi((int)floor(rg->py), 0, o->shot->height - 1);

	if (rg->moving) {
		rg->ax = clampi(rg->ax + (nx - rg->cx), 0, o->shot->width - 1);
		rg->ay = clampi(rg->ay + (ny - rg->cy), 0, o->shot->height - 1);
	}

	rg->cx = nx;
	rg->cy = ny;
	output_schedule(o);
}

static void pointer_enter(void *data, struct wl_pointer *pointer, uint32_t serial,
		struct wl_surface *surface, wl_fixed_t sx, wl_fixed_t sy) {
	struct seat *seat = data;
	struct region *rg = seat->rg;
	(void)pointer;

	if (seat->shape) {
		wp_cursor_shape_device_v1_set_shape(seat->shape, serial,
			WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR);
	}

	struct output *previous = rg->focus;
	rg->focus = output_from_surface(rg, surface);

	if (previous && previous != rg->focus) {
		output_schedule(previous);
	}

	pointer_moved(rg, sx, sy);
}

static void pointer_leave(void *data, struct wl_pointer *pointer, uint32_t serial,
		struct wl_surface *surface) {
	struct seat *seat = data;
	struct region *rg = seat->rg;
	struct output *o = output_from_surface(rg, surface);
	(void)pointer, (void)serial;

	if (rg->focus == o) {
		rg->focus = NULL;
	}

	output_schedule(o);
}

static void pointer_motion(void *data, struct wl_pointer *pointer, uint32_t time,
		wl_fixed_t sx, wl_fixed_t sy) {
	struct seat *seat = data;
	(void)pointer, (void)time;

	pointer_moved(seat->rg, sx, sy);
}

static void pointer_button(void *data, struct wl_pointer *pointer, uint32_t serial,
		uint32_t time, uint32_t button, uint32_t state) {
	struct seat *seat = data;
	struct region *rg = seat->rg;
	bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
	(void)pointer, (void)serial, (void)time;

	if (button == BTN_RIGHT && pressed) {
		rg->cancelled = rg->done = true;
		return;
	}

	if (button != BTN_LEFT) {
		return;
	}

	if (pressed) {
		struct output *o = rg->focus;

		if (!o || !o->configured || rg->dragging) {
			return;
		}

		rg->target = o;
		rg->dragging = true;
		rg->ax = rg->cx = clampi((int)floor(rg->px), 0, o->shot->width - 1);
		rg->ay = rg->cy = clampi((int)floor(rg->py), 0, o->shot->height - 1);
		output_schedule(o);
		return;
	}

	if (!rg->dragging) {
		return;
	}

	struct rect r = drag_rect(rg);

	if (r.w < MIN_DRAG && r.h < MIN_DRAG) {
		/* A stray click. Stay open and wait for a real drag. */
		rg->dragging = false;
		output_schedule(rg->target);
		return;
	}

	rg->result = r;
	rg->done = true;
}

static void pointer_axis(void *data, struct wl_pointer *pointer, uint32_t time,
		uint32_t axis, wl_fixed_t value) {
	(void)data, (void)pointer, (void)time, (void)axis, (void)value;
}

static void pointer_frame(void *data, struct wl_pointer *pointer) {
	(void)data, (void)pointer;
}

static void pointer_axis_source(void *data, struct wl_pointer *pointer, uint32_t source) {
	(void)data, (void)pointer, (void)source;
}

static void pointer_axis_stop(void *data, struct wl_pointer *pointer, uint32_t time,
		uint32_t axis) {
	(void)data, (void)pointer, (void)time, (void)axis;
}

static void pointer_axis_discrete(void *data, struct wl_pointer *pointer, uint32_t axis,
		int32_t discrete) {
	(void)data, (void)pointer, (void)axis, (void)discrete;
}

static const struct wl_pointer_listener pointer_listener = {
	.enter = pointer_enter,
	.leave = pointer_leave,
	.motion = pointer_motion,
	.button = pointer_button,
	.axis = pointer_axis,
	.frame = pointer_frame,
	.axis_source = pointer_axis_source,
	.axis_stop = pointer_axis_stop,
	.axis_discrete = pointer_axis_discrete,
};

/* ------------------------------------------------------------------------
 * Keyboard: raw key codes are enough for Escape and Space
 * --------------------------------------------------------------------- */

static void keyboard_keymap(void *data, struct wl_keyboard *keyboard, uint32_t format,
		int32_t fd, uint32_t size) {
	(void)data, (void)keyboard, (void)format, (void)size;
	close(fd);
}

static void keyboard_enter(void *data, struct wl_keyboard *keyboard, uint32_t serial,
		struct wl_surface *surface, struct wl_array *keys) {
	(void)data, (void)keyboard, (void)serial, (void)surface, (void)keys;
}

static void keyboard_leave(void *data, struct wl_keyboard *keyboard, uint32_t serial,
		struct wl_surface *surface) {
	struct seat *seat = data;
	(void)keyboard, (void)serial, (void)surface;

	seat->rg->moving = false;
}

static void keyboard_key(void *data, struct wl_keyboard *keyboard, uint32_t serial,
		uint32_t time, uint32_t key, uint32_t state) {
	struct seat *seat = data;
	struct region *rg = seat->rg;
	bool pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
	(void)keyboard, (void)serial, (void)time;

	if (key == KEY_ESC && pressed) {
		rg->cancelled = rg->done = true;
	}
	else if (key == KEY_SPACE) {
		rg->moving = pressed;
	}
}

static void keyboard_modifiers(void *data, struct wl_keyboard *keyboard, uint32_t serial,
		uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group) {
	(void)data, (void)keyboard, (void)serial, (void)depressed, (void)latched;
	(void)locked, (void)group;
}

static void keyboard_repeat_info(void *data, struct wl_keyboard *keyboard, int32_t rate,
		int32_t delay) {
	(void)data, (void)keyboard, (void)rate, (void)delay;
}

static const struct wl_keyboard_listener keyboard_listener = {
	.keymap = keyboard_keymap,
	.enter = keyboard_enter,
	.leave = keyboard_leave,
	.key = keyboard_key,
	.modifiers = keyboard_modifiers,
	.repeat_info = keyboard_repeat_info,
};

/* ------------------------------------------------------------------------
 * Seats and globals
 * --------------------------------------------------------------------- */

static void seat_capabilities(void *data, struct wl_seat *wl_seat, uint32_t caps) {
	struct seat *seat = data;
	struct region *rg = seat->rg;

	if ((caps & WL_SEAT_CAPABILITY_POINTER) && !seat->pointer) {
		seat->pointer = wl_seat_get_pointer(wl_seat);
		wl_pointer_add_listener(seat->pointer, &pointer_listener, seat);

		if (rg->shape_manager) {
			seat->shape = wp_cursor_shape_manager_v1_get_pointer(rg->shape_manager, seat->pointer);
		}
	}

	if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !seat->keyboard) {
		seat->keyboard = wl_seat_get_keyboard(wl_seat);
		wl_keyboard_add_listener(seat->keyboard, &keyboard_listener, seat);
	}
}

static void seat_name(void *data, struct wl_seat *wl_seat, const char *name) {
	(void)data, (void)wl_seat, (void)name;
}

static const struct wl_seat_listener seat_listener = {
	.capabilities = seat_capabilities,
	.name = seat_name,
};

static void seat_destroy(struct seat *seat) {
	if (seat->shape) {
		wp_cursor_shape_device_v1_destroy(seat->shape);
	}

	if (seat->pointer) {
		wl_pointer_release(seat->pointer);
	}

	if (seat->keyboard) {
		wl_keyboard_release(seat->keyboard);
	}

	wl_seat_release(seat->wl_seat);
	wl_list_remove(&seat->link);
	free(seat);
}

static uint32_t at_most(uint32_t version, uint32_t limit) {
	return version < limit ? version : limit;
}

static void registry_global(void *data, struct wl_registry *registry, uint32_t name,
		const char *interface, uint32_t version) {
	struct region *rg = data;

	if (strcmp(interface, wl_compositor_interface.name) == 0 && version >= 4) {
		rg->compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 4);
	}
	else if (strcmp(interface, wl_shm_interface.name) == 0) {
		rg->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
	}
	else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
		rg->layer_shell = wl_registry_bind(registry, name,
			&zwlr_layer_shell_v1_interface, at_most(version, 4));
	}
	else if (strcmp(interface, wp_viewporter_interface.name) == 0) {
		rg->viewporter = wl_registry_bind(registry, name, &wp_viewporter_interface, 1);
	}
	else if (strcmp(interface, wp_cursor_shape_manager_v1_interface.name) == 0) {
		rg->shape_manager = wl_registry_bind(registry, name,
			&wp_cursor_shape_manager_v1_interface, 1);
	}
	else if (strcmp(interface, wl_output_interface.name) == 0) {
		struct output *o = calloc(1, sizeof(*o));

		if (!o) {
			return;
		}

		o->rg = rg;
		o->wl_output = wl_registry_bind(registry, name, &wl_output_interface, at_most(version, 4));
		wl_output_add_listener(o->wl_output, &output_listener, o);
		wl_list_insert(rg->outputs.prev, &o->link);
	}
	else if (strcmp(interface, wl_seat_interface.name) == 0 && version >= 5) {
		struct seat *seat = calloc(1, sizeof(*seat));

		if (!seat) {
			return;
		}

		seat->rg = rg;
		seat->wl_seat = wl_registry_bind(registry, name, &wl_seat_interface, 5);
		wl_seat_add_listener(seat->wl_seat, &seat_listener, seat);
		wl_list_insert(rg->seats.prev, &seat->link);
	}
}

static void registry_global_remove(void *data, struct wl_registry *registry, uint32_t name) {
	(void)data, (void)registry, (void)name;
}

static const struct wl_registry_listener registry_listener = {
	.global = registry_global,
	.global_remove = registry_global_remove,
};

/* ------------------------------------------------------------------------
 * Entry point
 * --------------------------------------------------------------------- */

static bool output_freeze(struct output *o, bool cursor) {
	if (!o->name) {
		return false;
	}

	o->shot = kwin_capture_screen(o->name, cursor);

	if (!o->shot) {
		return false;
	}

	size_t count = (size_t)o->shot->width * o->shot->height;
	o->backdrop = malloc(count * 4);

	if (!o->backdrop) {
		return false;
	}

	render_backdrop(o->shot, o->backdrop);

	o->bright = cairo_image_surface_create_for_data((unsigned char *)o->shot->px,
		CAIRO_FORMAT_RGB24, o->shot->width, o->shot->height, o->shot->width * 4);

	return cairo_surface_status(o->bright) == CAIRO_STATUS_SUCCESS;
}

enum region_result region_select(bool cursor, const char *font, struct image **out) {
	struct region rg = { .font = font };
	enum region_result result = REGION_ERROR;
	struct output *o, *o_next;
	struct seat *seat, *seat_next;

	wl_list_init(&rg.outputs);
	wl_list_init(&rg.seats);

	rg.display = wl_display_connect(NULL);

	if (!rg.display) {
		complain("could not connect to the Wayland compositor");
		return REGION_ERROR;
	}

	rg.registry = wl_display_get_registry(rg.display);
	wl_registry_add_listener(rg.registry, &registry_listener, &rg);

	/* Once for the globals, once more for what they announce (output names). */
	if (wl_display_roundtrip(rg.display) < 0 || wl_display_roundtrip(rg.display) < 0) {
		complain("lost the connection to the Wayland compositor");
		goto out;
	}

	if (!rg.compositor || !rg.shm || !rg.layer_shell || !rg.viewporter) {
		complain("the compositor lacks something the region overlay needs%s%s%s%s",
			rg.compositor ? "" : " (wl_compositor v4)",
			rg.shm ? "" : " (wl_shm)",
			rg.layer_shell ? "" : " (wlr-layer-shell)",
			rg.viewporter ? "" : " (viewporter)");

		goto out;
	}

	/* Freeze every monitor before anything of ours is on screen. */
	wl_list_for_each_safe(o, o_next, &rg.outputs, link) {
		if (!output_freeze(o, cursor)) {
			output_destroy(o);
		}
	}

	if (wl_list_empty(&rg.outputs)) {
		complain("no monitor could be captured");
		goto out;
	}

	wl_list_for_each(o, &rg.outputs, link) {
		output_show(o);
	}

	while (!rg.done && wl_display_dispatch(rg.display) != -1) {
		/* Everything happens in the listeners. */
	}

	if (rg.failed) {
		result = REGION_ERROR;
	}
	else if (!rg.done) {
		complain("lost the connection to the Wayland compositor");
	}
	else if (rg.cancelled) {
		result = REGION_CANCELLED;
	}
	else {
		*out = image_crop(rg.target->shot, rg.result);
		result = *out ? REGION_OK : REGION_ERROR;
	}

out:
	wl_list_for_each_safe(o, o_next, &rg.outputs, link) {
		output_destroy(o);
	}

	wl_list_for_each_safe(seat, seat_next, &rg.seats, link) {
		seat_destroy(seat);
	}

	if (rg.shape_manager) {
		wp_cursor_shape_manager_v1_destroy(rg.shape_manager);
	}

	if (rg.viewporter) {
		wp_viewporter_destroy(rg.viewporter);
	}

	if (rg.layer_shell) {
		zwlr_layer_shell_v1_destroy(rg.layer_shell);
	}

	if (rg.shm) {
		wl_shm_destroy(rg.shm);
	}

	if (rg.compositor) {
		wl_compositor_destroy(rg.compositor);
	}

	wl_registry_destroy(rg.registry);
	wl_display_flush(rg.display);
	wl_display_disconnect(rg.display);
	return result;
}
