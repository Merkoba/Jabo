/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_RENDER_H
#define JABO_RENDER_H

#include <cairo.h>

#include "annot.h"
#include "jabo.h"

/* Everything the region overlay looks like lives in render.c. It knows
 * nothing about Wayland: it draws one frame into a cairo context whose
 * target already holds the backdrop. All coordinates are buffer pixels. */

struct render_state {
	int width, height;       /* buffer size in pixels */
	double scale;            /* buffer pixels per logical pixel */
	cairo_surface_t *bright; /* the untouched screenshot */
	const char *font;

	bool hover;              /* pointer is here and nothing is being dragged */
	double hover_x, hover_y;

	bool selecting;
	struct rect sel;

	bool hints;              /* show the line of instructions */
	bool can_snap;           /* a click on a window selects it: say so */

	/* The rectangle has a set size: it is put down and moved, never sized.
	 * Until it is put down it follows the pointer, and then both `hover`
	 * and `selecting` are set. */
	bool fixed;

	/* Picking a colour instead of a rectangle: the magnifier is larger and
	 * names the colour of the pixel in its middle. */
	bool pick;
	uint32_t pick_pixel;
	const char *pick_text;

	/* The window a click would select, outlined. */
	bool snap;
	struct rect snap_rect;

	/* The magnifier: a close-up of the pixels around one of them, put to
	 * the side of it that loupe_dx and loupe_dy (1 or -1) point to. */
	bool loupe;
	int loupe_x, loupe_y;
	int loupe_dx, loupe_dy;

	/* What has been drawn onto the selection, and the monitor as it was,
	 * which the mosaics are made from. */
	const struct annots *notes;
	const struct image *shot;

	/* The strip of tools beside the selection: which of them is in hand
	 * (0 for none, or an annot_kind plus one), the colours on offer and
	 * the one that is chosen. */
	bool toolbar;
	int tool;
	const uint32_t *palette;
	int colour;

	/* Words are being written: the last of the notes, with a caret at its
	 * end. And whether there is anything for the undo button to take. */
	bool typing;
	bool can_undo;
};

/* Where on the toolbar a point is. */
#define RENDER_HIT_NONE (-1) /* not on it */
#define RENDER_HIT_BAR 0     /* on it, between the buttons */
#define RENDER_HIT_TOOL 1    /* plus an annot_kind */
#define RENDER_HIT_UNDO 8    /* the undo button */
#define RENDER_HIT_COLOUR 16 /* plus an index into the palette */

int render_toolbar_hit(cairo_t *cr, const struct render_state *s, double x, double y);

/* Fills dst (width * height pixels) with the darkened, drained version of
 * the screenshot that sits behind the selection. */
void render_backdrop(const struct image *shot, uint32_t *dst);

/* Lists the areas render_draw() is going to touch for this state. */
void render_bounds(cairo_t *cr, const struct render_state *s, struct rectlist *out);

void render_draw(cairo_t *cr, const struct render_state *s);

#endif
