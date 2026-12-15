/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_CLIPBOARD_H
#define JABO_CLIPBOARD_H

#include "jabo.h"

/* Puts a PNG on the clipboard. On Wayland whoever owns the clipboard has to
 * stay alive to hand the data out, so this leaves a small background process
 * behind that exits as soon as something else is copied. Returns once the
 * clipboard is actually set. */
bool clipboard_offer_png(const uint8_t *png, size_t len);

/* The same for a piece of text. */
bool clipboard_offer_text(const char *text);

#endif
