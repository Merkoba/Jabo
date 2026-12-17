/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render.h"

/* The palette: bone for linework, ink for anything that has to sit behind
 * it, paper for text. */
#define BONE 0.905, 0.855, 0.745
#define PAPER 0.96, 0.95, 0.93
#define INK 0.035, 0.028, 0.045

/* The instructions, shown only when asked for: one line before there is a
 * selection, another once there is one. Each is a key and what it does. */
struct hint {
	const char *key, *label;
};

static const struct hint hover_hints[] = {
	{ "Drag", "to select" },
	{ "Esc", "to cancel" },
};

static const struct hint hover_snap_hints[] = {
	{ "Drag", "to select" },
	{ "Click", "a window to select it" },
	{ "Esc", "to cancel" },
};

static const struct hint selection_hints[] = {
	{ "Drag", "to adjust" },
	{ "Arrows", "to move" },
	{ "Ctrl+Arrows", "to resize" },
	{ "A P R T", "to annotate" },
	{ "Enter", "to capture" },
	{ "Esc", "to cancel" },
};

static const struct hint draw_hints[] = {
	{ "Drag", "to draw" },
	{ "Shift", "to keep it straight" },
	{ "Ctrl+Z", "to undo" },
	{ "Enter", "to capture" },
	{ "Esc", "to put the tool down" },
};

static const struct hint text_hints[] = {
	{ "Click", "to write" },
	{ "Ctrl+Z", "to undo" },
	{ "Enter", "to capture" },
	{ "Esc", "to put the tool down" },
};

static const struct hint typing_hints[] = {
	{ "Type", "to write" },
	{ "Shift+Enter", "for a new line" },
	{ "Enter", "to finish" },
	{ "Click", "to write elsewhere" },
	{ "Ctrl+Z", "to undo" },
};

static const struct hint fixed_hover_hints[] = {
	{ "Click", "to place" },
	{ "Esc", "to cancel" },
};

static const struct hint fixed_hints[] = {
	{ "Drag", "to move" },
	{ "Arrows", "to move" },
	{ "Enter", "to capture" },
	{ "Esc", "to cancel" },
};

static const struct hint pick_hints[] = {
	{ "Click", "to pick a colour" },
	{ "Esc", "to cancel" },
};

#define HINTS_MAX 6
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ------------------------------------------------------------------------
 * Backdrop
 * --------------------------------------------------------------------- */

void render_backdrop(const struct image *shot, uint32_t *dst) {
	int w = shot->width, h = shot->height;
	uint16_t *vx = malloc((size_t)w * sizeof(uint16_t));
	uint16_t *vy = malloc((size_t)h * sizeof(uint16_t));

	if (!vx || !vy) {
		free(vx);
		free(vy);
		memcpy(dst, shot->px, (size_t)w * h * 4);
		return;
	}

	/* A separable vignette: each axis falls off towards its edges and the
	 * two are multiplied, which keeps the corners the darkest. */
	for (int x = 0; x < w; x++) {
		double d = (x + 0.5) / w * 2.0 - 1.0;
		vx[x] = (uint16_t)(256.0 * (1.0 - 0.30 * d * d * d * d));
	}

	for (int y = 0; y < h; y++) {
		double d = (y + 0.5) / h * 2.0 - 1.0;
		vy[y] = (uint16_t)(256.0 * (1.0 - 0.30 * d * d * d * d));
	}

	for (int y = 0; y < h; y++) {
		const uint32_t *src = shot->px + (size_t)y * w;
		uint32_t *out = dst + (size_t)y * w;

		for (int x = 0; x < w; x++) {
			uint32_t p = src[x];
			uint32_t r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff;

			/* Darken every channel alike, so the colours stay what they
			 * were and only the brightness drops. */
			uint32_t v = ((uint32_t)vx[x] * vy[y]) >> 8;
			r = (r * 156 * v) >> 16;
			g = (g * 156 * v) >> 16;
			b = (b * 156 * v) >> 16;

			out[x] = 0xff000000u | (r << 16) | (g << 8) | b;
		}
	}

	free(vx);
	free(vy);
}

/* ------------------------------------------------------------------------
 * Small drawing helpers
 * --------------------------------------------------------------------- */

static double line_width(const struct render_state *s) {
	double lw = floor(s->scale + 0.5);
	return lw < 1.0 ? 1.0 : lw;
}

static void lozenge(cairo_t *cr, double cx, double cy, double rx, double ry) {
	cairo_move_to(cr, cx, cy - ry);
	cairo_line_to(cr, cx + rx, cy);
	cairo_line_to(cr, cx, cy + ry);
	cairo_line_to(cr, cx - rx, cy);
	cairo_close_path(cr);
}

static void add_rect(struct rectlist *list, const struct render_state *s,
		double x, double y, double w, double h) {
	int x0 = clampi((int)floor(x), 0, s->width);
	int y0 = clampi((int)floor(y), 0, s->height);
	int x1 = clampi((int)ceil(x + w), 0, s->width);
	int y1 = clampi((int)ceil(y + h), 0, s->height);

	if (x1 <= x0 || y1 <= y0 || list->n >= RECTLIST_MAX) {
		return;
	}

	list->r[list->n++] = (struct rect){ x0, y0, x1 - x0, y1 - y0 };
}

