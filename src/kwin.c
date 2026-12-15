/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <time.h>
#include <unistd.h>

#include "image.h"
#include "kwin.h"

#define KWIN_SERVICE "org.kde.KWin.ScreenShot2"
#define KWIN_PATH "/org/kde/KWin/ScreenShot2"
#define KWIN_IFACE "org.kde.KWin.ScreenShot2"
#define CALL_TIMEOUT_USEC (20 * 1000 * 1000)
#define MAX_IMAGE_BYTES ((size_t)1 << 31)

static sd_bus *bus;

struct options {
	bool cursor, decoration, shadow;
};

/* KWin writes the pixels into a pipe from a worker thread. Draining it on our
 * own thread means it does not matter whether that happens before or after
 * the D-Bus reply is sent. */
struct reader {
	int fd;
	uint8_t *data;
	size_t len, cap;
	bool failed;
};

static void *reader_main(void *arg) {
	struct reader *rd = arg;

	for (;;) {
		if (rd->len == rd->cap) {
			size_t cap = rd->cap ? rd->cap * 2 : ((size_t)1 << 22);
			uint8_t *data = cap <= MAX_IMAGE_BYTES ? realloc(rd->data, cap) : NULL;

			if (!data) {
				rd->failed = true;
				break;
			}

			rd->data = data;
			rd->cap = cap;
		}

		ssize_t n = read(rd->fd, rd->data + rd->len, rd->cap - rd->len);

		if (n < 0 && errno == EINTR) {
			continue;
		}

		if (n < 0) {
			rd->failed = true;
		}

		if (n <= 0) {
			break;
		}

		rd->len += (size_t)n;
	}

	return NULL;
}

static bool self_exe(char *buf, size_t size) {
	ssize_t n = readlink("/proc/self/exe", buf, size - 1);

	if (n <= 0) {
		return false;
	}

	buf[n] = '\0';
	return true;
}

static void explain(const char *method, const sd_bus_error *err, int r) {
	const char *name = err->name ? err->name : "";

	if (strstr(name, "NoAuthorized") || strstr(name, "AccessDenied")) {
		char exe[4096];

		complain("KWin refused to let jabo take a screenshot.");

		fprintf(stderr,
			"      KWin only allows it when an installed .desktop file has\n"
			"        Exec=%s\n"
			"        X-KDE-DBUS-Restricted-Interfaces=" KWIN_IFACE "\n"
			"      Installing the package provides one. See \"Permissions\" in the README.\n",
			self_exe(exe, sizeof(exe)) ? exe : "/absolute/path/to/jabo");

		return;
	}

	if (strstr(name, "ServiceUnknown") || strstr(name, "NameHasNoOwner")) {
		complain("KWin's screenshot service is not on the session bus. Is this a Plasma Wayland session?");
		return;
	}

	complain("%s failed: %s", method,
		err->message ? err->message : (*name ? name : strerror(-r)));
}

static bool bus_open(void) {
	if (bus) {
		return true;
	}

	int r = sd_bus_open_user(&bus);

	if (r < 0) {
		bus = NULL;
		complain("could not connect to the session bus: %s", strerror(-r));
		return false;
	}

	return true;
}

