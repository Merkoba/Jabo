/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <cairo.h>
#include <errno.h>
#include <math.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"

#include "capture.h"
#include "glue.h"
#include "image.h"

/* A compositor that takes longer than this over one frame is not going to. */
#define FRAME_TIMEOUT_MSEC 5000

struct monitor {
	struct wl_list link;
	struct wl_output *wl_output;
	struct zxdg_output_v1 *xdg_output;
	char *name;

	/* Where it is on the desktop, in logical coordinates. */
	bool placed;
	struct rect logical;
};

static struct {
	bool tried;
	struct wl_display *display;
	struct wl_registry *registry;
	struct wl_shm *shm;
	struct ext_image_copy_capture_manager_v1 *copy;
	struct ext_output_image_capture_source_manager_v1 *sources;
	struct zxdg_output_manager_v1 *xdg;
	struct wl_list monitors;
} wc;

/* Why there is nothing to capture with, when there is not: nobody to
 * connect to, as opposed to a compositor without the protocol. */
static bool no_compositor;

/* ------------------------------------------------------------------------
 * The monitors
 * --------------------------------------------------------------------- */

static void set_name(struct monitor *m, const char *name) {
	if (!m->name) {
		m->name = strdup(name);
	}
}

static void output_geometry(void *data, struct wl_output *wl_output, int32_t x, int32_t y,
		int32_t pw, int32_t ph, int32_t subpixel, const char *make, const char *model,
		int32_t transform) {
	(void)data, (void)wl_output, (void)x, (void)y, (void)pw, (void)ph;
	(void)subpixel, (void)make, (void)model, (void)transform;
}

static void output_mode(void *data, struct wl_output *wl_output, uint32_t flags,
		int32_t width, int32_t height, int32_t refresh) {
	(void)data, (void)wl_output, (void)flags, (void)width, (void)height, (void)refresh;
}

static void output_done(void *data, struct wl_output *wl_output) {
	(void)data, (void)wl_output;
}

static void output_scale(void *data, struct wl_output *wl_output, int32_t factor) {
	(void)data, (void)wl_output, (void)factor;
}

static void output_name(void *data, struct wl_output *wl_output, const char *name) {
	(void)wl_output;
	set_name(data, name);
}

static void output_description(void *data, struct wl_output *wl_output, const char *text) {
	(void)data, (void)wl_output, (void)text;
}

static const struct wl_output_listener output_listener = {
	.geometry = output_geometry,
	.mode = output_mode,
	.done = output_done,
	.scale = output_scale,
	.name = output_name,
	.description = output_description,
};

static void xdg_logical_position(void *data, struct zxdg_output_v1 *xdg, int32_t x, int32_t y) {
	struct monitor *m = data;
	(void)xdg;

	m->logical.x = x;
	m->logical.y = y;
}

static void xdg_logical_size(void *data, struct zxdg_output_v1 *xdg, int32_t w, int32_t h) {
	struct monitor *m = data;
	(void)xdg;

	m->logical.w = w;
	m->logical.h = h;
	m->placed = w > 0 && h > 0;
}

static void xdg_done(void *data, struct zxdg_output_v1 *xdg) {
	(void)data, (void)xdg;
}

static void xdg_name(void *data, struct zxdg_output_v1 *xdg, const char *name) {
	(void)xdg;
	set_name(data, name);
}

static void xdg_description(void *data, struct zxdg_output_v1 *xdg, const char *text) {
	(void)data, (void)xdg, (void)text;
}

static const struct zxdg_output_v1_listener xdg_output_listener = {
	.logical_position = xdg_logical_position,
	.logical_size = xdg_logical_size,
	.done = xdg_done,
	.name = xdg_name,
	.description = xdg_description,
};

static uint32_t at_most(uint32_t version, uint32_t max) {
	return version < max ? version : max;
}

