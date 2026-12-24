/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "annot.h"
#include "cursor-shape-v1-client-protocol.h"
#include "geom.h"
#include "image.h"
#include "capture.h"
#include "region.h"
#include "render.h"
#include "shm.h"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

/* A press that moves less than this many pixels is a click, not a drag. */
#define MIN_DRAG 3

/* How far from an edge of the selection, in logical pixels, a press still
 * takes hold of that edge. */
#define GRIP_REACH 8.0

/* Two presses on the selection this close in time and space capture it. */
#define DOUBLE_CLICK_MS 400
#define DOUBLE_CLICK_SLOP 4.0

/* How many pixels an arrow key moves the selection with Shift held. Without
 * it, it is one. */
#define BIG_STEP 10

/* The keyboard is the overlay's from the moment it is up. When it has not
 * come this many milliseconds later, something else held on to it (see
 * focus_tick), and it is asked for again: FOCUS_TRIES times at most, each
 * wait twice the one before. FOCUS_GAP is how long the overlay does without
 * in between, which is what makes the compositor hand it over anew. */
#define FOCUS_WAIT_MS 150
#define FOCUS_GAP_MS 50
#define FOCUS_TRIES 4

/* Which part of the selection the pointer is on. The edges combine into
 * corners. */
enum {
	GRIP_LEFT = 1,
	GRIP_RIGHT = 2,
	GRIP_TOP = 4,
	GRIP_BOTTOM = 8,
	GRIP_INSIDE = 16,
};

enum drag {
	DRAG_NONE,
	DRAG_NEW,  /* drawing a new rectangle */
	DRAG_SIZE, /* pulling an edge or a corner of the existing one */
	DRAG_MOVE, /* carrying the existing one around */
	DRAG_DRAW, /* drawing onto it with the tool in hand */
};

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

	struct snap snap;              /* the windows on this monitor */
	const struct rect *snap_shown; /* the one outlined in the last frame */
};

struct seat {
	struct wl_list link;
	struct region *rg;
	struct wl_seat *wl_seat;
	struct wl_pointer *pointer;
	struct wl_keyboard *keyboard;
	struct wp_cursor_shape_device_v1 *shape;
	uint32_t enter_serial;
	uint32_t cursor; /* the shape last asked for, 0 for none */
	bool ctrl_left, ctrl_right, shift_left, shift_right;
	bool has_keys; /* the keyboard is on the overlay */
	int32_t repeat_rate, repeat_delay; /* per second, and milliseconds */

	/* The keyboard's layout, which only matters for writing words. */
	struct xkb_keymap *keymap;
	struct xkb_state *xkb;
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
	const struct region_options *opt;

	/* Where the pointer is, in the pixels of the output it is over. */
	struct output *focus;
	double px, py;

	/* The selection: a rectangle on a single output. It stays up, and can
	 * be reshaped, until it is confirmed. */
	struct output *target;
	bool have;
	struct rect sel;

	/* The drag in progress. It only takes effect once the pointer has
	 * travelled MIN_DRAG, until then it is `pending` and might be a click. */
	enum drag drag;
	struct output *grab;
	int grip;
	bool pending;
	int press_x, press_y;
	uint32_t press_time;

	/* While sizing: an anchor and the corner that follows the pointer, both
	 * inclusive. An axis that is not followed keeps its extent. */
	bool follow_x, follow_y;
	int ax, ay, cx, cy;

	/* What to add to the pointer to get the corner (or, while moving, the
	 * origin), so that nothing jumps when a drag starts off-centre. */
	int off_x, off_y;

	bool space; /* held: a new rectangle is moved instead of sized */

	/* What has been drawn onto the selection, in the pixels of its monitor.
	 * The tool in hand is 0 for none or an annot_kind plus one; while there
	 * is one, a drag draws with it instead of reshaping the rectangle. */
	struct annots notes;
	int tool;
	uint32_t palette[ANNOT_PALETTE];
	int colour;
	double line; /* how wide a line is drawn, in logical pixels */

	/* While drawing: where it started, and whether the annotation that the
	 * drag is making exists yet. It is the last one on the list. */
	double draw_x, draw_y;
	bool drawing;

	/* Words are being written: the last annotation on the list is them, and
	 * the keyboard writes instead of doing what its keys otherwise do. */
	bool typing;
	struct xkb_context *xkb;

	/* The last press that landed on the selection. */
	bool clicked;
	uint32_t click_time;
	double click_x, click_y;

	/* Wayland leaves repeating a held key to the client: a timer, and the
	 * key it is repeating: an arrow, or one that writes. */
	int repeat_fd;
	uint32_t repeat_key;
	struct seat *repeat_seat;

	/* Asking for the keyboard again when it did not come: a timer, what
	 * it is waiting to do, and how often it has been tried. */
	int focus_fd;
	enum { FOCUS_IDLE, FOCUS_CHECK, FOCUS_RESTORE } focus_phase;
	int focus_tries;

	bool done, cancelled, failed;
};

/* ------------------------------------------------------------------------
 * Drawing
 * --------------------------------------------------------------------- */

static void output_draw(struct output *o);
static const struct rect *snap_under(const struct region *rg, const struct output *o);
static bool toolbar_shown(const struct region *rg, const struct output *o);

static bool shift_held(struct region *rg) {
	struct seat *seat;

	wl_list_for_each(seat, &rg->seats, link) {
		if (seat->shift_left || seat->shift_right) {
			return true;
		}
	}

	return false;
}

/* The rectangle the drag in progress makes: from the anchor to the corner,
 * held to the shape that was asked for, or to a square while Shift is down. */
static struct rect drag_rect(struct region *rg) {
	const struct image *shot = rg->grab->shot;
	int num = rg->opt->aspect_num, den = rg->opt->aspect_den;

	if (num < 1 && shift_held(rg)) {
		num = den = 1;
	}

	return rect_drag(rg->ax, rg->ay, rg->cx, rg->cy, rg->follow_x, rg->follow_y,
		num, den, shot->width, shot->height);
}

static bool is_fixed(const struct region *rg) {
	return rg->opt->fixed_w > 0 && rg->opt->fixed_h > 0;
}

/* A rectangle of the set size around the pointer, as far as the monitor
 * lets it be. */
