/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <png.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

#include "image.h"

/* The subset of QImage::Format that KWin can plausibly hand out. */
enum {
	QFMT_RGB32 = 4,
	QFMT_ARGB32 = 5,
	QFMT_ARGB32_PRE = 6,
	QFMT_RGBX8888 = 16,
	QFMT_RGBA8888 = 17,
	QFMT_RGBA8888_PRE = 18,
	QFMT_BGR30 = 19,
	QFMT_A2BGR30_PRE = 20,
	QFMT_RGB30 = 21,
	QFMT_A2RGB30_PRE = 22,
	QFMT_RGBX64 = 25,
	QFMT_RGBA64 = 26,
	QFMT_RGBA64_PRE = 27,
};

struct image *image_new(int width, int height) {
	if (width <= 0 || height <= 0 || width > 65535 || height > 65535) {
		return NULL;
	}

	struct image *img = calloc(1, sizeof(*img));

	if (!img) {
		return NULL;
	}

	img->width = width;
	img->height = height;
	img->px = malloc((size_t)width * height * sizeof(uint32_t));

	if (!img->px) {
		free(img);
		return NULL;
	}

	return img;
}

void image_free(struct image *img) {
	if (!img) {
		return;
	}

	free(img->px);
	free(img);
}

static inline uint32_t pack(uint32_t a, uint32_t r, uint32_t g, uint32_t b) {
	return (a << 24) | (r << 16) | (g << 8) | b;
}

static inline uint32_t pack_straight(uint32_t a, uint32_t r, uint32_t g, uint32_t b) {
	if (a == 255) {
		return pack(a, r, g, b);
	}

	return pack(a, (r * a + 127) / 255, (g * a + 127) / 255, (b * a + 127) / 255);
}

static uint32_t convert32(uint32_t fmt, uint32_t p) {
	uint32_t a, c0, c1, c2;

	switch (fmt) {
	case QFMT_RGB32:
		return p | 0xff000000u;
	case QFMT_ARGB32:
		return pack_straight(p >> 24, (p >> 16) & 0xff, (p >> 8) & 0xff, p & 0xff);
	case QFMT_ARGB32_PRE:
		return p;
	case QFMT_RGBX8888:
		/* Bytes are R, G, B, X, so on little endian red is the low byte. */
		return pack(255, p & 0xff, (p >> 8) & 0xff, (p >> 16) & 0xff);
	case QFMT_RGBA8888:
		return pack_straight(p >> 24, p & 0xff, (p >> 8) & 0xff, (p >> 16) & 0xff);
	case QFMT_RGBA8888_PRE:
		return pack(p >> 24, p & 0xff, (p >> 8) & 0xff, (p >> 16) & 0xff);
	case QFMT_BGR30:
	case QFMT_A2BGR30_PRE:
	case QFMT_RGB30:
	case QFMT_A2RGB30_PRE:
		/* 2-10-10-10; keep the top eight bits of every channel. */
		c2 = (p >> 22) & 0xff;
		c1 = (p >> 12) & 0xff;
		c0 = (p >> 2) & 0xff;
		a = (fmt == QFMT_BGR30 || fmt == QFMT_RGB30) ? 255 : (p >> 30) * 85;

		if (fmt == QFMT_BGR30 || fmt == QFMT_A2BGR30_PRE) {
			return pack(a, c0, c1, c2);
		}

		return pack(a, c2, c1, c0);
	}

	return 0;
}

static uint32_t convert64(uint32_t fmt, uint64_t p) {
	uint32_t r = (p >> 8) & 0xff;
	uint32_t g = (p >> 24) & 0xff;
	uint32_t b = (p >> 40) & 0xff;
	uint32_t a = (p >> 56) & 0xff;

	switch (fmt) {
	case QFMT_RGBX64:
		return pack(255, r, g, b);
	case QFMT_RGBA64:
		return pack_straight(a, r, g, b);
	default:
		return pack(a, r, g, b);
	}
}

struct image *image_from_qimage(uint32_t qformat, int width, int height,
		int stride, const uint8_t *data, size_t len) {
	int bpp;

	switch (qformat) {
	case QFMT_RGB32:
	case QFMT_ARGB32:
	case QFMT_ARGB32_PRE:
	case QFMT_RGBX8888:
	case QFMT_RGBA8888:
	case QFMT_RGBA8888_PRE:
	case QFMT_BGR30:
	case QFMT_A2BGR30_PRE:
	case QFMT_RGB30:
	case QFMT_A2RGB30_PRE:
		bpp = 4;
		break;
	case QFMT_RGBX64:
	case QFMT_RGBA64:
	case QFMT_RGBA64_PRE:
		bpp = 8;
		break;
	default:
		complain("KWin sent pixel format %u, which jabo does not understand", qformat);
		return NULL;
	}

	if (width <= 0 || height <= 0 || stride < width * bpp ||
			len < (size_t)stride * (height - 1) + (size_t)width * bpp) {
		complain("KWin sent a truncated image (%dx%d, stride %d, %zu bytes)",
			width, height, stride, len);
		return NULL;
	}

	struct image *img = image_new(width, height);

	if (!img) {
		complain("out of memory for a %dx%d image", width, height);
		return NULL;
	}

	for (int y = 0; y < height; y++) {
		const uint8_t *src = data + (size_t)y * stride;
		uint32_t *dst = img->px + (size_t)y * width;

		if (qformat == QFMT_ARGB32_PRE) {
			memcpy(dst, src, (size_t)width * 4);
		}
		else if (bpp == 4) {
			for (int x = 0; x < width; x++) {
				uint32_t p;
				memcpy(&p, src + (size_t)x * 4, 4);
				dst[x] = convert32(qformat, p);
			}
		}
		else {
			for (int x = 0; x < width; x++) {
				uint64_t p;
				memcpy(&p, src + (size_t)x * 8, 8);
				dst[x] = convert64(qformat, p);
			}
		}
	}

	return img;
}

