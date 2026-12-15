/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_REGION_H
#define JABO_REGION_H

#include "jabo.h"

enum region_result {
	REGION_OK,
	REGION_CANCELLED,
	REGION_ERROR,
};

/* Freezes every monitor, lets the user draw and adjust a rectangle on one of
 * them, and hands back exactly those pixels once it is confirmed. `hints`
 * shows a line of instructions at the bottom of the screen. */
enum region_result region_select(bool cursor, const char *font, bool hints, struct image **out);

#endif