static struct image *capture(const char *method, const char *screen,
		const struct options *opt) {
	int r;

	if (!bus_open()) {
		return NULL;
	}

	int fds[2];

	if (pipe2(fds, O_CLOEXEC) < 0) {
		complain("pipe: %s", strerror(errno));
		return NULL;
	}

	struct reader rd = { .fd = fds[0] };
	pthread_t thread;

	if (pthread_create(&thread, NULL, reader_main, &rd) != 0) {
		complain("could not start the reader thread");
		close(fds[0]);
		close(fds[1]);
		return NULL;
	}

	sd_bus_message *msg = NULL, *reply = NULL;
	sd_bus_error err = SD_BUS_ERROR_NULL;
	struct image *img = NULL;

	r = sd_bus_message_new_method_call(bus, &msg, KWIN_SERVICE, KWIN_PATH, KWIN_IFACE, method);

	if (r >= 0 && screen) {
		r = sd_bus_message_append(msg, "s", screen);
	}

	if (r >= 0) {
		r = sd_bus_message_append(msg, "a{sv}", 4,
			"native-resolution", "b", 1,
			"include-cursor", "b", (int)opt->cursor,
			"include-decoration", "b", (int)opt->decoration,
			"include-shadow", "b", (int)opt->shadow);
	}

	if (r >= 0) {
		r = sd_bus_message_append(msg, "h", fds[1]);
	}

	if (r >= 0) {
		r = sd_bus_call(bus, msg, CALL_TIMEOUT_USEC, &err, &reply);
	}

	/* The message holds its own duplicate of the write end; both have to go
	 * or the reader would never see the end of the stream. */
	sd_bus_message_unref(msg);
	close(fds[1]);

	if (r < 0) {
		explain(method, &err, r);
		pthread_join(thread, NULL);
		goto out;
	}

	uint32_t width = 0, height = 0, stride = 0, format = 0;
	const char *type = "";

	r = sd_bus_message_enter_container(reply, 'a', "{sv}");

	while (r >= 0 && (r = sd_bus_message_enter_container(reply, 'e', "sv")) > 0) {
		const char *key = NULL, *contents = NULL;
		char kind = 0;

		r = sd_bus_message_read(reply, "s", &key);

		if (r >= 0) {
			r = sd_bus_message_peek_type(reply, &kind, &contents);
		}

		if (r < 0) {
			break;
		}

		if (contents && strcmp(contents, "u") == 0) {
			uint32_t v = 0;
			r = sd_bus_message_read(reply, "v", "u", &v);

			if (strcmp(key, "width") == 0) {
				width = v;
			}
			else if (strcmp(key, "height") == 0) {
				height = v;
			}
			else if (strcmp(key, "stride") == 0) {
				stride = v;
			}
			else if (strcmp(key, "format") == 0) {
				format = v;
			}
		}
		else if (contents && strcmp(contents, "s") == 0 && strcmp(key, "type") == 0) {
			r = sd_bus_message_read(reply, "v", "s", &type);
		}
		else {
			r = sd_bus_message_skip(reply, "v");
		}

		if (r >= 0) {
			r = sd_bus_message_exit_container(reply);
		}
	}

	pthread_join(thread, NULL);

	if (r < 0) {
		complain("could not read KWin's reply: %s", strerror(-r));
		goto out;
	}

	if (strcmp(type, "raw") != 0) {
		complain("KWin answered with an unexpected image type \"%s\"", type);
		goto out;
	}

	if (rd.failed) {
		complain("could not read the image from KWin");
		goto out;
	}

	img = image_from_qimage(format, (int)width, (int)height, (int)stride, rd.data, rd.len);

out:
	sd_bus_error_free(&err);
	sd_bus_message_unref(reply);
	close(fds[0]);
	free(rd.data);
	return img;
}

struct image *kwin_capture_screen(const char *name, bool cursor) {
	struct options opt = { .cursor = cursor };
	struct image *img = name ?
		capture("CaptureScreen", name, &opt) :
		capture("CaptureActiveScreen", NULL, &opt);

	if (img) {
		image_make_opaque(img);
	}

	return img;
}

struct image *kwin_capture_window(bool cursor, bool decoration, bool shadow) {
	struct options opt = { .cursor = cursor, .decoration = decoration, .shadow = shadow };
	return capture("CaptureActiveWindow", NULL, &opt);
}

struct image *kwin_capture_workspace(bool cursor) {
	struct options opt = { .cursor = cursor };
	return capture("CaptureWorkspace", NULL, &opt);
}

/* ------------------------------------------------------------------------
 * The layout: asked through a script, answered with a call back to us
 * --------------------------------------------------------------------- */

#define LAYOUT_PATH "/jabo"
#define LAYOUT_IFACE "org.jabo.Layout"
#define LAYOUT_TIMEOUT_USEC (400 * 1000)

