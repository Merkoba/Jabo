/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_SHM_H
#define JABO_SHM_H

#include <cairo.h>
#include <wayland-client.h>

#include "jabo.h"

/* An opaque XRGB8888 wl_shm buffer with a cairo context drawing into it. */
struct shm_buffer {
	struct wl_buffer *wl;
	void *data;
	size_t size;
	int width, height, stride;
	cairo_surface_t *surface;
	cairo_t *cr;
	bool busy;             /* attached and not yet released by the compositor */
	bool fresh;            /* never drawn to */
	struct rectlist drawn; /* what differs from the plain backdrop */
	void *owner;
};

bool shm_buffer_init(struct shm_buffer *buf, struct wl_shm *shm, int width, int height);
void shm_buffer_finish(struct shm_buffer *buf);

#endif
