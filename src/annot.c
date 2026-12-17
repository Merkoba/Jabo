/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "annot.h"

const uint32_t annot_palette[ANNOT_PALETTE] = {
	0xe01b24, /* red */
	0xff7800, /* orange */
	0xf6d32d, /* yellow */
	0x33d17a, /* green */
	0x3584e4, /* blue */
	0x9141ac, /* purple */
	0xffffff, /* white */
	0x1a1a1a, /* black */
};

static const char *const palette_names[ANNOT_PALETTE] = {
	"red", "orange", "yellow", "green", "blue", "purple", "white", "black",
};

bool annot_color_parse(const char *text, uint32_t *out) {
	if (!text) {
		return false;
	}

	for (int i = 0; i < ANNOT_PALETTE; i++) {
		if (strcasecmp(text, palette_names[i]) == 0) {
			*out = annot_palette[i];
			return true;
		}
	}

	if (*text == '#') {
		text++;
	}

	size_t len = strlen(text);
	uint32_t v = 0;

	if (len != 3 && len != 6) {
		return false;
	}

	for (size_t i = 0; i < len; i++) {
		int c = tolower((unsigned char)text[i]);
		uint32_t digit;

		if (c >= '0' && c <= '9') {
			digit = (uint32_t)(c - '0');
		}
		else if (c >= 'a' && c <= 'f') {
			digit = (uint32_t)(c - 'a' + 10);
		}
		else {
			return false;
		}

		/* Three digits are six with each one doubled. */
		v = len == 3 ? (v << 8) | (digit * 17) : (v << 4) | digit;
	}

	*out = v;
	return true;
}

/* ------------------------------------------------------------------------
 * The list
 * --------------------------------------------------------------------- */

static bool push_point(struct annot *a, double x, double y) {
	if (a->n == a->cap) {
		int cap = a->cap ? a->cap * 2 : 16;
		struct annot_point *pt = realloc(a->pt, (size_t)cap * sizeof(*pt));

		if (!pt) {
			return false;
		}

		a->pt = pt;
		a->cap = cap;
	}

	a->pt[a->n++] = (struct annot_point){ x, y };
	return true;
}

struct annot *annots_add(struct annots *list, enum annot_kind kind, uint32_t color,
		double width, double scale, double x, double y) {
	if (list->n == list->cap) {
		int cap = list->cap ? list->cap * 2 : 8;
		struct annot *a = realloc(list->a, (size_t)cap * sizeof(*a));

		if (!a) {
			return NULL;
		}

		list->a = a;
		list->cap = cap;
	}

	struct annot *a = &list->a[list->n];

	*a = (struct annot){
		.kind = kind,
		.color = color & 0xffffff,
		.width = width,
		.scale = scale > 0.0 ? scale : 1.0,
	};

	/* An arrow and a rectangle are two points from the start; the second
	 * one is what moves. Words have one, and start out as none. */
	bool two = kind == ANNOT_ARROW || kind == ANNOT_CENSOR;

	if (!push_point(a, x, y) || (two && !push_point(a, x, y)) ||
			(kind == ANNOT_TEXT && !(a->text = calloc(1, 1)))) {
		free(a->pt);
		free(a->text);
		return NULL;
	}

	list->n++;
	return a;
}

void annot_extend(struct annot *a, double x, double y, bool constrain) {
	double dx = x - a->pt[0].x, dy = y - a->pt[0].y;

	switch (a->kind) {
	case ANNOT_ARROW:
		if (constrain) {
			const double step = 0.7853981633974483;
			double len = hypot(dx, dy);
			double angle = round(atan2(dy, dx) / step) * step;

			x = a->pt[0].x + len * cos(angle);
			y = a->pt[0].y + len * sin(angle);
		}

		a->pt[1] = (struct annot_point){ x, y };
		break;
	case ANNOT_CENSOR:
		if (constrain) {
			double side = fmax(fabs(dx), fabs(dy));

			x = a->pt[0].x + (dx < 0 ? -side : side);
			y = a->pt[0].y + (dy < 0 ? -side : side);
		}

		a->pt[1] = (struct annot_point){ x, y };
		break;
	case ANNOT_PENCIL:
		if (constrain) {
			/* Whatever was scribbled so far gives way to one line. */
			a->n = 1;
			push_point(a, x, y);
		}
		else if (hypot(x - a->pt[a->n - 1].x, y - a->pt[a->n - 1].y) >= 1.0) {
			push_point(a, x, y);
		}

		break;
	default:
		break;
	}
}