/* ------------------------------------------------------------------------
 * Text
 * --------------------------------------------------------------------- */

static void set_font(cairo_t *cr, const struct render_state *s, double size, bool bold) {
	cairo_font_options_t *opts = cairo_font_options_create();
	cairo_font_options_set_antialias(opts, CAIRO_ANTIALIAS_GRAY);
	cairo_font_options_set_hint_style(opts, CAIRO_HINT_STYLE_SLIGHT);
	cairo_font_options_set_hint_metrics(opts, CAIRO_HINT_METRICS_OFF);
	cairo_set_font_options(cr, opts);
	cairo_font_options_destroy(opts);

	cairo_select_font_face(cr, s->font ? s->font : "sans-serif",
		CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);

	cairo_set_font_size(cr, size);
}

static double text_width(cairo_t *cr, const char *text) {
	cairo_text_extents_t ext;

	cairo_text_extents(cr, text, &ext);
	return ext.x_advance;
}

/* ------------------------------------------------------------------------
 * Plaques: the plain dark labels that carry text
 * --------------------------------------------------------------------- */

struct plaque {
	double x, y, w, h;
	double size, gap, space, pad;
	double lead; /* room kept free before the text, for the caller to fill */
	double keys[HINTS_MAX], labels[HINTS_MAX];
	int count;
};

/* A plaque holds a row of hints: each a key in bold and, more quietly, what
 * it does. A hint without a label is just text. */
static struct plaque plaque_measure(cairo_t *cr, const struct render_state *s,
		const struct hint *hints, int count, double size) {
	double u = s->scale;
	struct plaque p = {
		.size = size * u,
		.gap = 1.7 * size * u,
		.space = 0.38 * size * u,
		.pad = 0.95 * size * u,
		.count = count > HINTS_MAX ? HINTS_MAX : count,
	};

	double content = 0.0;

	for (int i = 0; i < p.count; i++) {
		set_font(cr, s, p.size, hints[i].label != NULL);
		p.keys[i] = text_width(cr, hints[i].key);
		content += p.keys[i];

		if (hints[i].label) {
			set_font(cr, s, p.size, false);
			p.labels[i] = text_width(cr, hints[i].label);
			content += p.space + p.labels[i];
		}
	}

	content += p.gap * (p.count - 1);
	p.h = floor(p.size * 2.2);
	p.w = ceil(content + 2.0 * p.pad);
	return p;
}

static void rounded(cairo_t *cr, double x, double y, double w, double h, double r) {
	const double quarter = 1.5707963267948966;

	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -quarter, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, quarter);
	cairo_arc(cr, x + r, y + h - r, r, quarter, 2 * quarter);
	cairo_arc(cr, x + r, y + r, r, 2 * quarter, 3 * quarter);
	cairo_close_path(cr);
}

static void plaque_draw(cairo_t *cr, const struct render_state *s,
		const struct plaque *p, const struct hint *hints) {
	rounded(cr, p->x, p->y, p->w, p->h, 5.0 * s->scale);
	cairo_set_source_rgba(cr, INK, 0.86);
	cairo_fill(cr);

	double x = p->x + p->pad + p->lead;
	double baseline = p->y + p->h * 0.5 + p->size * 0.36;

	for (int i = 0; i < p->count; i++) {
		set_font(cr, s, p->size, hints[i].label != NULL);
		cairo_set_source_rgb(cr, PAPER);
		cairo_move_to(cr, x, baseline);
		cairo_show_text(cr, hints[i].key);
		x += p->keys[i];

		if (hints[i].label) {
			set_font(cr, s, p->size, false);
			cairo_set_source_rgba(cr, PAPER, 0.72);
			cairo_move_to(cr, x + p->space, baseline);
			cairo_show_text(cr, hints[i].label);
			x += p->space + p->labels[i];
		}

		x += p->gap;
	}
}

static void plaque_bounds(struct rectlist *list, const struct render_state *s,
		const struct plaque *p) {
	double m = 2.0;
	add_rect(list, s, p->x - m, p->y - m, p->w + 2.0 * m, p->h + 2.0 * m);
}

/* The line of instructions for the state the overlay is in. */
static struct plaque hint_plaque(cairo_t *cr, const struct render_state *s,
		const struct hint **hints) {
	int count;

	if (s->pick) {
		*hints = pick_hints;
		count = COUNT(pick_hints);
	}
	else if (s->fixed && s->hover) {
		*hints = fixed_hover_hints;
		count = COUNT(fixed_hover_hints);
	}
	else if (s->selecting && s->typing) {
		*hints = typing_hints;
		count = COUNT(typing_hints);
	}
	else if (s->selecting && s->tool == ANNOT_TEXT + 1) {
		*hints = text_hints;
		count = COUNT(text_hints);
	}
	else if (s->selecting && s->tool) {
		*hints = draw_hints;
		count = COUNT(draw_hints);
	}
	else if (s->fixed) {
		*hints = fixed_hints;
		count = COUNT(fixed_hints);
	}
	else if (s->selecting) {
		*hints = selection_hints;
		count = COUNT(selection_hints);
	}
	else if (s->can_snap) {
		*hints = hover_snap_hints;
		count = COUNT(hover_snap_hints);
	}
	else {
		*hints = hover_hints;
		count = COUNT(hover_hints);
	}

	struct plaque p = plaque_measure(cr, s, *hints, count, 13.0);
	p.x = floor((s->width - p.w) * 0.5);
	p.y = floor(s->height - 64.0 * s->scale - p.h);
	return p;
}