struct image *image_crop(const struct image *img, struct rect r) {
	int x0 = clampi(r.x, 0, img->width);
	int y0 = clampi(r.y, 0, img->height);
	int x1 = clampi(r.x + r.w, 0, img->width);
	int y1 = clampi(r.y + r.h, 0, img->height);

	struct image *out = image_new(x1 - x0, y1 - y0);

	if (!out) {
		return NULL;
	}

	for (int y = 0; y < out->height; y++) {
		memcpy(out->px + (size_t)y * out->width,
			img->px + (size_t)(y0 + y) * img->width + x0,
			(size_t)out->width * 4);
	}

	return out;
}

void image_make_opaque(struct image *img) {
	size_t n = (size_t)img->width * img->height;

	for (size_t i = 0; i < n; i++) {
		img->px[i] |= 0xff000000u;
	}
}

struct membuf {
	uint8_t *data;
	size_t len, cap;
};

static void mem_write(png_structp png, png_bytep bytes, png_size_t n) {
	struct membuf *mb = png_get_io_ptr(png);

	if (mb->len + n > mb->cap) {
		size_t cap = mb->cap ? mb->cap * 2 : (1 << 16);

		while (cap < mb->len + n) {
			cap *= 2;
		}

		uint8_t *data = realloc(mb->data, cap);

		if (!data) {
			png_error(png, "out of memory");
		}

		mb->data = data;
		mb->cap = cap;
	}

	memcpy(mb->data + mb->len, bytes, n);
	mb->len += n;
}

static void mem_flush(png_structp png) {
	(void)png;
}

static bool is_opaque(const struct image *img) {
	size_t count = (size_t)img->width * img->height;

	for (size_t i = 0; i < count; i++) {
		if ((img->px[i] >> 24) != 0xff) {
			return false;
		}
	}

	return true;
}

bool image_encode_png(const struct image *img, uint8_t **out, size_t *out_len) {
	/* volatile: read again after libpng's longjmp-based error handling is armed. */
	volatile bool opaque = is_opaque(img);
	struct membuf mb = {0};
	uint8_t *row = malloc((size_t)img->width * 4);
	png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
	png_infop info = png ? png_create_info_struct(png) : NULL;

	if (!row || !png || !info) {
		goto fail;
	}

	if (setjmp(png_jmpbuf(png))) {
		goto fail;
	}

	png_set_write_fn(png, &mb, mem_write, mem_flush);

	png_set_IHDR(png, info, img->width, img->height, 8,
		opaque ? PNG_COLOR_TYPE_RGB : PNG_COLOR_TYPE_RGB_ALPHA,
		PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);

	/* Favour speed: the file should exist before the key is released. */
	png_set_compression_level(png, 3);
	png_set_filter(png, 0, PNG_FILTER_NONE | PNG_FILTER_SUB | PNG_FILTER_UP);
	png_write_info(png, info);

	for (int y = 0; y < img->height; y++) {
		const uint32_t *src = img->px + (size_t)y * img->width;
		uint8_t *dst = row;

		for (int x = 0; x < img->width; x++) {
			uint32_t p = src[x];
			uint32_t a = p >> 24;
			uint32_t r = (p >> 16) & 0xff;
			uint32_t g = (p >> 8) & 0xff;
			uint32_t b = p & 0xff;

			if (opaque) {
				*dst++ = r;
				*dst++ = g;
				*dst++ = b;
				continue;
			}

			if (a != 0 && a != 255) {
				r = r * 255 / a;
				g = g * 255 / a;
				b = b * 255 / a;
				r = r > 255 ? 255 : r;
				g = g > 255 ? 255 : g;
				b = b > 255 ? 255 : b;
			}

			*dst++ = r;
			*dst++ = g;
			*dst++ = b;
			*dst++ = a;
		}

		png_write_row(png, row);
	}

	png_write_end(png, info);
	png_destroy_write_struct(&png, &info);
	free(row);
	*out = mb.data;
	*out_len = mb.len;
	return true;

fail:
	if (png) {
		png_destroy_write_struct(&png, info ? &info : NULL);
	}

	free(row);
	free(mb.data);
	complain("could not encode the PNG");
	return false;
}