static struct rect fixed_rect(const struct region *rg, const struct output *o) {
	int w = o->shot->width, h = o->shot->height;
	int fw = rg->opt->fixed_w < w ? rg->opt->fixed_w : w;
	int fh = rg->opt->fixed_h < h ? rg->opt->fixed_h : h;

	return (struct rect){
		clampi((int)floor(rg->px) - fw / 2, 0, w - fw),
		clampi((int)floor(rg->py) - fh / 2, 0, h - fh),
		fw, fh,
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

	if (!o->configured || !o->surface || rg->done) {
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
		.font = rg->opt->font,
		.hints = rg->opt->hints,
		.can_snap = o->snap.n > 0,
		.fixed = is_fixed(rg),
		.pick = rg->opt->pick,
	};

	char colour[32];

	if (rg->have && rg->target == o) {
		state.selecting = true;
		state.sel = rg->sel;
		state.notes = &rg->notes;
		state.shot = o->shot;
		state.toolbar = toolbar_shown(rg, o);
		state.tool = rg->tool;
		state.palette = rg->palette;
		state.colour = rg->colour;
		state.typing = rg->typing;
		state.can_undo = rg->notes.n > 0;

		/* While a corner or an edge is being pulled, a close-up of where
		 * it is, on the side away from the rectangle. */
		if (rg->opt->magnifier && rg->grab == o && !rg->pending &&
				(rg->drag == DRAG_NEW || rg->drag == DRAG_SIZE)) {
			state.loupe = true;
			/* Of the rectangle's own corner, which is not where the pointer
			 * is when a shape is being kept. */
			bool left = rg->follow_x && rg->cx < rg->ax;
			bool up = rg->follow_y && rg->cy < rg->ay;

			state.loupe_x = !rg->follow_x ? clampi((int)floor(rg->px), 0, w - 1) :
				(left ? rg->sel.x : rg->sel.x + rg->sel.w - 1);
			state.loupe_y = !rg->follow_y ? clampi((int)floor(rg->py), 0, h - 1) :
				(up ? rg->sel.y : rg->sel.y + rg->sel.h - 1);
			state.loupe_dx = left ? -1 : 1;
			state.loupe_dy = up ? -1 : 1;
		}
	}
	else if (rg->focus == o) {
		state.hover = true;
		state.hover_x = rg->px;
		state.hover_y = rg->py;

		if (state.fixed) {
			/* Not put down yet: the rectangle goes where the pointer does. */
			state.selecting = true;
			state.sel = fixed_rect(rg, o);
		}
		else if (rg->opt->magnifier || state.pick) {
			state.loupe = true;
			state.loupe_x = clampi((int)floor(rg->px), 0, w - 1);
			state.loupe_y = clampi((int)floor(rg->py), 0, h - 1);
			state.loupe_dx = state.loupe_dy = 1;
		}

		if (state.pick) {
			state.pick_pixel = o->shot->px[(size_t)state.loupe_y * w + state.loupe_x];
			color_text(state.pick_pixel, rg->opt->color_format, colour, sizeof(colour));
			state.pick_text = colour;
		}
	}

	o->snap_shown = snap_under(rg, o);

	if (o->snap_shown) {
		state.snap = true;
		state.snap_rect = *o->snap_shown;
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
		o->wl_output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "on-screen-display");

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

	snap_free(&o->snap);
	image_free(o->shot);
	free(o->backdrop);
	free(o->name);
	wl_list_remove(&o->link);
	free(o);
}

/* ------------------------------------------------------------------------
 * wl_output: only the name matters, it is how a monitor is asked for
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

/* The tools are on offer for as long as there is a rectangle to draw on
 * that is not just being drawn itself. */
static bool toolbar_shown(const struct region *rg, const struct output *o) {
	return rg->have && rg->target == o && !rg->opt->pick &&
		!(rg->drag == DRAG_NEW && !rg->pending);
}

/* What on the toolbar the pointer is over: one of RENDER_HIT_*. */
static int toolbar_hit(const struct region *rg, const struct output *o) {
	/* Where the toolbar is depends on how wide text comes out, which takes
	 * something to measure it with. Once there is a selection to have
	 * tools for, a frame has been drawn, and so there is. */
	if (!o || !o->configured || !toolbar_shown(rg, o) || !o->buffers[0].cr) {
		return RENDER_HIT_NONE;
	}

	struct render_state state = {
		.width = o->shot->width,
		.height = o->shot->height,
		.scale = (double)o->shot->width / o->logical_w,
		.font = rg->opt->font,
		.selecting = true,
		.sel = rg->sel,
		.toolbar = true,
	};

	return render_toolbar_hit(o->buffers[0].cr, &state, rg->px, rg->py);
}

static void update_cursors(struct region *rg);
static void repeat_stop(struct region *rg);

/* Stops writing. Words that came to nothing are not kept. */
static void text_finish(struct region *rg) {
	if (!rg->typing) {
		return;
	}

	rg->typing = false;

	if (rg->notes.n > 0 && annot_trivial(&rg->notes.a[rg->notes.n - 1])) {
		annots_undo(&rg->notes);
	}

	repeat_stop(rg);
	output_schedule(rg->target);
}

/* Takes back the last thing drawn or written, unless it is being drawn. */
static void undo(struct region *rg) {
	if (rg->drag == DRAG_DRAW || !annots_undo(&rg->notes)) {
		return;
	}

	/* If that was the words being written, there is no more writing. */
	if (rg->typing) {
		rg->typing = false;
		repeat_stop(rg);
	}

	output_schedule(rg->target);
}

/* Takes a tool in hand, or with 0 puts down the one that is. A stroke that
 * was being drawn goes with it, and words being written are done. */
static void set_tool(struct region *rg, int tool) {
	text_finish(rg);

	if (rg->drag == DRAG_DRAW) {
		if (rg->drawing) {
			annots_undo(&rg->notes);
		}

		rg->drag = DRAG_NONE;
		rg->pending = rg->drawing = false;
	}

	rg->tool = rg->have ? tool : 0;
	output_schedule(rg->target);
	update_cursors(rg);
}

/* Throws away what was drawn: the rectangle it was drawn on is no more. */
static void forget_notes(struct region *rg) {
	annots_clear(&rg->notes);
	rg->tool = 0;
	rg->typing = false;
}

/* What a press at the pointer's position would take hold of. */
static int grip_at(const struct region *rg, const struct output *o) {
	if (!rg->have || rg->target != o) {
		return 0;
	}

	double reach = GRIP_REACH * o->shot->width / o->logical_w;
	double x0 = rg->sel.x, x1 = rg->sel.x + rg->sel.w;
	double y0 = rg->sel.y, y1 = rg->sel.y + rg->sel.h;

	/* A rectangle of a set size has no edges to pull, only an inside. */
	if (is_fixed(rg)) {
		return rg->px >= x0 && rg->px < x1 && rg->py >= y0 && rg->py < y1 ? GRIP_INSIDE : 0;
	}

	if (rg->px < x0 - reach || rg->px > x1 + reach ||
			rg->py < y0 - reach || rg->py > y1 + reach) {
		return 0;
	}

	/* Inwards the edges reach less far on a small rectangle, so that its
	 * middle can always be grabbed to move it. */
	double in_x = fmin(reach, rg->sel.w / 4.0);
	double in_y = fmin(reach, rg->sel.h / 4.0);
	int grip = 0;

	if (rg->px < x0 + in_x) {
		grip |= GRIP_LEFT;
	}
	else if (rg->px > x1 - in_x) {
		grip |= GRIP_RIGHT;
	}

	if (rg->py < y0 + in_y) {
		grip |= GRIP_TOP;
	}
	else if (rg->py > y1 - in_y) {
		grip |= GRIP_BOTTOM;
	}

	return grip ? grip : GRIP_INSIDE;
}

/* The window a click would select: the one under the pointer, as long as
 * the pointer is not on the selection and nothing is being dragged. */
static const struct rect *snap_under(const struct region *rg, const struct output *o) {
	if (rg->focus != o || o->snap.n == 0 || (rg->drag != DRAG_NONE && !rg->pending)) {
		return NULL;
	}

	if (rg->tool || grip_at(rg, o) || toolbar_hit(rg, o) != RENDER_HIT_NONE) {
		return NULL;
	}

	return snap_at(&o->snap, (int)floor(rg->px), (int)floor(rg->py));
}

static uint32_t grip_cursor(int grip) {
	switch (grip) {
	case GRIP_INSIDE:
		return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE;
	case GRIP_LEFT:
	case GRIP_RIGHT:
		return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE;
	case GRIP_TOP:
	case GRIP_BOTTOM:
		return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE;
	case GRIP_LEFT | GRIP_TOP:
	case GRIP_RIGHT | GRIP_BOTTOM:
		return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE;
	case GRIP_RIGHT | GRIP_TOP:
	case GRIP_LEFT | GRIP_BOTTOM:
		return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE;
	default:
		return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR;
	}
}

/* Makes the pointer say what a press would do, or what the drag is doing. */
static void seat_update_cursor(struct seat *seat, bool force) {
	struct region *rg = seat->rg;

	if (!seat->shape) {
		return;
	}

	int grip = 0;
	uint32_t cursor;

	if (rg->drag != DRAG_NONE) {
		grip = rg->grip;
	}
	else if (rg->focus && rg->focus->configured && !rg->tool) {
		grip = grip_at(rg, rg->focus);
	}

	/* A button to press, something to draw on, or a part of the rectangle
	 * to take hold of. */
	if (rg->drag == DRAG_NONE && toolbar_hit(rg, rg->focus) != RENDER_HIT_NONE) {
		cursor = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER;
	}
	else if (rg->drag == DRAG_NONE && rg->tool && rg->focus && rg->focus != rg->target) {
		cursor = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NOT_ALLOWED;
	}
	else if (rg->tool == ANNOT_TEXT + 1) {
		cursor = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT;
	}
	else {
		cursor = grip_cursor(grip);
	}

	if (force || cursor != seat->cursor) {
		wp_cursor_shape_device_v1_set_shape(seat->shape, seat->enter_serial, cursor);
		seat->cursor = cursor;
	}
}

static void update_cursors(struct region *rg) {
	struct seat *seat;

	wl_list_for_each(seat, &rg->seats, link) {
		seat_update_cursor(seat, false);
	}
}

static void pointer_moved(struct region *rg, wl_fixed_t sx, wl_fixed_t sy) {
	struct output *o = rg->focus;

	if (!o || !o->configured) {
		return;
	}

	rg->px = wl_fixed_to_double(sx) * o->shot->width / o->logical_w;
	rg->py = wl_fixed_to_double(sy) * o->shot->height / o->logical_h;

	if (rg->drag == DRAG_NONE) {
		/* Over the selection's own monitor nothing follows the pointer but
		 * the outline of the window it is on. */
		if (!(rg->have && rg->target == o) || snap_under(rg, o) != o->snap_shown) {
			output_schedule(o);
		}

		return;
	}

	/* A drag belongs to the monitor it started on. The implicit grab keeps
	 * events coming from there, with coordinates that may leave its edges. */
	if (o != rg->grab) {
		return;
	}

	int w = o->shot->width, h = o->shot->height;
	int nx = (int)floor(rg->px), ny = (int)floor(rg->py);

	if (rg->pending) {
		if (abs(nx - rg->press_x) < MIN_DRAG && abs(ny - rg->press_y) < MIN_DRAG) {
			return;
		}

		rg->pending = false;

		if (rg->drag == DRAG_NEW) {
			/* Only now does the new rectangle replace the old one. */
			struct output *old = rg->have ? rg->target : NULL;

			rg->target = o;
			rg->have = true;
			forget_notes(rg);

			if (old != o) {
				output_schedule(old);
			}
		}
		else if (rg->drag == DRAG_DRAW) {
			double scale = (double)w / o->logical_w;

			rg->drawing = annots_add(&rg->notes, (enum annot_kind)(rg->tool - 1),
				rg->palette[rg->colour], rg->line * scale, scale,
				rg->draw_x, rg->draw_y) != NULL;
		}
	}

	if (rg->drag == DRAG_DRAW) {
		if (rg->drawing) {
			annot_extend(&rg->notes.a[rg->notes.n - 1], rg->px, rg->py, shift_held(rg));
		}
	}
	else if (rg->drag == DRAG_MOVE) {
		int mx = clampi(nx + rg->off_x, 0, w - rg->sel.w);
		int my = clampi(ny + rg->off_y, 0, h - rg->sel.h);

		/* What was drawn onto the rectangle goes where it goes. */
		annots_move(&rg->notes, mx - rg->sel.x, my - rg->sel.y);
		rg->sel.x = mx;
		rg->sel.y = my;
	}
	else {
		bool carry = rg->drag == DRAG_NEW && rg->space;

		if (rg->follow_x) {
			int tx = clampi(nx + rg->off_x, 0, w - 1);

			if (carry) {
				rg->ax = clampi(rg->ax + (tx - rg->cx), 0, w - 1);
			}

			rg->cx = tx;
		}

		if (rg->follow_y) {
			int ty = clampi(ny + rg->off_y, 0, h - 1);

			if (carry) {
				rg->ay = clampi(rg->ay + (ty - rg->cy), 0, h - 1);
			}

			rg->cy = ty;
		}

		rg->sel = drag_rect(rg);
	}

	output_schedule(o);
}

/* ------------------------------------------------------------------------
 * Getting the keyboard
 *
 * An overlay with exclusive keyboard focus is handed the keyboard as soon
 * as it is up, unless a popup that grabbed the input was open right then,
 * like a menu of the panel. The grab keeps the keyboard for as long as the
 * popup lives and the compositor (river, wlroots) does not make up for it
 * afterwards: it has the overlay down as focused while no key reaches it.
 * Giving the focus up and asking for it again is what gets it handed over
 * for real, once the popup is gone.
 * --------------------------------------------------------------------- */

static void focus_arm(struct region *rg, int phase, long ms) {
	struct itimerspec spec = {
		.it_value = { ms / 1000, (ms % 1000) * 1000000L },
	};

	if (rg->focus_fd < 0 || timerfd_settime(rg->focus_fd, 0, &spec, NULL) != 0) {
		phase = FOCUS_IDLE;
	}

	rg->focus_phase = phase;
}

/* Whether a keyboard that could be on the overlay is not. */
static bool focus_missing(const struct region *rg) {
	const struct seat *seat;
	bool any = false;

	wl_list_for_each(seat, &rg->seats, link) {
		if (seat->has_keys) {
			return false;
		}

		any = any || seat->keyboard;
	}

	return any;
}

static void focus_ask(struct region *rg, bool on) {
	struct output *o;

	wl_list_for_each(o, &rg->outputs, link) {
		if (o->layer && o->configured) {
			zwlr_layer_surface_v1_set_keyboard_interactivity(o->layer, on ? 1 : 0);
			wl_surface_commit(o->surface);
		}
	}
}

/* The timer went off. */
static void focus_tick(struct region *rg) {
	if (rg->focus_phase == FOCUS_RESTORE) {
		focus_ask(rg, true);
		rg->focus_tries++;
		focus_arm(rg, FOCUS_CHECK, (long)FOCUS_WAIT_MS << rg->focus_tries);
		return;
	}

	if (rg->focus_phase != FOCUS_CHECK || !focus_missing(rg) ||
			rg->focus_tries >= FOCUS_TRIES) {
		rg->focus_phase = FOCUS_IDLE;
		return;
	}

	focus_ask(rg, false);
	focus_arm(rg, FOCUS_RESTORE, FOCUS_GAP_MS);
}

/* The pointer came to the overlay or pressed on it, which a popup's grab
 * does not let through: if the keyboard is still missing, this is the
 * moment it can be had. */
static void focus_nudge(struct region *rg) {
	if (rg->focus_phase == FOCUS_IDLE && focus_missing(rg)) {
		rg->focus_tries = FOCUS_TRIES - 1;
		focus_arm(rg, FOCUS_CHECK, 1);
	}
}

static void pointer_enter(void *data, struct wl_pointer *pointer, uint32_t serial,
		struct wl_surface *surface, wl_fixed_t sx, wl_fixed_t sy) {
	struct seat *seat = data;
	struct region *rg = seat->rg;
	(void)pointer;

