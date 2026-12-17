/* SPDX-License-Identifier: GPL-3.0-or-later */

/* Renders the region overlay to PNG files without touching the screen, so
 * its look can be worked on from a terminal. Not installed.
 *
 * Usage: jabo-preview OUTPUT_DIR [SCALE] [FONT] */

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "image.h"
#include "render.h"

void complain(const char *fmt, ...) {
	va_list args;

	va_start(args, fmt);
	vfprintf(stderr, fmt, args);
	va_end(args);
	fputc('\n', stderr);
}

/* Something desktop-like to select from: a wallpaper gradient, two windows
 * with rows of pretend text, a panel along the bottom. */
static struct image *fake_desktop(int w, int h) {
	struct image *img = image_new(w, h);

	if (!img) {
		return NULL;
	}

	cairo_surface_t *surface = cairo_image_surface_create_for_data(
		(unsigned char *)img->px, CAIRO_FORMAT_RGB24, w, h, w * 4);

	cairo_t *cr = cairo_create(surface);
	cairo_pattern_t *sky = cairo_pattern_create_linear(0, 0, w, h);

	cairo_pattern_add_color_stop_rgb(sky, 0.0, 0.16, 0.36, 0.62);
	cairo_pattern_add_color_stop_rgb(sky, 0.6, 0.78, 0.46, 0.34);
	cairo_pattern_add_color_stop_rgb(sky, 1.0, 0.95, 0.80, 0.45);
	cairo_set_source(cr, sky);
	cairo_paint(cr);
	cairo_pattern_destroy(sky);

	double wins[2][4] = {
		{ 0.08 * w, 0.10 * h, 0.46 * w, 0.62 * h },
		{ 0.48 * w, 0.26 * h, 0.44 * w, 0.56 * h },
	};

	for (int i = 0; i < 2; i++) {
		double x = wins[i][0], y = wins[i][1], ww = wins[i][2], wh = wins[i][3];
		double bar = 0.04 * h;

		cairo_set_source_rgb(cr, i ? 0.97 : 0.13, i ? 0.97 : 0.14, i ? 0.96 : 0.17);
		cairo_rectangle(cr, x, y, ww, wh);
		cairo_fill(cr);

		cairo_set_source_rgb(cr, i ? 0.86 : 0.20, i ? 0.87 : 0.22, i ? 0.90 : 0.27);
		cairo_rectangle(cr, x, y, ww, bar);
		cairo_fill(cr);

		for (int row = 0; row < 14; row++) {
			double len = ww * (0.30 + 0.55 * fabs(sin(row * 1.7 + i)));

			cairo_set_source_rgb(cr,
				i ? 0.25 : 0.55 + 0.3 * (row % 3 == 0),
				i ? 0.27 : 0.70,
				i ? 0.33 : 0.60 + 0.3 * (row % 4 == 1));

			cairo_rectangle(cr, x + 0.03 * ww, y + bar * 1.6 + row * 0.033 * h, len, 0.012 * h);
			cairo_fill(cr);
		}
	}

	cairo_set_source_rgb(cr, 0.10, 0.10, 0.12);
	cairo_rectangle(cr, 0, h - 0.05 * h, w, 0.05 * h);
	cairo_fill(cr);

	cairo_destroy(cr);
	cairo_surface_destroy(surface);
	image_make_opaque(img);
	return img;
}

