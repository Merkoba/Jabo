/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_ANNOT_H
#define JABO_ANNOT_H

#include <cairo.h>

#include "jabo.h"

/* What can be drawn onto a selection before it is captured: arrows, freehand
 * lines, rectangles that make what is under them unreadable, and words.
 * Everything
 * is in the pixels of the monitor, and nothing here knows about Wayland. */

enum annot_kind {
	ANNOT_ARROW,  /* from the first point to the second */
	ANNOT_PENCIL, /* through every point */
	ANNOT_CENSOR, /* the rectangle between two corners, as a mosaic */
	ANNOT_TEXT,   /* words, the top left of their first line at the point */
	ANNOT_KINDS,
};

struct annot_point {
	double x, y;
};

struct annot {
	enum annot_kind kind;
	uint32_t color; /* 0xRRGGBB */
	double width;   /* of the line, in pixels */
	double scale;   /* the monitor's pixels per logical pixel */
	int n, cap;
	struct annot_point *pt;
	char *text; /* UTF-8, lines split by '\n'; only for ANNOT_TEXT */
};

struct annots {
	int n, cap;
	struct annot *a;
	const char *font; /* what words are written in, NULL for the default;
	                   * not owned, and kept by annots_clear() */
};

/* The colours on offer. */
#define ANNOT_PALETTE 8
extern const uint32_t annot_palette[ANNOT_PALETTE];

/* Reads a colour: "#e01b24", "e01b24", "#e12", or the name of one on the
 * palette: red, orange, yellow, green, blue, purple, white, black. */
bool annot_color_parse(const char *text, uint32_t *out);

/* Starts an annotation at a point and returns it, or NULL when there is no
 * memory for it. The pointer holds until the list changes again. */
struct annot *annots_add(struct annots *list, enum annot_kind kind, uint32_t color,
	double width, double scale, double x, double y);

/* Takes the annotation on to where the pointer is now. Constrained, an
 * arrow keeps to steps of 45 degrees, a pencil draws one straight line from
 * where it started, and a censored rectangle is a square. */
void annot_extend(struct annot *a, double x, double y, bool constrain);

/* Too small to be meant: an arrow without length, a rectangle without area,
 * words without a letter. */
bool annot_trivial(const struct annot *a);

/* Takes the last one away again. False when there was none. */
bool annots_undo(struct annots *list);

void annots_clear(struct annots *list);
void annots_move(struct annots *list, double dx, double dy);

/* Writing: adds UTF-8 to the end of the words, or takes their last
 * character away. False when nothing changed. */
bool annot_text_append(struct annot *a, const char *utf8);
bool annot_text_backspace(struct annot *a);

/* How big words are written for a line of this width, in pixels. */
double annot_text_size(double width);

/* Where the next character goes: the top of the caret, and how tall it is. */
void annot_text_caret(cairo_t *cr, const struct annot *a, const char *font,
	double *x, double *y, double *h);

/* The side of a mosaic's blocks for a censored rectangle of this size. */
int annot_block(int w, int h, double scale);

/* Fills dst (r.w * r.h pixels) with the mosaic of that part of the image:
 * blocks of one colour each, the average of what they cover. The rectangle
 * has to lie on the image. */
void annot_pixelate(const struct image *shot, struct rect r, int block, uint32_t *dst);

/* Draws them all, in the monitor's coordinates, over what cr already
 * holds. The mosaics are made from `shot`, the monitor as it was. */
void annots_draw(cairo_t *cr, const struct annots *list, const struct image *shot);

/* Draws them into an image that was cropped out of `shot` at x, y. */
bool annots_bake(struct image *img, const struct annots *list, const struct image *shot,
	int x, int y);

#endif