/* The rectangle between the two corners, in whole pixels. */
static struct rect censor_rect(const struct annot *a) {
	int x0 = (int)floor(fmin(a->pt[0].x, a->pt[1].x));
	int y0 = (int)floor(fmin(a->pt[0].y, a->pt[1].y));
	int x1 = (int)ceil(fmax(a->pt[0].x, a->pt[1].x));
	int y1 = (int)ceil(fmax(a->pt[0].y, a->pt[1].y));

	return (struct rect){ x0, y0, x1 - x0, y1 - y0 };
}

bool annot_trivial(const struct annot *a) {
	switch (a->kind) {
	case ANNOT_ARROW:
		return hypot(a->pt[1].x - a->pt[0].x, a->pt[1].y - a->pt[0].y) < 3.0;
	case ANNOT_CENSOR: {
		struct rect r = censor_rect(a);
		return r.w < 3 || r.h < 3;
	}
	case ANNOT_TEXT:
		return !a->text || strspn(a->text, " \n") == strlen(a->text);
	default:
		return a->n < 1;
	}
}

bool annots_undo(struct annots *list) {
	if (list->n == 0) {
		return false;
	}

	list->n--;
	free(list->a[list->n].pt);
	free(list->a[list->n].text);
	return true;
}

void annots_clear(struct annots *list) {
	for (int i = 0; i < list->n; i++) {
		free(list->a[i].pt);
		free(list->a[i].text);
	}

	free(list->a);
	*list = (struct annots){ .font = list->font };
}

void annots_move(struct annots *list, double dx, double dy) {
	for (int i = 0; i < list->n; i++) {
		struct annot *a = &list->a[i];

		for (int k = 0; k < a->n; k++) {
			a->pt[k].x += dx;
			a->pt[k].y += dy;
		}
	}
}

/* ------------------------------------------------------------------------
 * Words
 * --------------------------------------------------------------------- */

/* Enough for a note on a screenshot, and a bound on a held-down key. */
#define TEXT_MAX 4096

bool annot_text_append(struct annot *a, const char *utf8) {
	if (a->kind != ANNOT_TEXT || !a->text || !utf8 || !*utf8) {
		return false;
	}

	size_t have = strlen(a->text), add = strlen(utf8);

	if (have + add > TEXT_MAX) {
		return false;
	}

	char *text = realloc(a->text, have + add + 1);

	if (!text) {
		return false;
	}

	memcpy(text + have, utf8, add + 1);
	a->text = text;
	return true;
}

bool annot_text_backspace(struct annot *a) {
	if (a->kind != ANNOT_TEXT || !a->text || !*a->text) {
		return false;
	}

	size_t n = strlen(a->text);

	/* Back over the bytes that continue a character to the one that
	 * starts it. */
	do {
		n--;
	} while (n > 0 && ((unsigned char)a->text[n] & 0xc0) == 0x80);

	a->text[n] = '\0';
	return true;
}

double annot_text_size(double width) {
	/* The default line of four pixels writes at eighteen. */
	return 10.0 + width * 2.0;
}

/* Sets the font words are written in, and says how big it is. */
static double text_font(cairo_t *cr, const struct annot *a, const char *font) {
	double size = annot_text_size(a->width / a->scale) * a->scale;

	cairo_select_font_face(cr, font ? font : "sans-serif", CAIRO_FONT_SLANT_NORMAL,
		CAIRO_FONT_WEIGHT_BOLD);
	cairo_set_font_size(cr, size);
	return size;
}

/* The height of a line, and how far its baseline is below its top. */
static void text_metrics(cairo_t *cr, double *line, double *ascent) {
	cairo_font_extents_t fe;

	cairo_font_extents(cr, &fe);
	*line = fe.ascent + fe.descent;
	*ascent = fe.ascent;
}

void annot_text_caret(cairo_t *cr, const struct annot *a, const char *font,
		double *x, double *y, double *h) {
	double line, ascent;

	cairo_save(cr);
	text_font(cr, a, font);
	text_metrics(cr, &line, &ascent);

	const char *last = a->text ? a->text : "";
	int lines = 0;

	for (const char *nl; (nl = strchr(last, '\n')); last = nl + 1) {
		lines++;
	}

	cairo_text_extents_t te;
	cairo_text_extents(cr, last, &te);
	cairo_restore(cr);

	*x = a->pt[0].x + te.x_advance;
	*y = a->pt[0].y + lines * line;
	*h = line;
}

