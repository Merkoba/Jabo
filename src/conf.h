/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_CONF_H
#define JABO_CONF_H

#include "jabo.h"

/* The configuration file, as far as it is text: lines of "name = value", or
 * of a name alone, with comments after a # at the start of a line. What the
 * names mean is main.c's business. */

enum conf_line {
	CONF_EMPTY,   /* blank, or a comment */
	CONF_SETTING, /* a name, and a value unless it stood alone */
	CONF_BROKEN,  /* neither */
};

/* Takes one line apart, in place. The name comes back without the dashes an
 * option has on the command line, should they be there, and the value
 * without the quotes it may have been put in. A name that stands alone
 * leaves *value NULL. */
enum conf_line conf_split(char *line, char **name, char **value);

/* Reads what a switch is set to: yes, true, on and 1, or no, false, off and
 * 0. A switch that stands alone (NULL) is on. */
bool conf_bool(const char *value, bool *out);

#endif
