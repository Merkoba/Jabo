/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_REGION_H
#define JABO_REGION_H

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
};

struct region_pick {
	struct image *image; /* the selected pixels */
	char *output;        /* the monitor they are on; the caller frees it */
	struct rect rect;    /* and where, in that monitor's pixels */
};

/* Freezes every monitor, lets the user draw and adjust a rectangle on one of
 * them, and hands back exactly those pixels once it is confirmed. */
enum region_result region_select(const struct region_options *opt, struct region_pick *out);

#endif