static int shoot(const char *dir, const char *name, const struct image *shot,
		const uint32_t *backdrop, struct render_state *state, const struct rect *crop) {
	int w = shot->width, h = shot->height;
	uint32_t *canvas = malloc((size_t)w * h * 4);

	if (!canvas) {
		return 1;
	}

	memcpy(canvas, backdrop, (size_t)w * h * 4);

	cairo_surface_t *surface = cairo_image_surface_create_for_data(
		(unsigned char *)canvas, CAIRO_FORMAT_RGB24, w, h, w * 4);

	cairo_t *cr = cairo_create(surface);
	struct rectlist bounds;

	render_bounds(cr, state, &bounds);

	/* Clip exactly as the real overlay does, so anything drawn outside the
	 * declared bounds is missing here too. */
	for (int i = 0; i < bounds.n; i++) {
		cairo_rectangle(cr, bounds.r[i].x, bounds.r[i].y, bounds.r[i].w, bounds.r[i].h);
	}

	cairo_clip(cr);
	render_draw(cr, state);
	cairo_destroy(cr);

	char path[4096];
	snprintf(path, sizeof(path), "%s/%s.png", dir, name);

	cairo_surface_t *view = crop ?
		cairo_surface_create_for_rectangle(surface, crop->x, crop->y, crop->w, crop->h) :
		cairo_surface_reference(surface);

	cairo_status_t status = cairo_surface_write_to_png(view, path);
	cairo_surface_destroy(view);
	cairo_surface_destroy(surface);
	free(canvas);

	if (status != CAIRO_STATUS_SUCCESS) {
		fprintf(stderr, "%s: %s\n", path, cairo_status_to_string(status));
		return 1;
	}

	printf("%s\n", path);
	return 0;
}