/* ------------------------------------------------------------------------
 * The window a click would select
 * --------------------------------------------------------------------- */

static void snap_draw(cairo_t *cr, const struct render_state *s) {
	double lw = line_width(s);
	double x = s->snap_rect.x, y = s->snap_rect.y;
	double w = s->snap_rect.w, h = s->snap_rect.h;

	/* Inside the window's own edge, so that it never spills onto the
	 * neighbours: a dark line to stand on, a light one on top. */
	cairo_set_line_width(cr, lw);
	cairo_rectangle(cr, x + lw * 1.5, y + lw * 1.5, w - lw * 3.0, h - lw * 3.0);
	cairo_set_source_rgba(cr, INK, 0.55);
	cairo_stroke(cr);
	cairo_rectangle(cr, x + lw * 0.5, y + lw * 0.5, w - lw, h - lw);
	cairo_set_source_rgba(cr, BONE, 0.80);
	cairo_stroke(cr);
}

static void snap_bounds(const struct render_state *s, struct rectlist *out) {
	double t = 2.0 * line_width(s) + 1.0;
	double x = s->snap_rect.x, y = s->snap_rect.y;
	double w = s->snap_rect.w, h = s->snap_rect.h;

	add_rect(out, s, x, y, w, t);
	add_rect(out, s, x, y + h - t, w, t);
	add_rect(out, s, x, y, t, h);
	add_rect(out, s, x + w - t, y, t, h);
}

/* ------------------------------------------------------------------------
 * The magnifier
 * --------------------------------------------------------------------- */

/* How many screen pixels it shows across; odd, so that one is the middle. */
#define LOUPE_PIXELS 15

/* The size of the text that names a colour, and how far under the magnifier
 * its plaque hangs, both in logical pixels. */
#define PICK_TEXT 12.0
#define PICK_GAP 8.0

struct loupe {
	double x, y, size, cell;
};

static struct loupe loupe_place(const struct render_state *s) {
	double u = s->scale;
	struct loupe l;

	l.cell = floor((s->pick ? 8.0 : 6.0) * u + 0.5);
	l.cell = l.cell < 2.0 ? 2.0 : l.cell;
	l.size = l.cell * LOUPE_PIXELS;

	/* With a colour to name there is a plaque underneath, which has to
	 * stay on the screen as well. */
	double below = s->pick ? floor(PICK_GAP * u) + floor(PICK_TEXT * u * 2.2) : 0.0;

	/* Off to one side of the pixel it shows, and to the other side instead
	 * where the screen ends. */
	double away = floor(26.0 * u), edge = floor(6.0 * u);
	double cx = s->loupe_x + 0.5, cy = s->loupe_y + 0.5;

	l.x = s->loupe_dx < 0 ? cx - away - l.size : cx + away;
	l.y = s->loupe_dy < 0 ? cy - away - l.size - below : cy + away;

	if (l.x + l.size > s->width - edge) {
		l.x = cx - away - l.size;
	}
	else if (l.x < edge) {
		l.x = cx + away;
	}

	if (l.y + l.size + below > s->height - edge) {
		l.y = cy - away - l.size - below;
	}
	else if (l.y < edge) {
		l.y = cy + away;
	}

	l.x = floor(l.x);
	l.y = floor(l.y);
	return l;
}

/* The plaque under the magnifier that names the colour, with room at its
 * start for a patch of it. */
static struct plaque pick_plaque(cairo_t *cr, const struct render_state *s,
		const struct loupe *l, const struct hint *label) {
	struct plaque p = plaque_measure(cr, s, label, 1, PICK_TEXT);
	double u = s->scale, max_x;

	p.lead = floor(p.size * 1.15) + 0.6 * p.size;
	p.w += ceil(p.lead);
	p.x = l->x + (l->size - p.w) * 0.5;
	p.y = l->y + l->size + floor(PICK_GAP * u);
	max_x = s->width - p.w - 6.0 * u;

	if (p.x > max_x) {
		p.x = max_x;
	}

	if (p.x < 6.0 * u) {
		p.x = 6.0 * u;
	}

	p.x = floor(p.x);
	return p;
}

static void pick_draw(cairo_t *cr, const struct render_state *s, const struct loupe *l) {
	struct hint label = { s->pick_text ? s->pick_text : "", NULL };
	struct plaque p = pick_plaque(cr, s, l, &label);
	double lw = line_width(s), side = floor(p.size * 1.15);
	double x = p.x + p.pad, y = floor(p.y + (p.h - side) * 0.5);

	plaque_draw(cr, s, &p, &label);

	cairo_rectangle(cr, x, y, side, side);
	cairo_set_source_rgb(cr, ((s->pick_pixel >> 16) & 0xff) / 255.0,
		((s->pick_pixel >> 8) & 0xff) / 255.0, (s->pick_pixel & 0xff) / 255.0);
	cairo_fill(cr);

	/* A rim, or a dark colour would vanish into the plaque. */
	cairo_set_line_width(cr, lw);
	cairo_rectangle(cr, x - lw * 0.5, y - lw * 0.5, side + lw, side + lw);
	cairo_set_source_rgba(cr, PAPER, 0.55);
	cairo_stroke(cr);
}

