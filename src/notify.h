/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_NOTIFY_H
#define JABO_NOTIFY_H

#include "jabo.h"

/* Shows a desktop notification. `image` may be NULL, or the path of a
 * picture to show with it. Failing to notify is not reported anywhere:
 * there would be nowhere left to say so. */
void notify_send(const char *summary, const char *body, const char *image);

#endif
