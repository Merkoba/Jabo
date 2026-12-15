/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_GEOM_H
#define JABO_GEOM_H

#include "jabo.h"

/* Rectangles from text: what --geometry takes, and where the windows are.
 * Nothing here touches the screen. */

/* Reads "X,Y,WxH" (or "X,Y WxH"). The size has to be at least 1x1. */
bool rect_parse(const char *text, struct rect *out);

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
