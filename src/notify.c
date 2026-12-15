/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>

#include "notify.h"

#define NOTIFY_TIMEOUT_USEC (3 * 1000 * 1000)

/* The body is read as markup, so the three characters that mean something
 * in it are written out. */
static char *escape(const char *text) {
	char *out = malloc(strlen(text) * 5 + 1), *p = out;

	if (!out) {
		return NULL;
	}

	for (; *text; text++) {
		const char *entity =
			*text == '&' ? "&amp;" :
			*text == '<' ? "&lt;" :
			*text == '>' ? "&gt;" : NULL;

		if (entity) {
			p = stpcpy(p, entity);
		}
		else {
			*p++ = *text;
		}
	}

	*p = '\0';
	return out;
}

void notify_send(const char *summary, const char *body, const char *image) {
	sd_bus *bus = NULL;
	sd_bus_message *msg = NULL;
	char *escaped = escape(body ? body : "");

	if (!escaped || sd_bus_open_user(&bus) < 0) {
		free(escaped);
		return;
	}

	int r = sd_bus_message_new_method_call(bus, &msg, "org.freedesktop.Notifications",
		"/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify");

	if (r >= 0) {
		/* Application, the notification to replace, icon, summary, body,
		 * and no actions. */
		r = sd_bus_message_append(msg, "susssas", "Jabo", (uint32_t)0,
			"camera-photo", summary, escaped, 0);
	}

	if (r >= 0) {
		r = image ?
			sd_bus_message_append(msg, "a{sv}", 2,
				"desktop-entry", "s", "jabo",
				"image-path", "s", image) :
			sd_bus_message_append(msg, "a{sv}", 1,
				"desktop-entry", "s", "jabo");
	}

	if (r >= 0) {
		/* However long the desktop usually shows one. */
		r = sd_bus_message_append(msg, "i", (int32_t)-1);
	}

	if (r >= 0) {
		sd_bus_call(bus, msg, NOTIFY_TIMEOUT_USEC, NULL, NULL);
	}

	sd_bus_message_unref(msg);
	sd_bus_flush_close_unref(bus);
	free(escaped);
}
