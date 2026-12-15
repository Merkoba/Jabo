/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wayland-client.h>

#include "clipboard.h"
#include "ext-data-control-v1-client-protocol.h"

struct keeper {
	struct wl_seat *seat;
	struct ext_data_control_manager_v1 *manager;
	const uint8_t *data;
	size_t len;
	bool text;
	bool replaced;
};

static void source_send(void *data, struct ext_data_control_source_v1 *source,
		const char *mime, int32_t fd) {
	struct keeper *k = data;
	size_t sent = 0;
	(void)source, (void)mime;

	while (sent < k->len) {
		ssize_t n = write(fd, k->data + sent, k->len - sent);

		if (n < 0 && errno == EINTR) {
			continue;
		}

		if (n < 0 && errno == EAGAIN) {
			struct pollfd pfd = { .fd = fd, .events = POLLOUT };

			/* A reader that stalls must not pin this process forever. */
			if (poll(&pfd, 1, 5000) <= 0) {
				break;
			}

			continue;
		}

		if (n <= 0) {
			break;
		}

		sent += (size_t)n;
	}

	close(fd);
}

static void source_cancelled(void *data, struct ext_data_control_source_v1 *source) {
	struct keeper *k = data;
	(void)source;

	k->replaced = true;
}

static const struct ext_data_control_source_v1_listener source_listener = {
	.send = source_send,
	.cancelled = source_cancelled,
};

/* The device announces every selection, ours included, as a new offer
 * object. They are of no use here, so they are destroyed on arrival. */
static void device_data_offer(void *data, struct ext_data_control_device_v1 *device,
		struct ext_data_control_offer_v1 *offer) {
	(void)data, (void)device, (void)offer;
}

static void device_selection(void *data, struct ext_data_control_device_v1 *device,
		struct ext_data_control_offer_v1 *offer) {
	(void)data, (void)device;

	if (offer) {
		ext_data_control_offer_v1_destroy(offer);
	}
}

static void device_finished(void *data, struct ext_data_control_device_v1 *device) {
	struct keeper *k = data;
	(void)device;

	k->replaced = true;
}

static const struct ext_data_control_device_v1_listener device_listener = {
	.data_offer = device_data_offer,
	.selection = device_selection,
	.finished = device_finished,
	.primary_selection = device_selection,
};

static void registry_global(void *data, struct wl_registry *registry, uint32_t name,
		const char *interface, uint32_t version) {
	struct keeper *k = data;
	(void)version;

	if (strcmp(interface, wl_seat_interface.name) == 0 && !k->seat) {
		k->seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
	}
	else if (strcmp(interface, ext_data_control_manager_v1_interface.name) == 0) {
		k->manager = wl_registry_bind(registry, name, &ext_data_control_manager_v1_interface, 1);
	}
}

static void registry_global_remove(void *data, struct wl_registry *registry, uint32_t name) {
	(void)data, (void)registry, (void)name;
}

static const struct wl_registry_listener registry_listener = {
	.global = registry_global,
	.global_remove = registry_global_remove,
};

static void keeper_main(const uint8_t *data, size_t len, bool text, int ready_fd) {
	struct keeper k = { .data = data, .len = len, .text = text };

	setsid();
	prctl(PR_SET_NAME, "jabo-clipboard");
	signal(SIGPIPE, SIG_IGN);

	/* Anyone waiting on our stdout (a script capturing the path, say) must
	 * not be kept waiting by this process. */
	int null = open("/dev/null", O_RDWR | O_CLOEXEC);

	if (null >= 0) {
		dup2(null, STDIN_FILENO);
		dup2(null, STDOUT_FILENO);
	}

	struct wl_display *display = wl_display_connect(NULL);

	if (!display) {
		complain("clipboard: could not connect to the Wayland compositor");
		_exit(1);
	}

	struct wl_registry *registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &registry_listener, &k);
	wl_display_roundtrip(display);

	if (!k.seat || !k.manager) {
		complain("clipboard: the compositor does not offer ext-data-control");
		_exit(1);
	}

	struct ext_data_control_source_v1 *source =
		ext_data_control_manager_v1_create_data_source(k.manager);

	ext_data_control_source_v1_add_listener(source, &source_listener, &k);

	if (k.text) {
		/* The same bytes under every name a program might ask for. */
		static const char *const types[] = {
			"text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "STRING", "TEXT",
		};

		for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
			ext_data_control_source_v1_offer(source, types[i]);
		}
	}
	else {
		ext_data_control_source_v1_offer(source, "image/png");
	}

	struct ext_data_control_device_v1 *device =
		ext_data_control_manager_v1_get_data_device(k.manager, k.seat);

	ext_data_control_device_v1_add_listener(device, &device_listener, &k);
	ext_data_control_device_v1_set_selection(device, source);

	if (wl_display_roundtrip(display) < 0) {
		complain("clipboard: the compositor rejected the selection");
		_exit(1);
	}

	/* Tell the parent it may leave, then go quiet. */
	if (write(ready_fd, "1", 1) < 0) {
		_exit(1);
	}

	close(ready_fd);

	if (null >= 0) {
		dup2(null, STDERR_FILENO);
	}

	while (!k.replaced && wl_display_dispatch(display) != -1) {
		/* Serve pastes until someone else copies something. */
	}

	_exit(0);
}

static bool offer(const uint8_t *data, size_t len, bool text) {
	int fds[2];

	if (pipe2(fds, O_CLOEXEC) < 0) {
		complain("clipboard: pipe: %s", strerror(errno));
		return false;
	}

	/* Fork twice so the keeper is nobody's child and never becomes a zombie. */
	pid_t pid = fork();

	if (pid < 0) {
		complain("clipboard: fork: %s", strerror(errno));
		close(fds[0]);
		close(fds[1]);
		return false;
	}

	if (pid == 0) {
		close(fds[0]);

		if (fork() != 0) {
			_exit(0);
		}

		keeper_main(data, len, text, fds[1]);
		_exit(0);
	}

	close(fds[1]);
	waitpid(pid, NULL, 0);

	struct pollfd pfd = { .fd = fds[0], .events = POLLIN };
	char byte = 0;
	bool ok = false;

	if (poll(&pfd, 1, 3000) > 0) {
		ok = read(fds[0], &byte, 1) == 1;
	}

	close(fds[0]);

	if (!ok) {
		complain("clipboard: the %s was not copied", text ? "text" : "image");
	}

	return ok;
}

bool clipboard_offer_png(const uint8_t *png, size_t len) {
	return offer(png, len, false);
}

bool clipboard_offer_text(const char *text) {
	return offer((const uint8_t *)text, strlen(text), true);
}