static void registry_global(void *data, struct wl_registry *registry, uint32_t name,
		const char *interface, uint32_t version) {
	(void)data;

	if (strcmp(interface, wl_shm_interface.name) == 0) {
		wc.shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
	}
	else if (strcmp(interface, ext_image_copy_capture_manager_v1_interface.name) == 0) {
		wc.copy = wl_registry_bind(registry, name,
			&ext_image_copy_capture_manager_v1_interface, 1);
	}
	else if (strcmp(interface, ext_output_image_capture_source_manager_v1_interface.name) == 0) {
		wc.sources = wl_registry_bind(registry, name,
			&ext_output_image_capture_source_manager_v1_interface, 1);
	}
	else if (strcmp(interface, zxdg_output_manager_v1_interface.name) == 0) {
		wc.xdg = wl_registry_bind(registry, name,
			&zxdg_output_manager_v1_interface, at_most(version, 3));
	}
	else if (strcmp(interface, wl_output_interface.name) == 0) {
		struct monitor *m = calloc(1, sizeof(*m));

		if (!m) {
			return;
		}

		m->wl_output = wl_registry_bind(registry, name, &wl_output_interface, at_most(version, 4));
		wl_output_add_listener(m->wl_output, &output_listener, m);
		wl_list_insert(wc.monitors.prev, &m->link);
	}
}

static void registry_global_remove(void *data, struct wl_registry *registry, uint32_t name) {
	(void)data, (void)registry, (void)name;
}

static const struct wl_registry_listener registry_listener = {
	.global = registry_global,
	.global_remove = registry_global_remove,
};

void capture_close(void) {
	struct monitor *m, *m_next;

	if (!wc.display) {
		wc.tried = false;
		return;
	}

	wl_list_for_each_safe(m, m_next, &wc.monitors, link) {
		if (m->xdg_output) {
			zxdg_output_v1_destroy(m->xdg_output);
		}

		if (wl_output_get_version(m->wl_output) >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
			wl_output_release(m->wl_output);
		}
		else {
			wl_output_destroy(m->wl_output);
		}

		free(m->name);
		free(m);
	}

	if (wc.xdg) {
		zxdg_output_manager_v1_destroy(wc.xdg);
	}

	if (wc.sources) {
		ext_output_image_capture_source_manager_v1_destroy(wc.sources);
	}

	if (wc.copy) {
		ext_image_copy_capture_manager_v1_destroy(wc.copy);
	}

	if (wc.shm) {
		wl_shm_destroy(wc.shm);
	}

	wl_registry_destroy(wc.registry);
	wl_display_flush(wc.display);
	wl_display_disconnect(wc.display);
	memset(&wc, 0, sizeof(wc));
}

/* Connects to the compositor, once, and sees whether it offers what it
 * takes: the ext-image-copy-capture protocol. */
static bool available(void) {
	struct monitor *m;

	if (wc.tried) {
		return wc.display != NULL;
	}

	wc.tried = true;
	wl_list_init(&wc.monitors);
	wc.display = wl_display_connect(NULL);

	if (!wc.display) {
		no_compositor = true;
		return false;
	}

	wc.registry = wl_display_get_registry(wc.display);
	wl_registry_add_listener(wc.registry, &registry_listener, NULL);

	if (wl_display_roundtrip(wc.display) < 0 || !wc.shm || !wc.copy || !wc.sources) {
		capture_close();
		wc.tried = true;
		return false;
	}

	if (wc.xdg) {
		wl_list_for_each(m, &wc.monitors, link) {
			m->xdg_output = zxdg_output_manager_v1_get_xdg_output(wc.xdg, m->wl_output);
			zxdg_output_v1_add_listener(m->xdg_output, &xdg_output_listener, m);
		}
	}

	/* Once more, for what the monitors say about themselves. */
	if (wl_display_roundtrip(wc.display) < 0) {
		capture_close();
		wc.tried = true;
		return false;
	}

	return true;
}

/* ------------------------------------------------------------------------
 * One frame of one monitor
 * --------------------------------------------------------------------- */

struct grab {
	/* What the compositor wants the buffer to be like. */
	uint32_t width, height, format;
	int rank;
	bool described;

	int transform;
	bool ready, failed, stopped;
	bool settled; /* whatever is being waited for has happened */
};

