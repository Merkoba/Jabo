/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_GLUE_H
#define JABO_GLUE_H

#include "jabo.h"

/* What gluewm, the window manager of the glue desktop, says about where
 * things are. A Wayland compositor does not tell its clients, and under
 * river the window manager is the one that knows. */
struct glue_layout {
	/* The monitors and the windows on screen, in the lines that
	 * snap_build() reads (see capture_layout). */
	char *report;

	/* The monitor that keyboard actions go to, when it has a name. */
	char *active_output;

	/* The window with the keyboard focus, if it is on screen: all of it,
	 * and the part the application draws, in the desktop's logical
	 * coordinates. */
	bool have_window;
	struct rect frame, content;
};

/* Asks the gluewm of this Wayland session. Returns false, quietly, when
 * there is none or it does not answer in time. */
bool glue_query_layout(struct glue_layout *out);

/* Reads the one line gluewm answers with. */
bool glue_parse_layout(const char *reply, struct glue_layout *out);

void glue_layout_finish(struct glue_layout *layout);

#endif
