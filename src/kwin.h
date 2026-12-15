/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_KWIN_H
#define JABO_KWIN_H

#include "jabo.h"

/* Capture backend: KWin's org.kde.KWin.ScreenShot2 D-Bus interface.
 * Every function returns a new image, or NULL after printing the reason. */

/* One monitor at its native resolution. A NULL name means the active one. */
struct image *kwin_capture_screen(const char *name, bool cursor);

/* The active window. */
struct image *kwin_capture_window(bool cursor, bool decoration, bool shadow);

/* Every monitor, stitched together. */
struct image *kwin_capture_workspace(bool cursor);

/* Where the monitors and the windows are, as text: one line per monitor,
 *   S <x> <y> <width> <height> <name>
 * and one per window that can be seen, topmost first,
 *   W <x> <y> <width> <height>
 * with tabs in between and everything in the desktop's logical coordinates.
 * KWin only tells this to scripts, so a tiny one is run to ask. Returns NULL,
 * quietly, when that does not work out; the caller frees the text. */
char *kwin_query_layout(void);

void kwin_close(void);

#endif