/* The formats jabo reads, the ones that need the least work first. */
static int format_rank(uint32_t format) {
	static const uint32_t order[] = {
		WL_SHM_FORMAT_XRGB8888, WL_SHM_FORMAT_ARGB8888,
		WL_SHM_FORMAT_XBGR8888, WL_SHM_FORMAT_ABGR8888,
		WL_SHM_FORMAT_XRGB2101010, WL_SHM_FORMAT_XBGR2101010,
		WL_SHM_FORMAT_ARGB2101010, WL_SHM_FORMAT_ABGR2101010,
	};

	uint32_t qformat;

	if (!image_shm_qformat(format, &qformat)) {
		return -1;
	}

	for (int i = 0; i < (int)(sizeof(order) / sizeof(order[0])); i++) {
		if (order[i] == format) {
			return i;
		}
	}

	return -1;
}

static void session_buffer_size(void *data, struct ext_image_copy_capture_session_v1 *session,
		uint32_t width, uint32_t height) {
	struct grab *g = data;
	(void)session;

	g->width = width;
	g->height = height;
}

static void session_shm_format(void *data, struct ext_image_copy_capture_session_v1 *session,
		uint32_t format) {
	struct grab *g = data;
	int rank = format_rank(format);
	(void)session;

	if (rank >= 0 && (g->rank < 0 || rank < g->rank)) {
		g->rank = rank;
		g->format = format;
	}
}

static void session_dmabuf_device(void *data, struct ext_image_copy_capture_session_v1 *session,
		struct wl_array *device) {
	(void)data, (void)session, (void)device;
}

static void session_dmabuf_format(void *data, struct ext_image_copy_capture_session_v1 *session,
		uint32_t format, struct wl_array *modifiers) {
	(void)data, (void)session, (void)format, (void)modifiers;
}

static void session_done(void *data, struct ext_image_copy_capture_session_v1 *session) {
	struct grab *g = data;
	(void)session;

	g->described = true;
	g->settled = true;
}

static void session_stopped(void *data, struct ext_image_copy_capture_session_v1 *session) {
	struct grab *g = data;
	(void)session;

	g->stopped = true;
	g->settled = true;
}

static const struct ext_image_copy_capture_session_v1_listener session_listener = {
	.buffer_size = session_buffer_size,
	.shm_format = session_shm_format,
	.dmabuf_device = session_dmabuf_device,
	.dmabuf_format = session_dmabuf_format,
	.done = session_done,
	.stopped = session_stopped,
};

static void frame_transform(void *data, struct ext_image_copy_capture_frame_v1 *frame,
		uint32_t transform) {
	struct grab *g = data;
	(void)frame;

	g->transform = (int)transform;
}

static void frame_damage(void *data, struct ext_image_copy_capture_frame_v1 *frame,
		int32_t x, int32_t y, int32_t width, int32_t height) {
	(void)data, (void)frame, (void)x, (void)y, (void)width, (void)height;
}

static void frame_presentation_time(void *data, struct ext_image_copy_capture_frame_v1 *frame,
		uint32_t sec_hi, uint32_t sec_lo, uint32_t nsec) {
	(void)data, (void)frame, (void)sec_hi, (void)sec_lo, (void)nsec;
}

static void frame_ready(void *data, struct ext_image_copy_capture_frame_v1 *frame) {
	struct grab *g = data;
	(void)frame;

	g->ready = true;
	g->settled = true;
}

static void frame_failed(void *data, struct ext_image_copy_capture_frame_v1 *frame,
		uint32_t reason) {
	struct grab *g = data;
	(void)frame, (void)reason;

	g->failed = true;
	g->settled = true;
}

static const struct ext_image_copy_capture_frame_v1_listener frame_listener = {
	.transform = frame_transform,
	.damage = frame_damage,
	.presentation_time = frame_presentation_time,
	.ready = frame_ready,
	.failed = frame_failed,
};

static long msec_left(const struct timespec *deadline) {
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);

	return (long)(deadline->tv_sec - now.tv_sec) * 1000 +
		(deadline->tv_nsec - now.tv_nsec) / 1000000;
}

/* Deals with what the compositor sends until the flag is set. Returns false
 * when the connection is lost, or nothing comes of it in time. */
