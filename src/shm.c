/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "shm.h"

bool shm_buffer_init(struct shm_buffer *buf, struct wl_shm *shm, int width, int height) {
	memset(buf, 0, sizeof(*buf));

	int stride = width * 4;
	size_t size = (size_t)stride * height;
	int fd = memfd_create("jabo-overlay", MFD_CLOEXEC);

	if (fd < 0) {
		return false;
	}

	if (ftruncate(fd, (off_t)size) < 0) {
		close(fd);
		return false;
	}

	void *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

	if (data == MAP_FAILED) {
		close(fd);
		return false;
	}

	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)size);
	buf->wl = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_XRGB8888);
	wl_shm_pool_destroy(pool);
	close(fd);

	buf->data = data;
	buf->size = size;
	buf->width = width;
	buf->height = height;
	buf->stride = stride;
	buf->surface = cairo_image_surface_create_for_data(data, CAIRO_FORMAT_RGB24, width, height, stride);
	buf->cr = cairo_create(buf->surface);
	buf->fresh = true;
	return true;
}

void shm_buffer_finish(struct shm_buffer *buf) {
	if (buf->cr) {
		cairo_destroy(buf->cr);
	}

	if (buf->surface) {
		cairo_surface_destroy(buf->surface);
	}

	if (buf->wl) {
		wl_buffer_destroy(buf->wl);
	}

	if (buf->data) {
		munmap(buf->data, buf->size);
	}

	memset(buf, 0, sizeof(*buf));
}