/* ------------------------------------------------------------------------
 * The mosaic
 * --------------------------------------------------------------------- */

int annot_block(int w, int h, double scale) {
	/* Never finer than a letter is tall, or the text under it could be
	 * worked out again; coarser on a large rectangle, so that it still
	 * reads as a mosaic. */
	int least = (int)lround(14.0 * scale);
	int tenth = (w < h ? w : h) / 10;
	int block = tenth > least ? tenth : least;

	return block < 4 ? 4 : block;
}

void annot_pixelate(const struct image *shot, struct rect r, int block, uint32_t *dst) {
	if (block < 1) {
		block = 1;
	}

	for (int by = 0; by < r.h; by += block) {
		int bh = by + block > r.h ? r.h - by : block;

		for (int bx = 0; bx < r.w; bx += block) {
			int bw = bx + block > r.w ? r.w - bx : block;
			uint64_t sum[4] = {0};

			for (int y = 0; y < bh; y++) {
				const uint32_t *src = shot->px + (size_t)(r.y + by + y) * shot->width + r.x + bx;

				for (int x = 0; x < bw; x++) {
					uint32_t p = src[x];

					sum[0] += p >> 24;
					sum[1] += (p >> 16) & 0xff;
					sum[2] += (p >> 8) & 0xff;
					sum[3] += p & 0xff;
				}
			}

			uint64_t count = (uint64_t)bw * bh, half = count / 2;
			uint32_t p = (uint32_t)((sum[0] + half) / count) << 24 |
				(uint32_t)((sum[1] + half) / count) << 16 |
				(uint32_t)((sum[2] + half) / count) << 8 |
				(uint32_t)((sum[3] + half) / count);

			for (int y = 0; y < bh; y++) {
				uint32_t *out = dst + (size_t)(by + y) * r.w + bx;

				for (int x = 0; x < bw; x++) {
					out[x] = p;
				}
			}
		}
	}
}

/* ------------------------------------------------------------------------
 * Drawing
 * --------------------------------------------------------------------- */

static void set_color(cairo_t *cr, uint32_t color) {
	cairo_set_source_rgb(cr, ((color >> 16) & 0xff) / 255.0,
		((color >> 8) & 0xff) / 255.0, (color & 0xff) / 255.0);
}

static void draw_arrow(cairo_t *cr, const struct annot *a) {
	double x0 = a->pt[0].x, y0 = a->pt[0].y, x1 = a->pt[1].x, y1 = a->pt[1].y;
	double len = hypot(x1 - x0, y1 - y0);

	if (len < 1.0) {
		return;
	}

	double ux = (x1 - x0) / len, uy = (y1 - y0) / len;

	/* The head is in proportion to the line, and gives way on an arrow too
	 * short to carry all of it. */
	double head = fmin(4.5 * a->width, len * 0.6);
	double half = head * 0.45;
	double bx = x1 - ux * head, by = y1 - uy * head;

	set_color(cr, a->color);
	cairo_set_line_width(cr, fmin(a->width, half * 1.2));
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_move_to(cr, x0, y0);
	cairo_line_to(cr, bx + ux * head * 0.1, by + uy * head * 0.1);
	cairo_stroke(cr);

	cairo_move_to(cr, x1, y1);
	cairo_line_to(cr, bx - uy * half, by + ux * half);
	cairo_line_to(cr, bx + uy * half, by - ux * half);
	cairo_close_path(cr);
	cairo_fill(cr);
}

static void draw_pencil(cairo_t *cr, const struct annot *a) {
	set_color(cr, a->color);

	if (a->n == 1) {
		cairo_arc(cr, a->pt[0].x, a->pt[0].y, a->width * 0.5, 0, 6.283185307179586);
		cairo_fill(cr);
		return;
	}

	cairo_set_line_width(cr, a->width);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	cairo_move_to(cr, a->pt[0].x, a->pt[0].y);

	for (int i = 1; i < a->n; i++) {
		cairo_line_to(cr, a->pt[i].x, a->pt[i].y);
	}

	cairo_stroke(cr);
}