static bool wait_until(bool *flag) {
	struct wl_display *display = wc.display;
	struct timespec deadline;

	clock_gettime(CLOCK_MONOTONIC, &deadline);
	deadline.tv_sec += FRAME_TIMEOUT_MSEC / 1000;
	*flag = false;

	for (;;) {
		while (wl_display_prepare_read(display) != 0) {
			if (wl_display_dispatch_pending(display) < 0) {
				return false;
			}
		}

		if (*flag) {
			wl_display_cancel_read(display);
			return true;
		}

		long left = msec_left(&deadline);

		if (left <= 0 || (wl_display_flush(display) < 0 && errno != EAGAIN)) {
			wl_display_cancel_read(display);
			return false;
		}

		struct pollfd pfd = { .fd = wl_display_get_fd(display), .events = POLLIN };
		int r = poll(&pfd, 1, (int)left);

		if (r <= 0) {
			wl_display_cancel_read(display);

			if (r < 0 && errno == EINTR) {
				continue;
			}

			return false;
		}

		if (wl_display_read_events(display) < 0 || wl_display_dispatch_pending(display) < 0) {
			return false;
		}
	}
}

static const char *label(const struct monitor *m) {
	return m->name ? m->name : "a monitor";
}

static struct image *grab(struct monitor *m, bool cursor) {
	struct grab g = { .rank = -1 };
	struct image *img = NULL;
	struct wl_buffer *buffer = NULL;
	struct ext_image_copy_capture_frame_v1 *frame = NULL;
	void *data = MAP_FAILED;
	size_t size = 0;

	struct ext_image_capture_source_v1 *source =
		ext_output_image_capture_source_manager_v1_create_source(wc.sources, m->wl_output);

	struct ext_image_copy_capture_session_v1 *session =
		ext_image_copy_capture_manager_v1_create_session(wc.copy, source,
			cursor ? EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS : 0);

	ext_image_copy_capture_session_v1_add_listener(session, &session_listener, &g);

	if (!wait_until(&g.settled) || !g.described) {
		complain("the compositor would not let %s be captured", label(m));
		goto out;
	}

	/* A pool's size is a signed 32 bit number. */
	if (g.rank < 0 || g.width == 0 || g.height == 0 || g.width > 65535 || g.height > 65535 ||
			(uint64_t)g.width * 4 * g.height > INT32_MAX) {
		complain("the compositor offers %s in no form that jabo can read", label(m));
		goto out;
	}

	/* As it is now: should the monitor change under the capture, the
	 * session says so again, and the buffer would no longer be what these
	 * describe. */
	const uint32_t format = g.format;
	const int width = (int)g.width, height = (int)g.height;
	const int stride = width * 4;

	int fd = memfd_create("jabo-capture", MFD_CLOEXEC);

	size = (size_t)stride * (size_t)height;

	if (fd < 0 || ftruncate(fd, (off_t)size) < 0) {
		complain("could not make room for a picture of %s: %s", label(m), strerror(errno));

		if (fd >= 0) {
			close(fd);
		}

		goto out;
	}

	data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

	if (data == MAP_FAILED) {
		complain("could not make room for a picture of %s: %s", label(m), strerror(errno));
		close(fd);
		goto out;
	}

	struct wl_shm_pool *pool = wl_shm_create_pool(wc.shm, fd, (int32_t)size);

	buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, format);

	wl_shm_pool_destroy(pool);
	close(fd);

	frame = ext_image_copy_capture_session_v1_create_frame(session);
	ext_image_copy_capture_frame_v1_add_listener(frame, &frame_listener, &g);
	ext_image_copy_capture_frame_v1_attach_buffer(frame, buffer);
	ext_image_copy_capture_frame_v1_damage_buffer(frame, 0, 0, width, height);
	ext_image_copy_capture_frame_v1_capture(frame);

	if (!wait_until(&g.settled) || !g.ready) {
		complain(g.failed || g.stopped ?
			"the compositor could not capture %s" :
			"the compositor did not send a picture of %s in time", label(m));

		goto out;
	}

	img = image_from_shm(format, width, height, stride, data, size);

	if (img) {
		image_make_opaque(img);
	}

	if (img && g.transform != 0) {
		struct image *upright = image_upright(img, g.transform);

		if (!upright) {
			complain("out of memory for a %dx%d image", width, height);
		}

		image_free(img);
		img = upright;
	}