	struct output *previous = rg->focus;
	rg->focus = output_from_surface(rg, surface);

	if (previous && previous != rg->focus) {
		output_schedule(previous);
	}

	pointer_moved(rg, sx, sy);

	seat->enter_serial = serial;
	seat_update_cursor(seat, true);
	focus_nudge(rg);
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
	seat_update_cursor(seat, false);
}

/* Takes the pixel under the pointer, and with that the overlay is done. */
static void pick_pixel(struct region *rg, struct output *o) {
	rg->target = o;
	rg->have = true;
	rg->sel = (struct rect){
		clampi((int)floor(rg->px), 0, o->shot->width - 1),
		clampi((int)floor(rg->py), 0, o->shot->height - 1), 1, 1,
	};
	rg->done = true;
}

/* Puts a rectangle of the set size down around the pointer, replacing any
 * earlier one. */
static void fixed_place(struct region *rg, struct output *o) {
	struct output *old = rg->have ? rg->target : NULL;

	rg->target = o;
	rg->have = true;
	rg->sel = fixed_rect(rg, o);
	forget_notes(rg);

	if (old != o) {
		output_schedule(old);
	}

	output_schedule(o);
}

static void drag_begin(struct region *rg, struct output *o, uint32_t time) {
	if (rg->opt->pick) {
		pick_pixel(rg, o);
		return;
	}

	int hit = toolbar_hit(rg, o);
	int x = (int)floor(rg->px), y = (int)floor(rg->py);

	/* A press on the toolbar is a button pressed, and nothing more. */
	if (hit != RENDER_HIT_NONE) {
		rg->clicked = false;

		if (hit >= RENDER_HIT_COLOUR) {
			rg->colour = clampi(hit - RENDER_HIT_COLOUR, 0, ANNOT_PALETTE - 1);

			/* Words being written take the colour too. */
			if (rg->typing) {
				rg->notes.a[rg->notes.n - 1].color = rg->palette[rg->colour];
			}

			output_schedule(o);
		}
		else if (hit == RENDER_HIT_UNDO) {
			undo(rg);
		}
		else if (hit >= RENDER_HIT_TOOL) {
			int tool = hit - RENDER_HIT_TOOL + 1;
			set_tool(rg, rg->tool == tool ? 0 : tool);
		}

		return;
	}

	/* With a tool in hand a drag draws, wherever on the selection's monitor
	 * it starts: what is drawn ends at the frame anyway. */
	if (rg->tool) {
		rg->clicked = false;

		if (o != rg->target) {
			return;
		}

		/* Words start where the click is, and the ones before are done. */
		if (rg->tool == ANNOT_TEXT + 1) {
			double scale = (double)o->shot->width / o->logical_w;

			text_finish(rg);
			rg->typing = annots_add(&rg->notes, ANNOT_TEXT, rg->palette[rg->colour],
				rg->line * scale, scale, rg->px, rg->py) != NULL;
			output_schedule(o);
			return;
		}

		rg->drag = DRAG_DRAW;
		rg->grab = o;
		rg->grip = 0;
		rg->pending = true;
		rg->drawing = false;
		rg->press_x = x;
		rg->press_y = y;
		rg->press_time = time;
		rg->draw_x = rg->px;
		rg->draw_y = rg->py;
		return;
	}

	int grip = grip_at(rg, o);

	/* A press on the dark puts the rectangle of a set size there, and has
	 * hold of it from then on: it is the first half of a double click, and
	 * the start of a move. */
	if (grip == 0 && is_fixed(rg)) {
		fixed_place(rg, o);
		grip = GRIP_INSIDE;
		rg->clicked = false;
	}

	if (grip) {
		double slop = DOUBLE_CLICK_SLOP * o->shot->width / o->logical_w;

		if (rg->clicked && time - rg->click_time <= DOUBLE_CLICK_MS &&
				fabs(rg->px - rg->click_x) <= slop && fabs(rg->py - rg->click_y) <= slop) {
			rg->done = true;
			return;
		}

		rg->click_time = time;
		rg->click_x = rg->px;
		rg->click_y = rg->py;
	}

	rg->clicked = grip != 0;
	rg->grab = o;
	rg->grip = grip;
	rg->pending = true;
	rg->press_x = x;
	rg->press_y = y;
	rg->press_time = time;

	if (grip == 0) {
		rg->drag = DRAG_NEW;
		rg->follow_x = rg->follow_y = true;
		rg->ax = rg->cx = clampi(x, 0, o->shot->width - 1);
		rg->ay = rg->cy = clampi(y, 0, o->shot->height - 1);
		rg->off_x = rg->off_y = 0;
		return;
	}

	if (grip == GRIP_INSIDE) {
		rg->drag = DRAG_MOVE;
		rg->off_x = rg->sel.x - x;
		rg->off_y = rg->sel.y - y;
		return;
	}

	/* The opposite side stays put; an axis without a grip keeps both. */
	int left = rg->sel.x, right = rg->sel.x + rg->sel.w - 1;
	int top = rg->sel.y, bottom = rg->sel.y + rg->sel.h - 1;

	rg->drag = DRAG_SIZE;
	rg->follow_x = grip & (GRIP_LEFT | GRIP_RIGHT);
	rg->follow_y = grip & (GRIP_TOP | GRIP_BOTTOM);
	rg->ax = (grip & GRIP_LEFT) ? right : left;
	rg->cx = (grip & GRIP_LEFT) ? left : right;
	rg->ay = (grip & GRIP_TOP) ? bottom : top;
	rg->cy = (grip & GRIP_TOP) ? top : bottom;
	rg->off_x = rg->cx - x;
	rg->off_y = rg->cy - y;
}

static void drag_end(struct region *rg) {
	if (rg->drag == DRAG_DRAW) {
		struct output *o = rg->grab;
		double scale = (double)o->shot->width / o->logical_w;

		/* A click with the pencil leaves a dot; an arrow or a rectangle of
		 * no size was not meant. */
		if (rg->pending && rg->tool == ANNOT_PENCIL + 1) {
			annots_add(&rg->notes, ANNOT_PENCIL, rg->palette[rg->colour],
				rg->line * scale, scale, rg->draw_x, rg->draw_y);
		}
		else if (rg->drawing && annot_trivial(&rg->notes.a[rg->notes.n - 1])) {
			annots_undo(&rg->notes);
		}

		rg->drag = DRAG_NONE;
		rg->pending = rg->drawing = false;
		output_schedule(o);
		return;
	}

	bool drew = rg->drag == DRAG_NEW && !rg->pending;
	bool click = rg->drag == DRAG_NEW && rg->pending;
	struct output *o = rg->grab;
	const struct rect *window = click ? snap_under(rg, o) : NULL;

	rg->drag = DRAG_NONE;
	rg->pending = false;

	/* Dragged out and back to nothing: treat it as no selection at all. */
	if (drew && rg->sel.w < MIN_DRAG && rg->sel.h < MIN_DRAG) {
		rg->have = false;
	}

	/* A click on a window selects it. It also counts as the first half of
	 * a double click, so that two clicks capture a window outright. */
	if (window) {
		struct output *old = rg->have ? rg->target : NULL;

		rg->target = o;
		rg->have = true;
		rg->sel = *window;
		forget_notes(rg);
		rg->clicked = true;
		rg->click_time = rg->press_time;
		rg->click_x = rg->px;
		rg->click_y = rg->py;

		if (old != o) {
			output_schedule(old);
		}
	}

	/* Whatever followed the drag around is gone now. */
	output_schedule(o);
}

static void pointer_button(void *data, struct wl_pointer *pointer, uint32_t serial,
		uint32_t time, uint32_t button, uint32_t state) {
	struct seat *seat = data;
	struct region *rg = seat->rg;
	bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
	(void)pointer, (void)serial;

	if (pressed) {
		focus_nudge(rg);
	}

	if (button == BTN_RIGHT && pressed) {
		/* The first one only puts the tool down: what was drawn is not to
		 * be lost to a slip of the finger. */
		if (rg->tool) {
			set_tool(rg, 0);
		}
		else {
			rg->cancelled = rg->done = true;
		}

		return;
	}

	if (button != BTN_LEFT) {
		return;
	}

	if (pressed) {
		struct output *o = rg->focus;

		if (o && o->configured && rg->drag == DRAG_NONE) {
			drag_begin(rg, o, time);
		}
	}
	else if (rg->drag != DRAG_NONE) {
		drag_end(rg);
	}

	seat_update_cursor(seat, false);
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
 * Keyboard: raw key codes are enough for the handful of keys that matter,
 * and the layout only comes into it for writing words
 * --------------------------------------------------------------------- */

static bool is_arrow(uint32_t key) {
	return key == KEY_LEFT || key == KEY_RIGHT || key == KEY_UP || key == KEY_DOWN;
}

/* An arrow key moves the selection, or with Control held its bottom right
 * corner, by one pixel. Shift makes the steps bigger. */
static void nudge(struct region *rg, struct seat *seat, uint32_t key) {
	if (!rg->have || rg->drag != DRAG_NONE) {
		return;
	}

	struct output *o = rg->target;
	int w = o->shot->width, h = o->shot->height;
	int step = seat->shift_left || seat->shift_right ? BIG_STEP : 1;
	int dx = key == KEY_LEFT ? -step : (key == KEY_RIGHT ? step : 0);
	int dy = key == KEY_UP ? -step : (key == KEY_DOWN ? step : 0);

	int num = rg->opt->aspect_num, den = rg->opt->aspect_den;

	if ((seat->ctrl_left || seat->ctrl_right) && is_fixed(rg)) {
		return;
	}

	if ((seat->ctrl_left || seat->ctrl_right) && num > 0 && den > 0) {
		/* The other side follows, and a step that would push either off
		 * the monitor is not taken. */
		int nw = dx ? rg->sel.w + dx : (int)lround((double)(rg->sel.h + dy) * num / den);
		int nh = dx ? (int)lround((double)(rg->sel.w + dx) * den / num) : rg->sel.h + dy;

		if (nw >= 1 && nh >= 1 && rg->sel.x + nw <= w && rg->sel.y + nh <= h) {
			rg->sel.w = nw;
			rg->sel.h = nh;
		}
	}
	else if (seat->ctrl_left || seat->ctrl_right) {
		rg->sel.w = clampi(rg->sel.w + dx, 1, w - rg->sel.x);
		rg->sel.h = clampi(rg->sel.h + dy, 1, h - rg->sel.y);
	}
	else {
		int mx = clampi(rg->sel.x + dx, 0, w - rg->sel.w);
		int my = clampi(rg->sel.y + dy, 0, h - rg->sel.h);

		annots_move(&rg->notes, mx - rg->sel.x, my - rg->sel.y);
		rg->sel.x = mx;
		rg->sel.y = my;
	}

	output_schedule(o);

	/* The selection may have moved out from under a pointer, or into it. */
	update_cursors(rg);
}

static void repeat_stop(struct region *rg) {
	struct itimerspec never = {0};

	rg->repeat_key = 0;
	rg->repeat_seat = NULL;

	if (rg->repeat_fd >= 0) {
		timerfd_settime(rg->repeat_fd, 0, &never, NULL);
	}
}

static void repeat_start(struct region *rg, struct seat *seat, uint32_t key) {
	repeat_stop(rg);

	if (rg->repeat_fd < 0 || seat->repeat_rate <= 0) {
		return;
	}

	long delay = seat->repeat_delay > 0 ? seat->repeat_delay : 1;
	long gap = 1000000000L / seat->repeat_rate;

	struct itimerspec spec = {
		.it_value = { delay / 1000, (delay % 1000) * 1000000L },
		.it_interval = { gap / 1000000000L, gap % 1000000000L },
	};

	if (timerfd_settime(rg->repeat_fd, 0, &spec, NULL) == 0) {
		rg->repeat_key = key;
		rg->repeat_seat = seat;
	}
}

static void seat_forget_keymap(struct seat *seat) {
	if (seat->xkb) {
		xkb_state_unref(seat->xkb);
		seat->xkb = NULL;
	}

	if (seat->keymap) {
		xkb_keymap_unref(seat->keymap);
		seat->keymap = NULL;
	}
}

static void keyboard_keymap(void *data, struct wl_keyboard *keyboard, uint32_t format,
		int32_t fd, uint32_t size) {
	struct seat *seat = data;
	(void)keyboard;

	seat_forget_keymap(seat);

	/* Without it the keys still do everything but write. */
	if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 && seat->rg->xkb && size > 0) {
		char *map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);

		if (map != MAP_FAILED) {
			seat->keymap = xkb_keymap_new_from_buffer(seat->rg->xkb, map, strnlen(map, size),
				XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
			munmap(map, size);
		}

		if (seat->keymap) {
			seat->xkb = xkb_state_new(seat->keymap);
		}
	}

	close(fd);
}

static bool is_modifier(uint32_t key) {
	return key == KEY_LEFTCTRL || key == KEY_RIGHTCTRL || key == KEY_LEFTSHIFT ||
		key == KEY_RIGHTSHIFT || key == KEY_LEFTALT || key == KEY_RIGHTALT ||
		key == KEY_LEFTMETA || key == KEY_RIGHTMETA || key == KEY_CAPSLOCK ||
		key == KEY_COMPOSE;
}

/* A key pressed while words are being written. True when it was taken for
 * that, and is to do nothing else. */
static bool text_key(struct region *rg, struct seat *seat, uint32_t key, bool repeat) {
	struct annot *a = &rg->notes.a[rg->notes.n - 1];
	bool enter = key == KEY_ENTER || key == KEY_KPENTER;
	bool changed = false;

	if (is_modifier(key)) {
		return false;
	}

	/* Done with these words, though not with the tool. Shift+Enter is a
	 * new line instead. */
	if (key == KEY_ESC || (enter && !seat->shift_left && !seat->shift_right)) {
		text_finish(rg);
		return true;
	}

	if (enter) {
		changed = annot_text_append(a, "\n");
	}
	else if (key == KEY_BACKSPACE) {
		changed = annot_text_backspace(a);
	}
	else if (seat->xkb) {
		char utf8[64];

		xkb_state_key_get_utf8(seat->xkb, key + 8, utf8, sizeof(utf8));

		/* Control characters, from Tab or Delete, are not written. */
		if ((unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f) {
			changed = annot_text_append(a, utf8);
		}
	}

	if (!repeat && !enter && seat->keymap && xkb_keymap_key_repeats(seat->keymap, key + 8)) {
		repeat_start(rg, seat, key);
	}

	if (changed) {
		output_schedule(rg->target);
	}

	/* Any other key, an arrow or a space, is taken too: it would otherwise
	 * move the selection out from under the words. */
	return true;
}

/* What a held key does again, each time the timer goes off. */
static void key_repeat(struct region *rg, struct seat *seat, uint32_t key) {
	if (rg->typing) {
		text_key(rg, seat, key, true);
	}
	else if (is_arrow(key)) {
		nudge(rg, seat, key);
	}
}

static void keyboard_enter(void *data, struct wl_keyboard *keyboard, uint32_t serial,
		struct wl_surface *surface, struct wl_array *keys) {
	struct seat *seat = data;
	uint32_t *key;
	(void)keyboard, (void)serial, (void)surface;

	seat->has_keys = true;

	/* Control or Shift may already be down when the overlay takes the
	 * keyboard. */
	seat->ctrl_left = seat->ctrl_right = false;
	seat->shift_left = seat->shift_right = false;
	wl_array_for_each(key, keys) {
		if (*key == KEY_LEFTCTRL) {
			seat->ctrl_left = true;
		}
		else if (*key == KEY_RIGHTCTRL) {
			seat->ctrl_right = true;
		}
		else if (*key == KEY_LEFTSHIFT) {
			seat->shift_left = true;
		}
		else if (*key == KEY_RIGHTSHIFT) {
			seat->shift_right = true;
		}
	}
}

static void keyboard_leave(void *data, struct wl_keyboard *keyboard, uint32_t serial,
		struct wl_surface *surface) {
	struct seat *seat = data;
	(void)keyboard, (void)serial, (void)surface;

	seat->has_keys = false;
	seat->rg->space = false;
	seat->ctrl_left = seat->ctrl_right = false;
	seat->shift_left = seat->shift_right = false;

	if (seat->rg->repeat_seat == seat) {
		repeat_stop(seat->rg);
	}
}

static void keyboard_key(void *data, struct wl_keyboard *keyboard, uint32_t serial,
		uint32_t time, uint32_t key, uint32_t state) {
	struct seat *seat = data;
	struct region *rg = seat->rg;
	bool pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
	(void)keyboard, (void)serial, (void)time;

	bool ctrl = seat->ctrl_left || seat->ctrl_right;

	if (!pressed && rg->repeat_key == key && rg->repeat_seat == seat) {
		repeat_stop(rg);
	}

	/* While words are being written the keys write them, all but those
	 * held with Control, which still undo and capture. */
	if (pressed && rg->typing && !ctrl && text_key(rg, seat, key, false)) {
		return;
	}

	if (key == KEY_ESC && pressed) {
		if (rg->tool) {
			set_tool(rg, 0);
		}
		else {
			rg->cancelled = rg->done = true;
		}
	}
	else if ((key == KEY_A || key == KEY_P || key == KEY_R || key == KEY_T) && !ctrl) {
		int tool = (key == KEY_A ? ANNOT_ARROW : key == KEY_P ? ANNOT_PENCIL :
			key == KEY_R ? ANNOT_CENSOR : ANNOT_TEXT) + 1;

		/* The key of the tool in hand puts it down again. */
		if (pressed && rg->have && !rg->opt->pick &&
				(rg->drag == DRAG_NONE || rg->drag == DRAG_DRAW)) {
			set_tool(rg, rg->tool == tool ? 0 : tool);
		}
	}
	else if (key == KEY_Z && ctrl) {
		if (pressed) {
			undo(rg);
		}
	}
	else if (key == KEY_LEFTCTRL) {
		seat->ctrl_left = pressed;
	}
	else if (key == KEY_RIGHTCTRL) {
		seat->ctrl_right = pressed;
	}
	else if (key == KEY_LEFTSHIFT || key == KEY_RIGHTSHIFT) {
		if (key == KEY_LEFTSHIFT) {
			seat->shift_left = pressed;
		}
		else {
			seat->shift_right = pressed;
		}

		/* Shift squares a rectangle that is being drawn or pulled, and lets
		 * go of it again, without waiting for the pointer to move. */
		if ((rg->drag == DRAG_NEW || rg->drag == DRAG_SIZE) && !rg->pending) {
			rg->sel = drag_rect(rg);
			output_schedule(rg->grab);
		}
		else if (rg->drag == DRAG_DRAW && rg->drawing) {
			annot_extend(&rg->notes.a[rg->notes.n - 1], rg->px, rg->py, shift_held(rg));
			output_schedule(rg->grab);
		}
	}
	else if (is_arrow(key)) {
		if (pressed) {
			nudge(rg, seat, key);
			repeat_start(rg, seat, key);
		}
	}
	else if ((key == KEY_ENTER || key == KEY_KPENTER
			|| (key == KEY_S && (seat->ctrl_left || seat->ctrl_right))) && pressed) {
		struct output *o = rg->focus;
		bool aimed = o && o->configured;

		/* Confirms whatever is selected, also in the middle of a drag. With
		 * nothing selected it takes what the pointer is showing, where that
		 * is all there is to choose: a pixel, or a rectangle of a set size. */
		if (rg->opt->pick) {
			if (aimed) {
				pick_pixel(rg, o);
			}
		}
		else if (rg->have) {
			text_finish(rg);
			rg->done = true;
		}
		else if (aimed && is_fixed(rg)) {
			fixed_place(rg, o);
			rg->done = true;
		}
	}
	else if (key == KEY_SPACE) {
		rg->space = pressed;
	}
}

static void keyboard_modifiers(void *data, struct wl_keyboard *keyboard, uint32_t serial,
		uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group) {
	struct seat *seat = data;
	(void)keyboard, (void)serial;

	if (seat->xkb) {
		xkb_state_update_mask(seat->xkb, depressed, latched, locked, 0, 0, group);
	}
}

static void keyboard_repeat_info(void *data, struct wl_keyboard *keyboard, int32_t rate,
		int32_t delay) {
	struct seat *seat = data;
	(void)keyboard;

	seat->repeat_rate = rate;
	seat->repeat_delay = delay;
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
	if (seat->rg->repeat_seat == seat) {
		repeat_stop(seat->rg);
	}

	if (seat->shape) {
		wp_cursor_shape_device_v1_destroy(seat->shape);
	}

	if (seat->pointer) {
		wl_pointer_release(seat->pointer);
	}

	if (seat->keyboard) {
		wl_keyboard_release(seat->keyboard);
	}

	seat_forget_keymap(seat);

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
		seat->repeat_rate = 25;
		seat->repeat_delay = 500;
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

static bool output_freeze(struct output *o, bool cursor, bool pick) {
	if (!o->name) {
		return false;
	}

	o->shot = capture_screen(o->name, cursor);

	if (!o->shot) {
		return false;
	}

	size_t count = (size_t)o->shot->width * o->shot->height;
	o->backdrop = malloc(count * 4);

	if (!o->backdrop) {
		return false;
	}

	/* A colour is picked from the screen as it is, not from a dimmed one. */
	if (pick) {
		memcpy(o->backdrop, o->shot->px, count * 4);
	}
	else {
		render_backdrop(o->shot, o->backdrop);
	}

	o->bright = cairo_image_surface_create_for_data((unsigned char *)o->shot->px,
		CAIRO_FORMAT_RGB24, o->shot->width, o->shot->height, o->shot->width * 4);

	return cairo_surface_status(o->bright) == CAIRO_STATUS_SUCCESS;
}

/* Waits for something to happen, on the compositor's side or the repeat
 * timer's, and deals with it. Returns false when the connection is gone. */
static bool pump(struct region *rg) {
	struct wl_display *display = rg->display;

	while (wl_display_prepare_read(display) != 0) {
		if (wl_display_dispatch_pending(display) < 0) {
			return false;
		}
	}

	if (rg->done) {
		wl_display_cancel_read(display);
		return true;
	}

	if (wl_display_flush(display) < 0 && errno != EAGAIN) {
		wl_display_cancel_read(display);
		return false;
	}

	/* poll() passes over a descriptor that is not there. */
	struct pollfd fds[3] = {
		{ .fd = wl_display_get_fd(display), .events = POLLIN },
		{ .fd = rg->repeat_fd, .events = POLLIN },
		{ .fd = rg->focus_fd, .events = POLLIN },
	};

	while (poll(fds, 3, -1) < 0) {
		if (errno != EINTR) {
			wl_display_cancel_read(display);
			return false;
		}
	}

	if (fds[0].revents & POLLIN) {
		if (wl_display_read_events(display) < 0) {
			return false;
		}
	}
	else {
		wl_display_cancel_read(display);

		if (fds[0].revents & (POLLERR | POLLHUP)) {
			return false;
		}
	}

	if (wl_display_dispatch_pending(display) < 0) {
		return false;
	}

	uint64_t ticks;

	if (fds[2].revents & POLLIN) {
		if (read(rg->focus_fd, &ticks, sizeof(ticks)) == sizeof(ticks)) {
			focus_tick(rg);
		}
	}

	if (fds[1].revents & POLLIN) {

		/* However many ticks piled up, one step: a slow frame should not
		 * make the selection leap. */
		if (read(rg->repeat_fd, &ticks, sizeof(ticks)) == sizeof(ticks) &&
				rg->repeat_key && rg->repeat_seat) {
			key_repeat(rg, rg->repeat_seat, rg->repeat_key);
		}
	}

	return true;
}

enum region_result region_select(const struct region_options *opt, struct region_pick *out) {
	struct region rg = { .opt = opt, .repeat_fd = -1, .focus_fd = -1 };
	enum region_result result = REGION_ERROR;
	struct output *o, *o_next;
	struct seat *seat, *seat_next;

	wl_list_init(&rg.outputs);
	wl_list_init(&rg.seats);
	rg.notes.font = opt->font;
	rg.xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);

	/* The colour that was asked for is the one in hand at first. If it is
	 * not on the palette it takes the place of the first one there. */
	memcpy(rg.palette, annot_palette, sizeof(rg.palette));
	rg.line = opt->annotate_width > 0.0 ? opt->annotate_width : 4.0;

	if (opt->annotate_color_set) {
		int at = 0;

		for (int i = 0; i < ANNOT_PALETTE; i++) {
			if (rg.palette[i] == opt->annotate_color) {
				at = i;
			}
		}

		rg.palette[at] = opt->annotate_color;
		rg.colour = at;
	}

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
		if (!output_freeze(o, opt->cursor, opt->pick)) {
			output_destroy(o);
		}
	}

	if (wl_list_empty(&rg.outputs)) {
		complain("no monitor could be captured");
		goto out;
	}

	/* Where the windows are, also from before the overlay: it would be one
	 * of them. Doing without is fine. */
	if (opt->snap && !opt->pick && !is_fixed(&rg)) {
		char *layout = capture_layout();

		if (layout) {
			wl_list_for_each(o, &rg.outputs, link) {
				snap_build(layout, o->name, o->shot->width, o->shot->height, &o->snap);
			}

			free(layout);
		}
	}

	/* Nothing more is captured: the connection that did it would only
	 * sit there unread for as long as the overlay is up. */
	capture_close();

	rg.repeat_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);

