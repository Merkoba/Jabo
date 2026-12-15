/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_GEOM_H
#define JABO_GEOM_H

#include "jabo.h"

/* Rectangles from text: what --geometry takes, and where the windows are.
 * Nothing here touches the screen. */

/* Reads "X,Y,WxH" (or "X,Y WxH"). The size has to be at least 1x1. */
bool rect_parse(const char *text, struct rect *out);

/* Reads "WxH", at least 1x1: what --size takes. */
bool size_parse(const char *text, int *w, int *h);

/* Reads a ratio, "W:H" (or "WxH", or "W/H"): what --aspect takes. */
bool aspect_parse(const char *text, int *num, int *den);

/* The rectangle a drag makes on a monitor of width by height pixels. It runs
 * from an anchor to the corner being pulled, both inclusive and both on the
 * monitor. An axis that is not followed keeps the extent the two give it.
 * With a ratio (num to den, zero for none) the rectangle is held to that
 * shape: a corner is pulled back to it, and an edge takes the other axis
 * along, around its middle. */
struct rect rect_drag(int ax, int ay, int cx, int cy, bool follow_x, bool follow_y,
	int num, int den, int width, int height);

/* The windows on one monitor, in that monitor's pixels, topmost first. */
struct snap {
	int n;
	struct rect *r;
};

/* Picks one monitor's windows out of a layout report (see kwin_query_layout)
 * and converts them from the desktop's logical coordinates into the pixels
 * of that monitor, whose image is width by height. Parts of a window that
 * hang off the monitor are cut away. Returns false, leaving `out` empty,
 * when the report does not mention the monitor. */
bool snap_build(const char *report, const char *output, int width, int height,
	struct snap *out);

/* The topmost window under a point, or NULL. */
const struct rect *snap_at(const struct snap *snap, int x, int y);

void snap_free(struct snap *snap);

#endif