out:
	if (frame) {
		ext_image_copy_capture_frame_v1_destroy(frame);
	}

	if (buffer) {
		wl_buffer_destroy(buffer);
	}

	if (data != MAP_FAILED) {
		munmap(data, size);
	}

	ext_image_copy_capture_session_v1_destroy(session);
	ext_image_capture_source_v1_destroy(source);
	wl_display_flush(wc.display);
	return img;
}

/* ------------------------------------------------------------------------
 * Several monitors in one picture
 * --------------------------------------------------------------------- */

static bool rect_overlap(struct rect a, struct rect b, struct rect *out) {
	int x0 = a.x > b.x ? a.x : b.x;
	int y0 = a.y > b.y ? a.y : b.y;
	int x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
	int y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;

	*out = (struct rect){ x0, y0, x1 - x0, y1 - y0 };
	return x1 > x0 && y1 > y0;
}

static struct rect rect_union(struct rect a, struct rect b) {
	int x0 = a.x < b.x ? a.x : b.x;
	int y0 = a.y < b.y ? a.y : b.y;
	int x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
	int y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;

	return (struct rect){ x0, y0, x1 - x0, y1 - y0 };
}

struct part {
	struct image *img;
	struct rect logical;
};

/* Captures the monitors and lays them out as they are on the desktop, at
 * the resolution of the sharpest one. With a rectangle, in the desktop's
 * logical coordinates, only what is in it. */
static struct image *compose(bool cursor, const struct rect *only) {
	struct monitor *m;
	struct part *parts = NULL;
	struct image *out = NULL;
	struct rect box = {0};
	double scale = 0.0;
	int n = 0, count = wl_list_length(&wc.monitors);

	if (count > 0) {
		parts = calloc((size_t)count, sizeof(*parts));
	}

	if (!parts) {
		complain("there is no monitor to capture");
		return NULL;
	}

	wl_list_for_each(m, &wc.monitors, link) {
		struct rect hit;

		if (only && m->placed && !rect_overlap(*only, m->logical, &hit)) {
			continue;
		}

		struct image *img = grab(m, cursor);

		if (!img) {
			goto out;
		}

		/* A compositor that does not say where its monitors are is taken
		 * to have them all at the origin, one logical unit to the pixel. */
		parts[n].img = img;
		parts[n].logical = m->placed ? m->logical : (struct rect){ 0, 0, img->width, img->height };
		box = n == 0 ? parts[n].logical : rect_union(box, parts[n].logical);

		double s = (double)img->width / parts[n].logical.w;

		scale = s > scale ? s : scale;
		n++;
	}

	if (n == 0) {
		complain(only ? "the active window is not on any monitor" : "there is no monitor to capture");
		goto out;
	}

	if (only && !rect_overlap(*only, box, &box)) {
		complain("the active window is not on any monitor");
		goto out;
	}

	/* The usual case: all of one monitor. */
	if (n == 1 && !only) {
		out = parts[0].img;
		parts[0].img = NULL;
		goto out;
	}

	/* Or a piece of one, which is cut from its pixels as they are. The
	 * arithmetic is that of snap_build(), so a window is the same rectangle
	 * here as when it is clicked on in region mode. */
	if (n == 1) {
		const struct image *img = parts[0].img;
		struct rect l = parts[0].logical;
		double sx = (double)img->width / l.w, sy = (double)img->height / l.h;
		int x0 = (int)lround((box.x - l.x) * sx), x1 = (int)lround((box.x + box.w - l.x) * sx);
		int y0 = (int)lround((box.y - l.y) * sy), y1 = (int)lround((box.y + box.h - l.y) * sy);

		out = image_crop(img, (struct rect){ x0, y0, x1 - x0, y1 - y0 });

		if (!out) {
			complain("the active window is too small to make a picture of");
		}

		goto out;
	}

	out = image_new((int)lround(box.w * scale), (int)lround(box.h * scale));

	if (!out) {
		complain("the picture would be too big, or there is no memory for it");
		goto out;
	}

	memset(out->px, 0, (size_t)out->width * out->height * 4);

	cairo_surface_t *canvas = cairo_image_surface_create_for_data((unsigned char *)out->px,
		CAIRO_FORMAT_ARGB32, out->width, out->height, out->width * 4);

	cairo_t *cr = cairo_create(canvas);