int main(int argc, char **argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: %s OUTPUT_DIR [SCALE] [FONT]\n", argv[0]);
		return 1;
	}

	double scale = argc > 2 ? atof(argv[2]) : 1.0;
	const char *font = argc > 3 ? argv[3] : NULL;

	if (scale < 0.5 || scale > 4.0) {
		scale = 1.0;
	}

	int w = (int)(1280 * scale), h = (int)(720 * scale);
	struct image *shot = fake_desktop(w, h);
	uint32_t *backdrop = shot ? malloc((size_t)w * h * 4) : NULL;

	if (!backdrop) {
		return 1;
	}

	render_backdrop(shot, backdrop);

	cairo_surface_t *bright = cairo_image_surface_create_for_data(
		(unsigned char *)shot->px, CAIRO_FORMAT_RGB24, w, h, w * 4);

	struct render_state base = {
		.width = w, .height = h, .scale = scale, .bright = bright, .font = font,
	};

	int failed = 0;
	struct render_state s;

	s = base;
	s.hover = true;
	s.hover_x = 0.42 * w;
	s.hover_y = 0.40 * h;
	s.loupe = true;
	s.loupe_x = (int)s.hover_x;
	s.loupe_y = (int)s.hover_y;
	s.loupe_dx = s.loupe_dy = 1;
	failed |= shoot(argv[1], "hover", shot, backdrop, &s, NULL);
	s.hints = true;
	failed |= shoot(argv[1], "hover-hints", shot, backdrop, &s, NULL);

	/* Over a window that a click would select: the first of the two in the
	 * fake desktop. */
	s.can_snap = true;
	s.snap = true;
	s.snap_rect = (struct rect){ (int)(0.08 * w), (int)(0.10 * h), (int)(0.46 * w), (int)(0.62 * h) };
	failed |= shoot(argv[1], "snap-hints", shot, backdrop, &s, NULL);

	s = base;
	s.selecting = true;
	s.sel = (struct rect){ (int)(0.30 * w), (int)(0.22 * h), (int)(0.42 * w), (int)(0.46 * h) };
	failed |= shoot(argv[1], "select", shot, backdrop, &s, NULL);
	s.hints = true;
	failed |= shoot(argv[1], "select-hints", shot, backdrop, &s, NULL);

	/* In the middle of pulling a corner: the magnifier sits beside it, on
	 * whichever side is away from the rectangle. */
	s.hints = false;
	s.loupe = true;
	s.loupe_x = s.sel.x + s.sel.w - 1;
	s.loupe_y = s.sel.y + s.sel.h - 1;
	s.loupe_dx = s.loupe_dy = 1;
	failed |= shoot(argv[1], "drag", shot, backdrop, &s, NULL);
	s.loupe_x = s.sel.x;
	s.loupe_y = s.sel.y;
	s.loupe_dx = s.loupe_dy = -1;
	failed |= shoot(argv[1], "drag-back", shot, backdrop, &s, NULL);

	s = base;
	s.selecting = true;
	s.sel = (struct rect){ (int)(0.62 * w), (int)(0.70 * h), (int)(0.07 * w), (int)(0.28 * h) };
	failed |= shoot(argv[1], "edge", shot, backdrop, &s, NULL);

	s = base;
	s.selecting = true;
	s.sel = (struct rect){ (int)(0.50 * w), (int)(0.50 * h), (int)(22 * scale), (int)(14 * scale) };
	failed |= shoot(argv[1], "tiny", shot, backdrop, &s, NULL);

	/* Close-ups of the ornaments, where the detail can actually be judged. */
	struct rect corner = { (int)(0.30 * w - 150 * scale), (int)(0.22 * h - 90 * scale),
		(int)(420 * scale), (int)(240 * scale) };

	struct rect label = { (int)(0.51 * w - 210 * scale), (int)(0.68 * h - 150 * scale),
		(int)(420 * scale), (int)(240 * scale) };

	s = base;
	s.selecting = true;
	s.sel = (struct rect){ (int)(0.30 * w), (int)(0.22 * h), (int)(0.42 * w), (int)(0.46 * h) };
	failed |= shoot(argv[1], "detail-corner", shot, backdrop, &s, &corner);
	failed |= shoot(argv[1], "detail-label", shot, backdrop, &s, &label);

	/* With the tools out and a few things drawn: an arrow, a scribble, and
	 * a mosaic over some of the pretend text. */
	struct annots notes = {0};
	struct annot *a;

	a = annots_add(&notes, ANNOT_CENSOR, 0, 4 * scale, scale, 0.34 * w, 0.30 * h);

	if (a) {
		annot_extend(a, 0.52 * w, 0.42 * h, false);
	}

	a = annots_add(&notes, ANNOT_ARROW, annot_palette[0], 4 * scale, scale, 0.66 * w, 0.60 * h);

	if (a) {
		annot_extend(a, 0.55 * w, 0.44 * h, false);
	}

	a = annots_add(&notes, ANNOT_ARROW, annot_palette[4], 4 * scale, scale, 0.40 * w, 0.62 * h);

	if (a) {
		annot_extend(a, 0.44 * w, 0.62 * h, false);
	}

	a = annots_add(&notes, ANNOT_PENCIL, annot_palette[2], 4 * scale, scale, 0.34 * w, 0.52 * h);

	for (int i = 1; a && i < 60; i++) {
		annot_extend(a, 0.34 * w + i * 0.004 * w, 0.52 * h + sin(i * 0.4) * 0.02 * h, false);
	}

	a = annots_add(&notes, ANNOT_TEXT, annot_palette[0], 4 * scale, scale, 0.56 * w, 0.62 * h);

	if (a) {
		annot_text_append(a, "Look here\nand here");
	}

	struct rect bar = { (int)(0.51 * w - 210 * scale), (int)(0.22 * h - 90 * scale),
		(int)(420 * scale), (int)(160 * scale) };

	s = base;
	s.selecting = true;
	s.sel = (struct rect){ (int)(0.30 * w), (int)(0.22 * h), (int)(0.42 * w), (int)(0.46 * h) };
	s.notes = &notes;
	s.shot = shot;
	s.toolbar = true;
	s.palette = annot_palette;
	s.hints = true;
	failed |= shoot(argv[1], "annotate", shot, backdrop, &s, NULL);
	s.tool = ANNOT_PENCIL + 1;
	s.colour = 2;
	failed |= shoot(argv[1], "annotate-tool", shot, backdrop, &s, NULL);
	s.can_undo = true;
	s.hints = false;
	failed |= shoot(argv[1], "detail-toolbar", shot, backdrop, &s, &bar);
	s.tool = ANNOT_TEXT + 1;
	s.colour = 0;
	s.typing = true;
	s.hints = true;
	failed |= shoot(argv[1], "annotate-text", shot, backdrop, &s, NULL);
	s.typing = false;

	/* The whole screen selected: the toolbar has to come inside. */
	s.sel = (struct rect){ 0, 0, w, h };
	failed |= shoot(argv[1], "annotate-full", shot, backdrop, &s, NULL);

	/* Small selections in the corners and along the edges: the size and the
	 * toolbar have to stay off them. */
	int cw = (int)(90 * scale), ch = (int)(60 * scale);

	s.sel = (struct rect){ 0, 0, cw, ch };
	failed |= shoot(argv[1], "corner-top-left", shot, backdrop, &s, NULL);
	s.sel = (struct rect){ w - cw, 0, cw, ch };
	failed |= shoot(argv[1], "corner-top-right", shot, backdrop, &s, NULL);
	s.sel = (struct rect){ 0, h - ch, cw, ch };
	failed |= shoot(argv[1], "corner-bottom-left", shot, backdrop, &s, NULL);
	s.sel = (struct rect){ w - cw, h - ch, cw, ch };
	failed |= shoot(argv[1], "corner-bottom-right", shot, backdrop, &s, NULL);
	s.sel = (struct rect){ 0, 0, cw, h };
	failed |= shoot(argv[1], "edge-left", shot, backdrop, &s, NULL);
	s.sel = (struct rect){ w - cw, 0, cw, h };
	failed |= shoot(argv[1], "edge-right", shot, backdrop, &s, NULL);
	s.sel = (struct rect){ 0, 0, w, ch };
	failed |= shoot(argv[1], "edge-top", shot, backdrop, &s, NULL);
	s.sel = (struct rect){ 0, h - ch, w, ch };
	failed |= shoot(argv[1], "edge-bottom", shot, backdrop, &s, NULL);
	annots_clear(&notes);

	/* A rectangle of a set size: following the pointer, then put down. */
	s = base;
	s.fixed = true;
	s.hints = true;
	s.hover = true;
	s.selecting = true;
	s.sel = (struct rect){ (int)(0.20 * w), (int)(0.20 * h), (int)(0.5 * w), (int)(0.5 * h) };
	failed |= shoot(argv[1], "fixed-hover", shot, backdrop, &s, NULL);
	s.hover = false;
	failed |= shoot(argv[1], "fixed", shot, backdrop, &s, NULL);

	/* Picking a colour: on the screen as it is, not on the dimmed one. */
	char colour[32];

	s = base;
	s.pick = true;
	s.hints = true;
	s.hover = true;
	s.hover_x = 0.30 * w;
	s.hover_y = 0.30 * h;
	s.loupe = true;
	s.loupe_x = (int)s.hover_x;
	s.loupe_y = (int)s.hover_y;
	s.loupe_dx = s.loupe_dy = 1;
	s.pick_pixel = shot->px[(size_t)s.loupe_y * w + s.loupe_x];
	color_text(s.pick_pixel, COLOR_HEX, colour, sizeof(colour));
	s.pick_text = colour;
	failed |= shoot(argv[1], "pick", shot, shot->px, &s, NULL);

	/* In the bottom right corner, where the magnifier and its plaque have
	 * to go to the other side of the pointer. */
	s.loupe_x = w - 20;
	s.loupe_y = h - 20;
	s.pick_pixel = shot->px[(size_t)s.loupe_y * w + s.loupe_x];
	color_text(s.pick_pixel, COLOR_RGB, colour, sizeof(colour));
	failed |= shoot(argv[1], "pick-corner", shot, shot->px, &s, NULL);

	cairo_surface_destroy(bright);
	free(backdrop);
	image_free(shot);
	return failed;
}
