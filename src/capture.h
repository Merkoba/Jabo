/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_CAPTURE_H
#define JABO_CAPTURE_H

#include "jabo.h"

/* Taking the pictures, through the ext-image-copy-capture Wayland protocol,
 * which river and the other wlroots compositors speak. What the protocol
 * cannot say, where the windows are and which one is active, is asked from
 * gluewm (see glue.h). Every capture returns a new image, or NULL after
 * printing the reason. */

/* One monitor at its native resolution. A NULL name means the active one. */
struct image *capture_screen(const char *name, bool cursor);

/* The active window, cut out of a picture of the screen: with the title bar
 * and the border around it, or only what the application draws. */
struct image *capture_window(bool cursor, bool decoration);

/* Every monitor, stitched together. */
struct image *capture_workspace(bool cursor);

/* Where the monitors and the windows are, as text: one line per monitor,
 *   S <x> <y> <width> <height> <name>
 * and one per window that can be seen, topmost first,
 *   W <x> <y> <width> <height>
 * with tabs in between and everything in the desktop's logical coordinates.
 * Returns NULL, quietly, when nobody can be asked; the caller frees the
 * text. */
char *capture_layout(void);

void capture_close(void);

#endif