static void draw_censor(cairo_t *cr, const struct annot *a, const struct image *shot) {
	struct rect r = censor_rect(a);

	/* Only what is on the monitor can be made a mosaic of. */
	int x0 = clampi(r.x, 0, shot->width), x1 = clampi(r.x + r.w, 0, shot->width);
	int y0 = clampi(r.y, 0, shot->height), y1 = clampi(r.y + r.h, 0, shot->height);

	r = (struct rect){ x0, y0, x1 - x0, y1 - y0 };

	if (r.w < 1 || r.h < 1) {
		return;
	}

	uint32_t *px = malloc((size_t)r.w * r.h * 4);
	cairo_surface_t *tile = px ? cairo_image_surface_create_for_data((unsigned char *)px,
		CAIRO_FORMAT_ARGB32, r.w, r.h, r.w * 4) : NULL;

	cairo_rectangle(cr, r.x, r.y, r.w, r.h);

	if (tile && cairo_surface_status(tile) == CAIRO_STATUS_SUCCESS) {
		annot_pixelate(shot, r, annot_block(r.w, r.h, a->scale), px);
		cairo_surface_mark_dirty(tile);
		cairo_set_source_surface(cr, tile, r.x, r.y);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
	}
	else {
		/* Hidden is what it was asked to be, mosaic or not. */
		cairo_set_source_rgb(cr, 0, 0, 0);
	}

	cairo_fill(cr);

	if (tile) {
		cairo_surface_destroy(tile);
	}

	free(px);
}

/* Light colours get a dark rim and dark ones a light rim, so that words
 * stay readable on whatever they are written over. */
static void set_rim(cairo_t *cr, uint32_t color) {
	double r = ((color >> 16) & 0xff) / 255.0, g = ((color >> 8) & 0xff) / 255.0;
	double b = (color & 0xff) / 255.0;

	if (0.2126 * r + 0.7152 * g + 0.0722 * b > 0.55) {
		cairo_set_source_rgba(cr, 0.1, 0.1, 0.1, 0.9);
	}
	else {
		cairo_set_source_rgba(cr, 1, 1, 1, 0.9);
	}
}

static void draw_text(cairo_t *cr, const struct annot *a, const char *font) {
	if (!a->text || !*a->text) {
		return;
	}

	double line, ascent;
	char *copy = strdup(a->text);

	if (!copy) {
		return;
	}

	cairo_save(cr);
	double size = text_font(cr, a, font);
	text_metrics(cr, &line, &ascent);

	/* Every line as an outline: a rim around it first, then the colour. */
	int i = 0;

	for (char *ln = copy, *next; ln; ln = next, i++) {
		next = strchr(ln, '\n');

		if (next) {
			*next++ = '\0';
		}

		cairo_move_to(cr, a->pt[0].x, a->pt[0].y + ascent + i * line);
		cairo_text_path(cr, ln);
	}

	set_rim(cr, a->color);
	cairo_set_line_width(cr, fmax(1.5 * a->scale, size * 0.16));
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	cairo_stroke_preserve(cr);
	set_color(cr, a->color);
	cairo_fill(cr);
	cairo_restore(cr);
	free(copy);
}

void annots_draw(cairo_t *cr, const struct annots *list, const struct image *shot) {
	cairo_save(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

	/* The mosaics first: a line drawn across one is not to be blurred into
	 * it, whichever of the two came first. */
	for (int i = 0; i < list->n; i++) {
		if (list->a[i].kind == ANNOT_CENSOR) {
			draw_censor(cr, &list->a[i], shot);
		}
	}

	for (int i = 0; i < list->n; i++) {
		const struct annot *a = &list->a[i];

		if (a->kind == ANNOT_ARROW) {
			draw_arrow(cr, a);
		}
		else if (a->kind == ANNOT_PENCIL) {
			draw_pencil(cr, a);
		}
		else if (a->kind == ANNOT_TEXT) {
			draw_text(cr, a, list->font);
		}
	}

	cairo_restore(cr);
}

bool annots_bake(struct image *img, const struct annots *list, const struct image *shot,
		int x, int y) {
	cairo_surface_t *surface = cairo_image_surface_create_for_data((unsigned char *)img->px,
		CAIRO_FORMAT_ARGB32, img->width, img->height, img->width * 4);

	if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(surface);
		return false;
	}

	cairo_t *cr = cairo_create(surface);

	cairo_translate(cr, -x, -y);
	annots_draw(cr, list, shot);

	bool ok = cairo_status(cr) == CAIRO_STATUS_SUCCESS;

	cairo_destroy(cr);
	cairo_surface_flush(surface);
	cairo_surface_destroy(surface);
	return ok;
}