static void loupe_draw(cairo_t *cr, const struct render_state *s) {
	struct loupe l = loupe_place(s);
	double lw = line_width(s);
	int half = LOUPE_PIXELS / 2;

	cairo_save(cr);
	cairo_rectangle(cr, l.x, l.y, l.size, l.size);
	cairo_clip(cr);
	cairo_set_source_rgb(cr, INK);
	cairo_paint(cr);

	/* The screenshot, blown up with hard-edged pixels. */
	cairo_translate(cr, l.x, l.y);
	cairo_scale(cr, l.cell, l.cell);
	cairo_set_source_surface(cr, s->bright, -(s->loupe_x - half), -(s->loupe_y - half));
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
	cairo_paint(cr);
	cairo_restore(cr);

	/* The pixel in the middle is the one under the pointer. */
	double mx = l.x + half * l.cell, my = l.y + half * l.cell;

	cairo_set_line_width(cr, lw);
	cairo_rectangle(cr, mx - lw * 1.5, my - lw * 1.5, l.cell + lw * 3.0, l.cell + lw * 3.0);
	cairo_set_source_rgba(cr, INK, 0.8);
	cairo_stroke(cr);
	cairo_rectangle(cr, mx - lw * 0.5, my - lw * 0.5, l.cell + lw, l.cell + lw);
	cairo_set_source_rgb(cr, PAPER);
	cairo_stroke(cr);

	cairo_rectangle(cr, l.x - lw * 1.5, l.y - lw * 1.5, l.size + lw * 3.0, l.size + lw * 3.0);
	cairo_set_source_rgba(cr, INK, 0.65);
	cairo_stroke(cr);
	cairo_rectangle(cr, l.x - lw * 0.5, l.y - lw * 0.5, l.size + lw, l.size + lw);
	cairo_set_source_rgba(cr, BONE, 0.75);
	cairo_stroke(cr);

	if (s->pick) {
		pick_draw(cr, s, &l);
	}
}

static void loupe_bounds(cairo_t *cr, const struct render_state *s, struct rectlist *out) {
	struct loupe l = loupe_place(s);
	double m = 2.0 * line_width(s) + 1.0;

	add_rect(out, s, l.x - m, l.y - m, l.size + 2.0 * m, l.size + 2.0 * m);

	if (s->pick) {
		struct hint label = { s->pick_text ? s->pick_text : "", NULL };
		struct plaque p = pick_plaque(cr, s, &l, &label);
		plaque_bounds(out, s, &p);
	}
}

/* ------------------------------------------------------------------------
 * Hover: the guides that meet at the pointer
 * --------------------------------------------------------------------- */

static void hover_draw(cairo_t *cr, const struct render_state *s) {
	double u = s->scale, lw = line_width(s);
	double off = fmod(lw, 2.0) > 0.5 ? 0.5 : 0.0;
	double x = floor(s->hover_x) + off, y = floor(s->hover_y) + off;
	double gap = 17.0 * u;

	/* Nothing is laid over the colours when one of them is being picked:
	 * the pointer and the magnifier do the aiming. */
	if (s->pick) {
		if (s->hints) {
			const struct hint *hints;
			struct plaque p = hint_plaque(cr, s, &hints);
			plaque_draw(cr, s, &p, hints);
		}

		return;
	}

	cairo_set_line_width(cr, lw);
	cairo_set_source_rgba(cr, BONE, 0.30);
	cairo_move_to(cr, 0, y);
	cairo_line_to(cr, x - gap, y);
	cairo_move_to(cr, x + gap, y);
	cairo_line_to(cr, s->width, y);
	cairo_move_to(cr, x, 0);
	cairo_line_to(cr, x, y - gap);
	cairo_move_to(cr, x, y + gap);
	cairo_line_to(cr, x, s->height);
	cairo_stroke(cr);

	if (s->hints) {
		const struct hint *hints;
		struct plaque p = hint_plaque(cr, s, &hints);
		plaque_draw(cr, s, &p, hints);
	}
}

static void hover_bounds(cairo_t *cr, const struct render_state *s, struct rectlist *out) {
	double lw = line_width(s);
	double x = floor(s->hover_x), y = floor(s->hover_y);

	if (!s->pick) {
		add_rect(out, s, 0, y - lw - 1, s->width, 2 * lw + 3);
		add_rect(out, s, x - lw - 1, 0, 2 * lw + 3, s->height);
	}

	if (s->hints) {
		const struct hint *hints;
		struct plaque p = hint_plaque(cr, s, &hints);
		plaque_bounds(out, s, &p);
	}
}