	for (int i = 0; i < n; i++) {
		struct image *img = parts[i].img;
		struct rect l = parts[i].logical;
		double sx = l.w * scale / img->width, sy = l.h * scale / img->height;

		/* Pixels that need not be resized are not to be touched at all. A
		 * monitor's logical size is a whole number, so its scale only
		 * comes out roughly: within a pixel is the same size. */
		bool exact = fabs(l.w * scale - img->width) < 1.0 && fabs(l.h * scale - img->height) < 1.0;

		if (exact) {
			sx = sy = 1.0;
		}

		cairo_surface_t *src = cairo_image_surface_create_for_data((unsigned char *)img->px,
			CAIRO_FORMAT_ARGB32, img->width, img->height, img->width * 4);

		cairo_save(cr);
		cairo_translate(cr, round((l.x - box.x) * scale), round((l.y - box.y) * scale));
		cairo_scale(cr, sx, sy);
		cairo_set_source_surface(cr, src, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(cr), exact ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);

		/* Only where the monitor is: around it the source is nothing,
		 * which must neither wipe out the monitors already drawn nor be
		 * blended into the outermost pixels of one that is resized. */
		cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
		cairo_rectangle(cr, 0, 0, img->width, img->height);
		cairo_fill(cr);
		cairo_restore(cr);
		cairo_surface_destroy(src);
	}

	bool drawn = cairo_status(cr) == CAIRO_STATUS_SUCCESS;

	cairo_destroy(cr);
	cairo_surface_flush(canvas);
	cairo_surface_destroy(canvas);

	if (!drawn) {
		complain("could not put the monitors together into one picture");
		image_free(out);
		out = NULL;
	}

out:
	for (int i = 0; i < n; i++) {
		image_free(parts[i].img);
	}

	free(parts);
	return out;
}

/* ------------------------------------------------------------------------
 * What capture.h asks for
 * --------------------------------------------------------------------- */

static void complain_unavailable(void) {
	if (no_compositor) {
		complain("could not connect to the Wayland compositor");
		return;
	}

	complain("the compositor does not offer ext-image-copy-capture, which is how jabo "
		"takes its pictures (river and the other wlroots compositors do)");
}

static struct monitor *monitor_named(const char *name) {
	struct monitor *m;

	wl_list_for_each(m, &wc.monitors, link) {
		if (m->name && strcmp(m->name, name) == 0) {
			return m;
		}
	}

	return NULL;
}

struct image *capture_screen(const char *name, bool cursor) {
	struct monitor *m = NULL;

	if (!available()) {
		complain_unavailable();
		return NULL;
	}

	if (name) {
		m = monitor_named(name);

		if (!m) {
			complain("there is no monitor called \"%s\"", name);
			return NULL;
		}
	}
	else {
		/* The active one is the window manager's to name. Without its
		 * word, the first one is as good as any. */
		struct glue_layout layout;

		if (glue_query_layout(&layout)) {
			m = layout.active_output ? monitor_named(layout.active_output) : NULL;
			glue_layout_finish(&layout);
		}

		if (!m && !wl_list_empty(&wc.monitors)) {
			m = wl_container_of(wc.monitors.next, m, link);
		}

		if (!m) {
			complain("there is no monitor to capture");
			return NULL;
		}
	}

	return grab(m, cursor);
}

struct image *capture_window(bool cursor, bool decoration) {
	struct glue_layout layout;

	if (!available()) {
		complain_unavailable();
		return NULL;
	}

	if (!glue_query_layout(&layout)) {
		complain("cannot tell which window is active: on river that takes gluewm, "
			"and one recent enough to answer the \"layout\" request");

		return NULL;
	}

	if (!layout.have_window) {
		complain("no window is active");
		glue_layout_finish(&layout);
		return NULL;
	}

	struct rect r = decoration ? layout.frame : layout.content;

	glue_layout_finish(&layout);
	return compose(cursor, &r);
}

struct image *capture_workspace(bool cursor) {
	if (!available()) {
		complain_unavailable();
		return NULL;
	}

	return compose(cursor, NULL);
}

char *capture_layout(void) {
	struct glue_layout layout;

	if (!glue_query_layout(&layout)) {
		return NULL;
	}

	char *report = layout.report;

	layout.report = NULL;
	glue_layout_finish(&layout);
	return report;
}