static const char layout_script[] =
	"(function () {\n"
	"    var lines = [];\n"
	"    var screens = workspace.screens;\n"
	"    for (var i = 0; i < screens.length; i++) {\n"
	"        var g = screens[i].geometry;\n"
	"        lines.push(['S', g.x, g.y, g.width, g.height, screens[i].name].join('\\t'));\n"
	"    }\n"
	"    var here = workspace.currentDesktop;\n"
	"    var activity = workspace.currentActivity;\n"
	"    var list = workspace.stackingOrder;\n"
	"    for (var i = list.length - 1; i >= 0; i--) {\n"
	"        try {\n"
	"            var w = list[i];\n"
	"            if (w.deleted || w.minimized || w.hidden === true) continue;\n"
	"            if (!(w.normalWindow || w.dialog || w.utility || w.toolbar || w.dock ||\n"
	"                    w.menu || w.popupMenu || w.dropdownMenu)) continue;\n"
	"            if (!w.onAllDesktops && w.desktops.length > 0) {\n"
	"                var on = false;\n"
	"                for (var j = 0; j < w.desktops.length; j++) {\n"
	"                    if (w.desktops[j] === here) on = true;\n"
	"                }\n"
	"                if (!on) continue;\n"
	"            }\n"
	"            if (w.activities.length > 0) {\n"
	"                var there = false;\n"
	"                for (var j = 0; j < w.activities.length; j++) {\n"
	"                    if (w.activities[j] === activity) there = true;\n"
	"                }\n"
	"                if (!there) continue;\n"
	"            }\n"
	"            var f = w.frameGeometry;\n"
	"            lines.push(['W', f.x, f.y, f.width, f.height].join('\\t'));\n"
	"        } catch (e) {}\n"
	"    }\n"
	"    callDBus('%s', '" LAYOUT_PATH "', '" LAYOUT_IFACE "', 'Report', lines.join('\\n'));\n"
	"})();\n";

static int layout_report(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
	char **text = userdata;
	const char *report = NULL;
	(void)err;

	int r = sd_bus_message_read(msg, "s", &report);

	if (r < 0) {
		return r;
	}

	if (!*text) {
		*text = strdup(report);
	}

	return sd_bus_reply_method_return(msg, "");
}

static const sd_bus_vtable layout_vtable[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("Report", "s", "", layout_report, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_VTABLE_END,
};

static uint64_t now_usec(void) {
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000 + (uint64_t)ts.tv_nsec / 1000;
}

char *kwin_query_layout(void) {
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	const char *unique = NULL;
	char *text = NULL, *path = NULL, *plugin = NULL, *object = NULL;
	sd_bus_slot *slot = NULL;
	sd_bus_message *reply = NULL;
	bool loaded = false;
	int32_t id = -1;

	if (!runtime || !*runtime || !bus_open() || sd_bus_get_unique_name(bus, &unique) < 0) {
		return NULL;
	}

	if (asprintf(&plugin, "jabo-layout-%ld", (long)getpid()) < 0) {
		plugin = NULL;
		goto out;
	}

	if (asprintf(&path, "%s/%s.js", runtime, plugin) < 0) {
		path = NULL;
		goto out;
	}

	FILE *fp = fopen(path, "w");

	if (!fp) {
		goto out;
	}

	fprintf(fp, layout_script, unique);

	if (fclose(fp) != 0) {
		goto out;
	}

	if (sd_bus_add_object_vtable(bus, &slot, LAYOUT_PATH, LAYOUT_IFACE, layout_vtable, &text) < 0) {
		goto out;
	}

	if (sd_bus_call_method(bus, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting",
			"loadScript", NULL, &reply, "ss", path, plugin) < 0 ||
			sd_bus_message_read(reply, "i", &id) < 0 || id < 0) {
		goto out;
	}

	loaded = true;

	if (asprintf(&object, "/Scripting/Script%d", id) < 0) {
		object = NULL;
		goto out;
	}

	if (sd_bus_call_method(bus, "org.kde.KWin", object, "org.kde.kwin.Script",
			"run", NULL, NULL, "") < 0) {
		goto out;
	}

	/* The script calls back whenever KWin gets to it. Not for long: this is
	 * between the freeze and the overlay, and the windows are a nicety. */
	uint64_t deadline = now_usec() + LAYOUT_TIMEOUT_USEC;

	while (!text) {
		int r = sd_bus_process(bus, NULL);

		if (r < 0) {
			break;
		}

		if (r > 0) {
			continue;
		}

		uint64_t now = now_usec();

		if (now >= deadline || sd_bus_wait(bus, deadline - now) < 0) {
			break;
		}
	}

out:
	if (loaded) {
		sd_bus_call_method(bus, "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting",
			"unloadScript", NULL, NULL, "s", plugin);
	}

	if (path) {
		unlink(path);
	}

	sd_bus_message_unref(reply);
	sd_bus_slot_unref(slot);
	free(object);
	free(path);
	free(plugin);
	return text;
}

void kwin_close(void) {
	if (bus) {
		sd_bus_flush_close_unref(bus);
		bus = NULL;
	}
}