/* ------------------------------------------------------------------------
 * Selection: the frame, its handles, and the size plaque
 * --------------------------------------------------------------------- */

static double frame_margin(const struct render_state *s) {
	return 6.0 * s->scale + 4.0;
}

static struct plaque size_plaque(cairo_t *cr, const struct render_state *s, char *text, size_t len) {
	snprintf(text, len, "%d \303\227 %d", s->sel.w, s->sel.h);

	struct hint label = { text, NULL };
	struct plaque p = plaque_measure(cr, s, &label, 1, 12.0);
	double u = s->scale, room = 13.0 * u;

	double edge = 6.0 * u, side = 8.0 * u;
	double below = s->sel.y + s->sel.h + room, above = s->sel.y - room - p.h;
	double right = s->sel.x + s->sel.w + room, left = s->sel.x - room - p.w;
	double low = s->sel.y + s->sel.h - room - p.h;

	p.x = s->sel.x + (s->sel.w - p.w) * 0.5;

	/* Under the selection if there is room, else over it, else beside it
	 * near its foot, and only inside it when it leaves nowhere else. */
	if (below + p.h <= s->height - edge) {
		p.y = below;
	}
	else if (above >= edge) {
		p.y = above;
	}
	else {
		p.y = low;

		if (right + p.w <= s->width - side) {
			p.x = right;
		}
		else if (left >= side) {
			p.x = left;
		}
	}

	if (p.y > s->height - edge - p.h) {
		p.y = s->height - edge - p.h;
	}

	if (p.y < edge) {
		p.y = edge;
	}

	double max_x = s->width - p.w - side;

	if (p.x > max_x) {
		p.x = max_x;
	}

	if (p.x < side) {
		p.x = side;
	}

	p.x = floor(p.x);
	p.y = floor(p.y);
	return p;
}

/* A bone stud: the handles of the frame. */
static void stud(cairo_t *cr, const struct render_state *s, double cx, double cy) {
	double r = 3.0 * s->scale, lw = line_width(s);

	lozenge(cr, cx, cy, r + lw, r + lw);
	cairo_set_source_rgba(cr, INK, 0.7);
	cairo_fill(cr);
	lozenge(cr, cx, cy, r, r);
	cairo_set_source_rgb(cr, BONE);
	cairo_fill(cr);
}

/* Where the next character of the words being written goes. */
static void caret_draw(cairo_t *cr, const struct render_state *s, const struct annot *a) {
	double x, y, h, lw = fmax(2.0, floor(2.0 * s->scale + 0.5));
	uint32_t c = a->color;

	annot_text_caret(cr, a, s->notes->font, &x, &y, &h);
	x = floor(x + lw) + 0.5 * lw;

	cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
	cairo_set_line_width(cr, lw + 2.0 * s->scale);
	cairo_set_source_rgba(cr, INK, 0.6);
	cairo_move_to(cr, x, y - s->scale);
	cairo_line_to(cr, x, y + h + s->scale);
	cairo_stroke(cr);

	cairo_set_line_width(cr, lw);
	cairo_set_source_rgb(cr, ((c >> 16) & 0xff) / 255.0, ((c >> 8) & 0xff) / 255.0,
		(c & 0xff) / 255.0);
	cairo_move_to(cr, x, y);
	cairo_line_to(cr, x, y + h);
	cairo_stroke(cr);
}

static void selection_draw(cairo_t *cr, const struct render_state *s) {
	double u = s->scale, lw = line_width(s);
	double x = s->sel.x, y = s->sel.y, w = s->sel.w, h = s->sel.h;

	/* Under everything else, so the selection is never hidden by it. */
	if (s->hints) {
		const struct hint *hints;
		struct plaque p = hint_plaque(cr, s, &hints);
		plaque_draw(cr, s, &p, hints);
	}

	/* The selection itself: the screenshot, undimmed. */
	cairo_set_source_surface(cr, s->bright, 0, 0);
	cairo_rectangle(cr, x, y, w, h);
	cairo_fill(cr);

	/* What has been drawn onto it, which like it ends at the frame. */
	if (s->notes && s->notes->n > 0 && s->shot) {
		cairo_save(cr);
		cairo_rectangle(cr, x, y, w, h);
		cairo_clip(cr);
		annots_draw(cr, s->notes, s->shot);

		if (s->typing) {
			caret_draw(cr, s, &s->notes->a[s->notes->n - 1]);
		}

		cairo_restore(cr);
	}

	/* Faint guides that carry each edge out to the ends of the screen. */
	double g0x = x - lw * 0.5, g1x = x + w + lw * 0.5;
	double g0y = y - lw * 0.5, g1y = y + h + lw * 0.5;

	cairo_set_line_width(cr, lw);
	cairo_set_source_rgba(cr, BONE, 0.13);
	cairo_move_to(cr, 0, g0y);
	cairo_line_to(cr, s->width, g0y);
	cairo_move_to(cr, 0, g1y);
	cairo_line_to(cr, s->width, g1y);
	cairo_move_to(cr, g0x, 0);
	cairo_line_to(cr, g0x, s->height);
	cairo_move_to(cr, g1x, 0);
	cairo_line_to(cr, g1x, s->height);
	cairo_stroke(cr);

	/* The frame sits just outside the selected pixels, never on them. */
	cairo_rectangle(cr, x - lw * 1.5, y - lw * 1.5, w + lw * 3.0, h + lw * 3.0);
	cairo_set_source_rgba(cr, INK, 0.65);
	cairo_stroke(cr);

	cairo_rectangle(cr, x - lw * 0.5, y - lw * 0.5, w + lw, h + lw);
	cairo_set_source_rgb(cr, BONE);
	cairo_stroke(cr);

	/* Handles: a stud on every corner, and at the middle of every edge that
	 * is long enough to carry one more. None on a rectangle whose size is
	 * set: there is nothing to pull. */
	if (s->fixed) {
		w = h = 0.0;
	}

	if (w >= 24.0 * u && h >= 24.0 * u) {
		stud(cr, s, g0x, g0y);
		stud(cr, s, g1x, g0y);
		stud(cr, s, g0x, g1y);
		stud(cr, s, g1x, g1y);
	}

	if (w >= 150.0 * u) {
		stud(cr, s, x + w * 0.5, g0y);
		stud(cr, s, x + w * 0.5, g1y);
	}

	if (h >= 150.0 * u) {
		stud(cr, s, g0x, y + h * 0.5);
		stud(cr, s, g1x, y + h * 0.5);
	}

	char text[64];
	struct plaque p = size_plaque(cr, s, text, sizeof(text));
	struct hint label = { text, NULL };
	plaque_draw(cr, s, &p, &label);
}

