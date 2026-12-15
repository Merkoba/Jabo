/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "geom.h"

bool rect_parse(const char *text, struct rect *out) {
	int x, y, w, h, end = 0;

	if (sscanf(text, "%d,%d%*1[, ]%dx%d%n", &x, &y, &w, &h, &end) != 4 || text[end]) {
		return false;
	}

	if (w < 1 || h < 1) {
		return false;
	}

	*out = (struct rect){ x, y, w, h };
	return true;
}

bool size_parse(const char *text, int *w, int *h) {
	int a, b, end = 0;

	if (sscanf(text, "%dx%d%n", &a, &b, &end) != 2 || text[end] || a < 1 || b < 1) {
		return false;
	}

	*w = a;
	*h = b;
	return true;
}

bool aspect_parse(const char *text, int *num, int *den) {
	int a, b, end = 0;

	if (sscanf(text, "%d%*1[:x/]%d%n", &a, &b, &end) != 2 || text[end]) {
		return false;
	}

	if (a < 1 || b < 1 || a > 10000 || b > 10000) {
		return false;
	}

	*num = a;
	*den = b;
	return true;
}

/* n * a / b, rounded, and never less than one. */
static int scaled(int n, int a, int b) {
	long v = ((long)n * a + b / 2) / b;
	return v < 1 ? 1 : (int)v;
}

/* One axis of a drag: `len` pixels from the anchor towards the corner. */
static int span_start(int anchor, int corner, int len) {
	return corner < anchor ? anchor - len + 1 : anchor;
}

struct rect rect_drag(int ax, int ay, int cx, int cy, bool follow_x, bool follow_y,
		int num, int den, int width, int height) {
	int dw = abs(cx - ax) + 1, dh = abs(cy - ay) + 1;
	int x0 = ax < cx ? ax : cx, y0 = ay < cy ? ay : cy;

	if (num < 1 || den < 1 || (!follow_x && !follow_y)) {
		return (struct rect){ x0, y0, dw, dh };
	}

	if (follow_x && follow_y) {
		/* A corner: the axis that was pulled further decides, and the
		 * other one follows it, as far as the monitor has room. */
		int max_w = cx < ax ? ax + 1 : width - ax;
		int max_h = cy < ay ? ay + 1 : height - ay;

		if ((long)dw * den >= (long)dh * num) {
			dh = scaled(dw, den, num);
		}
		else {
			dw = scaled(dh, num, den);
		}

		if (dw > max_w) {
			dw = max_w;
			dh = scaled(dw, den, num);
		}

		if (dh > max_h) {
			dh = max_h;
			dw = scaled(dh, num, den);
			dw = dw > max_w ? max_w : dw;
		}

		return (struct rect){ span_start(ax, cx, dw), span_start(ay, cy, dh), dw, dh };
	}

	/* An edge: the other axis grows and shrinks around its middle. */
	if (follow_x) {
		dh = scaled(dw, den, num);

		if (dh > height) {
			dh = height;
			dw = scaled(dh, num, den);
		}

		return (struct rect){
			span_start(ax, cx, dw), clampi((ay + cy + 1 - dh) / 2, 0, height - dh), dw, dh,
		};
	}

	dw = scaled(dh, num, den);

	if (dw > width) {
		dw = width;
		dh = scaled(dw, den, num);
	}

	return (struct rect){
		clampi((ax + cx + 1 - dw) / 2, 0, width - dw), span_start(ay, cy, dh), dw, dh,
	};
}

/* One line of a report: a letter, four numbers and, for a monitor, its name.
 * Returns the letter, or 0 for a line that is not one. */
static char report_line(const char *line, size_t len, double v[4], char *name, size_t name_size) {
	char buf[256];

	if (len == 0 || len >= sizeof(buf)) {
		return 0;
	}

	memcpy(buf, line, len);
	buf[len] = '\0';

	int end = 0;

	if (sscanf(buf + 1, "\t%lf\t%lf\t%lf\t%lf%n", &v[0], &v[1], &v[2], &v[3], &end) != 4) {
		return 0;
	}

	const char *rest = buf + 1 + end;

	if (*rest == '\t') {
		rest++;
	}

	snprintf(name, name_size, "%s", rest);
	return buf[0];
}

bool snap_build(const char *report, const char *output, int width, int height,
		struct snap *out) {
	double screen[4] = {0};
	bool found = false;

	out->n = 0;
	out->r = NULL;

	/* First the monitor itself: its place on the desktop, and from its
	 * logical size how many pixels a logical unit is. */
	for (const char *line = report; *line && !found;) {
		size_t len = strcspn(line, "\n");
		double v[4];
		char name[128];

		if (report_line(line, len, v, name, sizeof(name)) == 'S' && strcmp(name, output) == 0) {
			memcpy(screen, v, sizeof(screen));
			found = true;
		}

		line += len + (line[len] == '\n');
	}

	if (!found || screen[2] <= 0 || screen[3] <= 0) {
		return false;
	}

	double sx = width / screen[2], sy = height / screen[3];
	int cap = 0;

	for (const char *line = report; *line;) {
		size_t len = strcspn(line, "\n");
		double v[4];
		char name[128];

		if (report_line(line, len, v, name, sizeof(name)) == 'W') {
			int x0 = clampi((int)lround((v[0] - screen[0]) * sx), 0, width);
			int y0 = clampi((int)lround((v[1] - screen[1]) * sy), 0, height);
			int x1 = clampi((int)lround((v[0] + v[2] - screen[0]) * sx), 0, width);
			int y1 = clampi((int)lround((v[1] + v[3] - screen[1]) * sy), 0, height);

			if (x1 > x0 && y1 > y0) {
				if (out->n == cap) {
					int grown = cap ? cap * 2 : 16;
					struct rect *r = realloc(out->r, (size_t)grown * sizeof(*r));

					if (!r) {
						break;
					}

					out->r = r;
					cap = grown;
				}

				out->r[out->n++] = (struct rect){ x0, y0, x1 - x0, y1 - y0 };
			}
		}

		line += len + (line[len] == '\n');
	}

	return true;
}

const struct rect *snap_at(const struct snap *snap, int x, int y) {
	for (int i = 0; i < snap->n; i++) {
		const struct rect *r = &snap->r[i];

		if (x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h) {
			return r;
		}
	}

	return NULL;
}

void snap_free(struct snap *snap) {
	free(snap->r);
	snap->r = NULL;
	snap->n = 0;
}
