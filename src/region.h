/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_REGION_H
#define JABO_REGION_H

#include "image.h"
#include "jabo.h"

enum region_result {
	REGION_OK,
	REGION_CANCELLED,
	REGION_ERROR,
};

struct region_options {
	bool cursor;      /* include the mouse pointer in the frozen screen */
	bool hints;       /* show a line of instructions at the bottom */
	bool magnifier;   /* show a close-up of the pixels being pointed at */
	bool snap;        /* let a click on a window select it */
	const char *font; /* NULL for the default */

	/* Hold the rectangle to this shape, width to height. Zero for any. */
	int aspect_num, aspect_den;

	/* Make the rectangle exactly this big, in the monitor's pixels, leaving
	 * only where it goes to be chosen. Zero for any size. */
	int fixed_w, fixed_h;

	/* Pick one pixel instead of a rectangle, for its colour, which the
	 * overlay names in this format. */
	bool pick;
	enum color_format color_format;

	/* What the arrow and the pencil draw with at first: a colour, as
	 * 0xRRGGBB, if one was set, and how wide a line, in logical pixels.
	 * Zero for the default width. */
	bool annotate_color_set;
	uint32_t annotate_color;
	double annotate_width;
};

struct region_pick {
	struct image *image; /* the selected pixels */
	char *output;        /* the monitor they are on; the caller frees it */
	struct rect rect;    /* and where, in that monitor's pixels */
};

/* Freezes every monitor, lets the user draw and adjust a rectangle on one of
 * them, and hands back exactly those pixels once it is confirmed. When a
 * colour is being picked that is a single pixel, taken with one click. */
enum region_result region_select(const struct region_options *opt, struct region_pick *out);

#endif