static void toolbar_draw(cairo_t *cr, const struct render_state *s);
static void toolbar_bounds(cairo_t *cr, const struct render_state *s, struct rectlist *out);

static void selection_bounds(cairo_t *cr, const struct render_state *s, struct rectlist *out) {
	double lw = line_width(s), m = frame_margin(s);
	double x = s->sel.x, y = s->sel.y, w = s->sel.w, h = s->sel.h;

	add_rect(out, s, x - m, y - m, w + 2 * m, h + 2 * m);
	add_rect(out, s, 0, y - lw - 1, s->width, lw + 2);
	add_rect(out, s, 0, y + h - 1, s->width, lw + 2);
	add_rect(out, s, x - lw - 1, 0, lw + 2, s->height);
	add_rect(out, s, x + w - 1, 0, lw + 2, s->height);

	char text[64];
	struct plaque p = size_plaque(cr, s, text, sizeof(text));
	plaque_bounds(out, s, &p);

	if (s->hints) {
		const struct hint *hints;
		struct plaque hint = hint_plaque(cr, s, &hints);
		plaque_bounds(out, s, &hint);
	}
}

/* ------------------------------------------------------------------------
 * The toolbar: the tools, the colours they draw in, and undo
 * --------------------------------------------------------------------- */

struct toolbar {
	double x, y, w, h;
	double pad, cell, sep, dot;
};

static bool overlaps(double ax, double ay, double aw, double ah, const struct plaque *p) {
	double m = 4.0;

	return ax < p->x + p->w + m && p->x < ax + aw + m &&
		ay < p->y + p->h + m && p->y < ay + ah + m;
}

/* Puts the toolbar at a spot if it is on the screen there and clear of
 * where the size is written. */
static bool toolbar_try(const struct render_state *s, struct toolbar *t,
		const struct plaque *size, double x, double y) {
	double edge = 6.0 * s->scale;

	x = floor(x);
	y = floor(y);

	if (x < edge || y < edge || x + t->w > s->width - edge ||
			y + t->h > s->height - edge || overlaps(x, y, t->w, t->h, size)) {
		return false;
	}

	t->x = x;
	t->y = y;
	return true;
}

static struct toolbar toolbar_place(cairo_t *cr, const struct render_state *s) {
	double u = s->scale, room = 13.0 * u, edge = 6.0 * u, stack = 7.0 * u;
	struct toolbar t = {
		.pad = floor(4.0 * u),
		.cell = floor(30.0 * u),
		.sep = floor(11.0 * u),
		.dot = floor(22.0 * u),
	};

	t.w = 2.0 * t.pad + ANNOT_KINDS * t.cell + 2.0 * t.sep + ANNOT_PALETTE * t.dot + t.cell;
	t.h = t.cell + 2.0 * t.pad;

	double cx = s->sel.x + (s->sel.w - t.w) * 0.5;

	if (cx > s->width - t.w - 8.0 * u) {
		cx = s->width - t.w - 8.0 * u;
	}

	if (cx < 8.0 * u) {
		cx = 8.0 * u;
	}

	char text[64];
	struct plaque size = size_plaque(cr, s, text, sizeof(text));
	double top = s->sel.y, bottom = s->sel.y + s->sel.h;

	/* Beside the selection, level with its top as far as the screen lets it. */
	double sy = top;

	if (sy > s->height - edge - t.h) {
		sy = s->height - edge - t.h;
	}

	if (sy < edge) {
		sy = edge;
	}