	rg.focus_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);

	wl_list_for_each(o, &rg.outputs, link) {
		output_show(o);
	}

	focus_arm(&rg, FOCUS_CHECK, FOCUS_WAIT_MS);

	while (!rg.done && pump(&rg)) {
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
		text_finish(&rg);
		out->image = image_crop(rg.target->shot, rg.sel);
		out->output = strdup(rg.target->name);
		out->rect = rg.sel;
		result = out->image ? REGION_OK : REGION_ERROR;

		/* Better no picture than one with something left readable that was
		 * meant to be hidden. */
		if (out->image && rg.notes.n > 0 &&
				!annots_bake(out->image, &rg.notes, rg.target->shot, rg.sel.x, rg.sel.y)) {
			complain("could not draw the annotations onto the picture");
			image_free(out->image);
			out->image = NULL;
			result = REGION_ERROR;
		}
	}

out:
	annots_clear(&rg.notes);

	wl_list_for_each_safe(o, o_next, &rg.outputs, link) {
		output_destroy(o);
	}

	wl_list_for_each_safe(seat, seat_next, &rg.seats, link) {
		seat_destroy(seat);
	}

	if (rg.repeat_fd >= 0) {
		close(rg.repeat_fd);
	}

	if (rg.focus_fd >= 0) {
		close(rg.focus_fd);
	}

	if (rg.xkb) {
		xkb_context_unref(rg.xkb);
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
