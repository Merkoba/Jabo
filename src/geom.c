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
