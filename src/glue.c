/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "glue.h"
#include "json.h"

/* This is asked between the freeze and the overlay, and the windows are a
 * nicety: not for long. */
#define TIMEOUT_MSEC 400
#define MAX_REPLY ((size_t)1 << 20)

static const char request[] = "{\"cmd\":\"layout\"}\n";

/* A coordinate, kept to what a desktop can plausibly have: far inside what
 * an int holds, so that adding two of them is safe. */
static int read_coord(const struct json *object, const char *key) {
	double v = json_number(json_get(object, key), 0);

	return v >= -1e6 && v <= 1e6 ? (int)v : 0;
}

static bool read_rect(const struct json *value, struct rect *out) {
	if (!value || value->type != JSON_OBJECT) {
		return false;
	}

	out->x = read_coord(value, "x");
	out->y = read_coord(value, "y");
	out->w = read_coord(value, "width");
	out->h = read_coord(value, "height");
	return out->w > 0 && out->h > 0;
}

bool glue_parse_layout(const char *reply, struct glue_layout *out) {
	struct json *root = json_parse(reply);
	const char *type = json_string(json_get(root, "type"));
	const struct json *outputs = json_get(root, "outputs");
	const struct json *windows = json_get(root, "windows");
	char *text = NULL;
	size_t size = 0;
	FILE *fp = NULL;

	memset(out, 0, sizeof(*out));

	/* An older gluewm answers with an error: it does not know the question. */
	if (!type || strcmp(type, "layout") != 0 || !outputs || outputs->type != JSON_ARRAY) {
		json_free(root);
		return false;
	}

	fp = open_memstream(&text, &size);

	if (!fp) {
		json_free(root);
		return false;
	}

	for (const struct json *o = outputs->child; o; o = o->next) {
		const char *name = json_string(json_get(o, "name"));
		struct rect r;

		/* A name with a tab or a line break in it would not survive. */
		if (!name || !*name || strpbrk(name, "\t\n") || !read_rect(o, &r)) {
			continue;
		}

		fprintf(fp, "S\t%d\t%d\t%d\t%d\t%s\n", r.x, r.y, r.w, r.h, name);

		if (!out->active_output && json_bool(json_get(o, "active"), false)) {
			out->active_output = strdup(name);
		}
	}

	if (windows && windows->type == JSON_ARRAY) {
		for (const struct json *w = windows->child; w; w = w->next) {
			struct rect frame, content;

			if (!read_rect(json_get(w, "frame"), &frame)) {
				continue;
			}

			fprintf(fp, "W\t%d\t%d\t%d\t%d\n", frame.x, frame.y, frame.w, frame.h);

			if (!out->have_window && json_bool(json_get(w, "focused"), false)) {
				out->have_window = true;
				out->frame = frame;
				out->content = read_rect(json_get(w, "content"), &content) ? content : frame;
			}
		}
	}

	json_free(root);

	if (fclose(fp) != 0) {
		free(text);
		free(out->active_output);
		memset(out, 0, sizeof(*out));
		return false;
	}

	out->report = text;
	return true;
}

void glue_layout_finish(struct glue_layout *layout) {
	free(layout->report);
	free(layout->active_output);
	memset(layout, 0, sizeof(*layout));
}

/* Where gluewm listens: as glue_common::ipc::socket_path has it. */
static bool socket_path(char *buf, size_t size) {
	const char *fixed = getenv("GLUE_SOCKET");
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	const char *display = getenv("WAYLAND_DISPLAY");
	int n;

	if (fixed && *fixed) {
		n = snprintf(buf, size, "%s", fixed);
	}
	else {
		if (!display || !*display) {
			display = "wayland-0";
		}

		/* It may be a whole path; only the name of the file counts. */
		const char *slash = strrchr(display, '/');

		n = snprintf(buf, size, "%s/glue-%s.sock",
			runtime && *runtime ? runtime : "/tmp", slash ? slash + 1 : display);
	}

	return n > 0 && (size_t)n < size;
}

static long msec_left(const struct timespec *deadline) {
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);

	return (long)(deadline->tv_sec - now.tv_sec) * 1000 +
		(deadline->tv_nsec - now.tv_nsec) / 1000000;
}

/* Waits until the socket can be read or written, the deadline allowing. */
static bool wait_for(int fd, short events, const struct timespec *deadline) {
	for (;;) {
		long left = msec_left(deadline);
		struct pollfd pfd = { .fd = fd, .events = events };

		if (left <= 0) {
			return false;
		}

		int r = poll(&pfd, 1, (int)left);

		if (r > 0) {
			return true;
		}

		if (r == 0 || errno != EINTR) {
			return false;
		}
	}
}

bool glue_query_layout(struct glue_layout *out) {
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	struct timespec deadline;
	char *reply = NULL;
	size_t len = 0, cap = 0;
	bool ok = false;

	memset(out, 0, sizeof(*out));

	if (!socket_path(addr.sun_path, sizeof(addr.sun_path))) {
		return false;
	}

	clock_gettime(CLOCK_MONOTONIC, &deadline);
	deadline.tv_nsec += TIMEOUT_MSEC * 1000000L;
	deadline.tv_sec += deadline.tv_nsec / 1000000000L;
	deadline.tv_nsec %= 1000000000L;

	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

	if (fd < 0) {
		return false;
	}

	/* A local socket either connects at once or not at all, unless the
	 * queue of the one listening is full. */
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		goto out;
	}

	for (size_t sent = 0; sent < sizeof(request) - 1;) {
		ssize_t n = send(fd, request + sent, sizeof(request) - 1 - sent, MSG_NOSIGNAL);

		if (n > 0) {
			sent += (size_t)n;
		}
		else if (errno == EAGAIN || errno == EWOULDBLOCK) {
			if (!wait_for(fd, POLLOUT, &deadline)) {
				goto out;
			}
		}
		else if (errno != EINTR) {
			goto out;
		}
	}

	/* One line comes back. */
	for (;;) {
		if (len + 1 >= cap) {
			size_t grown = cap ? cap * 2 : 8192;
			char *data = grown <= MAX_REPLY ? realloc(reply, grown) : NULL;

			if (!data) {
				goto out;
			}

			reply = data;
			cap = grown;
		}

		ssize_t n = recv(fd, reply + len, cap - len - 1, 0);

		if (n > 0) {
			char *end = memchr(reply + len, '\n', (size_t)n);

			if (end) {
				*end = '\0';
				break;
			}

			/* A zero byte is not JSON, and would cut the text short. */
			if (memchr(reply + len, '\0', (size_t)n)) {
				goto out;
			}

			len += (size_t)n;
		}
		else if (n == 0) {
			goto out;
		}
		else if (errno == EAGAIN || errno == EWOULDBLOCK) {
			if (!wait_for(fd, POLLIN, &deadline)) {
				goto out;
			}
		}
		else if (errno != EINTR) {
			goto out;
		}
	}

	ok = glue_parse_layout(reply, out);

out:
	free(reply);
	close(fd);
	return ok;
}