	/* Anywhere around the selection before anywhere on it: above, below,
	 * stacked beyond the size where that is in the way, then to a side. */
	if (toolbar_try(s, &t, &size, cx, top - room - t.h) ||
			toolbar_try(s, &t, &size, cx, bottom + room) ||
			(size.y >= bottom &&
				toolbar_try(s, &t, &size, cx, size.y + size.h + stack)) ||
			(size.y + size.h <= top &&
				toolbar_try(s, &t, &size, cx, size.y - stack - t.h)) ||
			toolbar_try(s, &t, &size, s->sel.x + s->sel.w + room, sy) ||
			toolbar_try(s, &t, &size, s->sel.x - room - t.w, sy)) {
		return t;
	}

	/* Nowhere is left but the selection itself: along its top. */
	double inside = floor(top + room);

	t.x = floor(cx);
	t.y = overlaps(t.x, inside, t.w, t.h, &size) ? floor(size.y - room - t.h) : inside;

	if (t.y < edge) {
		t.y = floor(edge);
	}

	return t;
}

/* Where the first swatch starts. */
static double toolbar_dots(const struct toolbar *t) {
	return t->x + t->pad + ANNOT_KINDS * t->cell + t->sep;
}

/* Where the undo button starts. */
static double toolbar_undo(const struct toolbar *t) {
	return toolbar_dots(t) + ANNOT_PALETTE * t->dot + t->sep;
}

int render_toolbar_hit(cairo_t *cr, const struct render_state *s, double x, double y) {
	struct toolbar t = toolbar_place(cr, s);

	if (x < t.x || x >= t.x + t.w || y < t.y || y >= t.y + t.h) {
		return RENDER_HIT_NONE;
	}

	double tx = x - (t.x + t.pad), dx = x - toolbar_dots(&t);

	if (tx >= 0 && tx < ANNOT_KINDS * t.cell) {
		return RENDER_HIT_TOOL + (int)(tx / t.cell);
	}

	if (dx >= 0 && dx < ANNOT_PALETTE * t.dot) {
		return RENDER_HIT_COLOUR + (int)(dx / t.dot);
	}

	if (x >= toolbar_undo(&t) && x < toolbar_undo(&t) + t.cell) {
		return RENDER_HIT_UNDO;
	}

	return RENDER_HIT_BAR;
}

/* The tools as small drawings, each in a box of r around its centre. */
static void tool_icon(cairo_t *cr, const struct render_state *s, int kind,
		double cx, double cy, double r, bool active) {
	double alpha = active ? 1.0 : 0.88;

	if (active) {
		cairo_set_source_rgb(cr, INK);
	}
	else {
		cairo_set_source_rgba(cr, PAPER, alpha);
	}

	cairo_set_line_width(cr, 1.7 * s->scale);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

	if (kind == ANNOT_ARROW) {
		cairo_move_to(cr, cx - r, cy + r);
		cairo_line_to(cr, cx + r, cy - r);
		cairo_move_to(cr, cx - r * 0.15, cy - r);
		cairo_line_to(cr, cx + r, cy - r);
		cairo_line_to(cr, cx + r, cy + r * 0.15);
		cairo_stroke(cr);
	}
	else if (kind == ANNOT_PENCIL) {
		cairo_move_to(cr, cx - r, cy + r * 0.6);
		cairo_curve_to(cr, cx - r * 0.5, cy - r * 2.0, cx + r * 0.1, cy + r * 2.4,
			cx + r, cy - r * 0.7);
		cairo_stroke(cr);
	}
	else if (kind == ANNOT_TEXT) {
		/* A capital T, with a foot. */
		cairo_move_to(cr, cx - r, cy - r * 0.75);
		cairo_line_to(cr, cx - r, cy - r);
		cairo_line_to(cr, cx + r, cy - r);
		cairo_line_to(cr, cx + r, cy - r * 0.75);
		cairo_move_to(cr, cx, cy - r);
		cairo_line_to(cr, cx, cy + r);
		cairo_move_to(cr, cx - r * 0.4, cy + r);
		cairo_line_to(cr, cx + r * 0.4, cy + r);
		cairo_stroke(cr);
	}
	else if (kind == ANNOT_KINDS) {
		/* Undo: an arrow that turns back on itself, to the left. */
		double ax = cx - r, ay = cy - r * 0.45, rr = r * 0.72;

		cairo_new_path(cr);
		cairo_arc(cr, cx + r * 0.25, ay + rr, rr, -1.5707963267948966, 1.5707963267948966);
		cairo_line_to(cr, cx - r * 0.35, ay + 2.0 * rr);
		cairo_move_to(cr, cx + r * 0.25, ay);
		cairo_line_to(cr, ax, ay);
		cairo_move_to(cr, ax + r * 0.5, ay - r * 0.5);
		cairo_line_to(cr, ax, ay);
		cairo_line_to(cr, ax + r * 0.5, ay + r * 0.5);
		cairo_stroke(cr);
	}
	else {
		/* A mosaic of its own: three by three, every other block faint. */
		double k = floor(2.0 * r / 3.0 + 0.5);
		double x0 = floor(cx - 1.5 * k), y0 = floor(cy - 1.5 * k);

		for (int i = 0; i < 9; i++) {
			if (active) {
				cairo_set_source_rgba(cr, INK, i % 2 ? 0.35 : 1.0);
			}
			else {
				cairo_set_source_rgba(cr, PAPER, i % 2 ? 0.30 : alpha);
			}

			cairo_rectangle(cr, x0 + (i % 3) * k, y0 + (i / 3) * k, k, k);
			cairo_fill(cr);
		}
	}

	cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
}

