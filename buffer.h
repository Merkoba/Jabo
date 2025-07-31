#ifndef _BUFFER_H
#define _BUFFER_H

#include <wayland-client.h>

struct jbuffer {
	struct wl_buffer *wl_buffer;
	void *data;
	int32_t width, height, stride;
	size_t size;
	enum wl_shm_format format;
};

struct jbuffer *create_buffer(struct wl_shm *shm, enum wl_shm_format format,
	int32_t width, int32_t height, int32_t stride);

void destroy_buffer(struct jbuffer *buffer);

#endif