static void toolbar_draw(cairo_t *cr, const struct render_state *s) {
	struct toolbar t = toolbar_place(cr, s);
	double u = s->scale, lw = line_width(s);
	double cy = t.y + t.h * 0.5;

	rounded(cr, t.x, t.y, t.w, t.h, 7.0 * u);
	cairo_set_source_rgba(cr, INK, 0.86);
	cairo_fill(cr);

	for (int i = 0; i < ANNOT_KINDS; i++) {
		double x = t.x + t.pad + i * t.cell;
		bool active = s->tool == i + 1;

		if (active) {
			rounded(cr, x + u, t.y + t.pad + u, t.cell - 2.0 * u, t.cell - 2.0 * u, 4.5 * u);
			cairo_set_source_rgb(cr, BONE);
			cairo_fill(cr);
		}

		tool_icon(cr, s, i, x + t.cell * 0.5, cy, t.cell * 0.24, active);
	}

	double sx = floor(toolbar_dots(&t) - t.sep * 0.5) + (fmod(lw, 2.0) > 0.5 ? 0.5 : 0.0);

	cairo_set_line_width(cr, lw);
	cairo_set_source_rgba(cr, PAPER, 0.20);
	cairo_move_to(cr, sx, t.y + t.pad + 4.0 * u);
	cairo_line_to(cr, sx, t.y + t.h - t.pad - 4.0 * u);
	cairo_stroke(cr);

	for (int i = 0; i < ANNOT_PALETTE; i++) {
		double cx = toolbar_dots(&t) + (i + 0.5) * t.dot;
		uint32_t c = s->palette ? s->palette[i] : annot_palette[i];
		const double turn = 6.283185307179586;

		cairo_arc(cr, cx, cy, 6.0 * u, 0, turn);
		cairo_set_source_rgb(cr, ((c >> 16) & 0xff) / 255.0, ((c >> 8) & 0xff) / 255.0,
			(c & 0xff) / 255.0);
		cairo_fill(cr);

		/* A rim, or the dark ones would vanish into the bar. */
		cairo_arc(cr, cx, cy, 6.0 * u + lw * 0.5, 0, turn);
		cairo_set_source_rgba(cr, PAPER, 0.35);
		cairo_set_line_width(cr, lw);
		cairo_stroke(cr);

		if (i == s->colour) {
			cairo_arc(cr, cx, cy, 9.0 * u, 0, turn);
			cairo_set_source_rgb(cr, BONE);
			cairo_set_line_width(cr, 1.5 * u);
			cairo_stroke(cr);
		}
	}

	sx = floor(toolbar_undo(&t) - t.sep * 0.5) + (fmod(lw, 2.0) > 0.5 ? 0.5 : 0.0);

	cairo_set_line_width(cr, lw);
	cairo_set_source_rgba(cr, PAPER, 0.20);
	cairo_move_to(cr, sx, t.y + t.pad + 4.0 * u);
	cairo_line_to(cr, sx, t.y + t.h - t.pad - 4.0 * u);
	cairo_stroke(cr);

	/* Faint while there is nothing to undo. */
	cairo_push_group(cr);
	tool_icon(cr, s, ANNOT_KINDS, toolbar_undo(&t) + t.cell * 0.5, cy, t.cell * 0.24, false);
	cairo_pop_group_to_source(cr);
	cairo_paint_with_alpha(cr, s->can_undo ? 1.0 : 0.3);
}

static void toolbar_bounds(cairo_t *cr, const struct render_state *s, struct rectlist *out) {
	struct toolbar t = toolbar_place(cr, s);
	double m = 2.0;

	add_rect(out, s, t.x - m, t.y - m, t.w + 2.0 * m, t.h + 2.0 * m);
}

/* ------------------------------------------------------------------------
 * Entry points
 * --------------------------------------------------------------------- */

void render_bounds(cairo_t *cr, const struct render_state *s, struct rectlist *out) {
	out->n = 0;

	if (s->selecting) {
		selection_bounds(cr, s, out);

		if (s->toolbar) {
			toolbar_bounds(cr, s, out);
		}
	}
	else if (s->hover) {
		hover_bounds(cr, s, out);
	}

	if (s->snap) {
		snap_bounds(s, out);
	}

	if (s->loupe) {
		loupe_bounds(cr, s, out);
	}
}

void render_draw(cairo_t *cr, const struct render_state *s) {
	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
	cairo_set_antialias(cr, CAIRO_ANTIALIAS_DEFAULT);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);

	/* Under the selection, which may lie across it. */
	if (s->snap) {
		snap_draw(cr, s);
	}

	if (s->selecting) {
		selection_draw(cr, s);

		if (s->toolbar) {
			toolbar_draw(cr, s);
		}
	}
	else if (s->hover) {
		hover_draw(cr, s);
	}

	if (s->loupe) {
		loupe_draw(cr, s);
	}
}
