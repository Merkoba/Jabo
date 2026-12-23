/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <png.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <jpeglib.h>
#include <webp/encode.h>

#include "image.h"

/* The pixel layouts that can be read, named and numbered as Qt's
 * QImage::Format has them. What the compositor sends, a wl_shm format, is
 * one of these. */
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

struct image *image_from_pixels(uint32_t qformat, int width, int height,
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
		complain("the compositor sent pixel format %u, which jabo does not understand", qformat);
		return NULL;
	}

	if (width <= 0 || height <= 0 || stride < width * bpp ||
			len < (size_t)stride * (height - 1) + (size_t)width * bpp) {
		complain("the compositor sent a truncated image (%dx%d, stride %d, %zu bytes)",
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

/* wl_shm formats: the two the protocol numbers itself, and DRM's four
 * character codes for the rest. */
#define FOURCC(a, b, c, d) \
	((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

bool image_shm_qformat(uint32_t shm_format, uint32_t *qformat) {
	static const struct {
		uint32_t shm, q;
	} known[] = {
		{ 0, QFMT_ARGB32_PRE },
		{ 1, QFMT_RGB32 },
		{ FOURCC('X', 'B', '2', '4'), QFMT_RGBX8888 },
		{ FOURCC('A', 'B', '2', '4'), QFMT_RGBA8888_PRE },
		{ FOURCC('X', 'R', '3', '0'), QFMT_RGB30 },
		{ FOURCC('A', 'R', '3', '0'), QFMT_A2RGB30_PRE },
		{ FOURCC('X', 'B', '3', '0'), QFMT_BGR30 },
		{ FOURCC('A', 'B', '3', '0'), QFMT_A2BGR30_PRE },
	};

	for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
		if (known[i].shm == shm_format) {
			*qformat = known[i].q;
			return true;
		}
	}

	return false;
}

struct image *image_from_shm(uint32_t shm_format, int width, int height,
		int stride, const uint8_t *data, size_t len) {
	uint32_t qformat;

	if (!image_shm_qformat(shm_format, &qformat)) {
		complain("the compositor sent pixel format 0x%08x, which jabo does not understand",
			shm_format);

		return NULL;
	}

	return image_from_pixels(qformat, width, height, stride, data, len);
}

struct image *image_upright(const struct image *img, int transform) {
	bool turned = transform & 1;
	int w = img->width, h = img->height;
	struct image *out = turned ? image_new(h, w) : image_new(w, h);

	if (!out) {
		return NULL;
	}

	for (int y = 0; y < out->height; y++) {
		uint32_t *dst = out->px + (size_t)y * out->width;

		for (int i = 0; i < out->width; i++) {
			/* A flipped monitor shows everything mirrored, whichever way
			 * it is turned as well. */
			int x = (transform & 4) ? out->width - 1 - i : i;
			int sx, sy;

			/* Where in the turned picture this upright pixel is. */
			switch (transform & 3) {
			case 1:
				sx = y;
				sy = h - 1 - x;
				break;
			case 2:
				sx = w - 1 - x;
				sy = h - 1 - y;
				break;
			case 3:
				sx = w - 1 - y;
				sy = x;
				break;
			default:
				sx = x;
				sy = y;
				break;
			}

			dst[i] = img->px[(size_t)sy * w + sx];
		}
	}

	return out;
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

/* ------------------------------------------------------------------------
 * The other formats
 * --------------------------------------------------------------------- */

bool image_format_from_name(const char *name, enum image_format *out) {
	if (strcasecmp(name, "png") == 0) {
		*out = IMAGE_PNG;
	}
	else if (strcasecmp(name, "jpg") == 0 || strcasecmp(name, "jpeg") == 0) {
		*out = IMAGE_JPEG;
	}
	else if (strcasecmp(name, "webp") == 0) {
		*out = IMAGE_WEBP;
	}
	else {
		return false;
	}

	return true;
}

bool image_format_from_path(const char *path, enum image_format *out) {
	const char *slash = strrchr(path, '/');
	const char *dot = strrchr(slash ? slash + 1 : path, '.');

	return dot && image_format_from_name(dot + 1, out);
}

const char *image_format_extension(enum image_format format) {
	switch (format) {
	case IMAGE_JPEG:
		return "jpg";
	case IMAGE_WEBP:
		return "webp";
	default:
		return "png";
	}
}

/* Undoes the premultiplication of one pixel into R, G, B, A bytes. */
static void straight_rgba(uint32_t p, uint8_t *dst) {
	uint32_t a = p >> 24;
	uint32_t r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff;

	if (a != 0 && a != 255) {
		r = r * 255 / a;
		g = g * 255 / a;
		b = b * 255 / a;
		r = r > 255 ? 255 : r;
		g = g > 255 ? 255 : g;
		b = b > 255 ? 255 : b;
	}

	dst[0] = (uint8_t)r;
	dst[1] = (uint8_t)g;
	dst[2] = (uint8_t)b;
	dst[3] = (uint8_t)a;
}

struct jpeg_failure {
	struct jpeg_error_mgr mgr;
	jmp_buf jump;
};

static void jpeg_bail(j_common_ptr cinfo) {
	struct jpeg_failure *failure = (struct jpeg_failure *)cinfo->err;
	longjmp(failure->jump, 1);
}

static bool encode_jpeg(const struct image *img, int quality, uint8_t **out, size_t *out_len) {
	struct jpeg_compress_struct cinfo;
	struct jpeg_failure failure;
	unsigned char *data = NULL;
	unsigned long len = 0;
	uint8_t *row = malloc((size_t)img->width * 3);

	if (!row) {
		complain("could not encode the JPEG");
		return false;
	}

	cinfo.err = jpeg_std_error(&failure.mgr);
	failure.mgr.error_exit = jpeg_bail;

	if (setjmp(failure.jump)) {
		jpeg_destroy_compress(&cinfo);
		free(row);
		free(data);
		complain("could not encode the JPEG");
		return false;
	}

	jpeg_create_compress(&cinfo);
	jpeg_mem_dest(&cinfo, &data, &len);

	cinfo.image_width = (JDIMENSION)img->width;
	cinfo.image_height = (JDIMENSION)img->height;
	cinfo.input_components = 3;
	cinfo.in_color_space = JCS_RGB;
	jpeg_set_defaults(&cinfo);
	jpeg_set_quality(&cinfo, quality, TRUE);

	/* Full colour resolution: halving it smears the edges of text, which is
	 * most of what a screenshot is. */
	cinfo.comp_info[0].h_samp_factor = 1;
	cinfo.comp_info[0].v_samp_factor = 1;
	jpeg_start_compress(&cinfo, TRUE);

	for (int y = 0; y < img->height; y++) {
		const uint32_t *src = img->px + (size_t)y * img->width;
		uint8_t *dst = row;

		for (int x = 0; x < img->width; x++) {
			/* Premultiplied over white: the colour plus what shows through. */
			uint32_t p = src[x], rest = 255 - (p >> 24);
			uint32_t r = ((p >> 16) & 0xff) + rest;
			uint32_t g = ((p >> 8) & 0xff) + rest;
			uint32_t b = (p & 0xff) + rest;

			*dst++ = (uint8_t)(r > 255 ? 255 : r);
			*dst++ = (uint8_t)(g > 255 ? 255 : g);
			*dst++ = (uint8_t)(b > 255 ? 255 : b);
		}

		JSAMPROW rows[1] = { row };
		jpeg_write_scanlines(&cinfo, rows, 1);
	}

	jpeg_finish_compress(&cinfo);
	jpeg_destroy_compress(&cinfo);
	free(row);
	*out = data;
	*out_len = len;
	return true;
}

static bool encode_webp(const struct image *img, int quality, uint8_t **out, size_t *out_len) {
	if (img->width > WEBP_MAX_DIMENSION || img->height > WEBP_MAX_DIMENSION) {
		complain("a WebP image cannot be larger than %d pixels a side, this one is %dx%d",
			WEBP_MAX_DIMENSION, img->width, img->height);

		return false;
	}

	size_t count = (size_t)img->width * img->height;
	uint8_t *rgba = malloc(count * 4);

	if (!rgba) {
		complain("could not encode the WebP");
		return false;
	}

	for (size_t i = 0; i < count; i++) {
		straight_rgba(img->px[i], rgba + i * 4);
	}

	uint8_t *encoded = NULL;
	size_t len = quality >= 100 ?
		WebPEncodeLosslessRGBA(rgba, img->width, img->height, img->width * 4, &encoded) :
		WebPEncodeRGBA(rgba, img->width, img->height, img->width * 4, (float)quality, &encoded);

	free(rgba);

	/* Handed back in memory of our own, so that the caller can free() it
	 * like the other formats. */
	uint8_t *copy = len > 0 ? malloc(len) : NULL;

	if (copy) {
		memcpy(copy, encoded, len);
	}

	WebPFree(encoded);

	if (!copy) {
		complain("could not encode the WebP");
		return false;
	}

	*out = copy;
	*out_len = len;
	return true;
}

bool image_encode(const struct image *img, enum image_format format, int quality,
		uint8_t **out, size_t *out_len) {
	quality = clampi(quality, 1, 100);

	switch (format) {
	case IMAGE_JPEG:
		return encode_jpeg(img, quality, out, out_len);
	case IMAGE_WEBP:
		return encode_webp(img, quality, out, out_len);
	default:
		return image_encode_png(img, out, out_len);
	}
}

/* ------------------------------------------------------------------------
 * Colours as text
 * --------------------------------------------------------------------- */

bool color_format_from_name(const char *name, enum color_format *out) {
	if (strcasecmp(name, "hex") == 0) {
		*out = COLOR_HEX;
	}
	else if (strcasecmp(name, "rgb") == 0) {
		*out = COLOR_RGB;
	}
	else if (strcasecmp(name, "hsl") == 0) {
		*out = COLOR_HSL;
	}
	else {
		return false;
	}

	return true;
}

void color_text(uint32_t pixel, enum color_format format, char *out, size_t len) {
	int r = (pixel >> 16) & 0xff, g = (pixel >> 8) & 0xff, b = pixel & 0xff;

	if (format == COLOR_RGB) {
		snprintf(out, len, "rgb(%d, %d, %d)", r, g, b);
		return;
	}

	if (format != COLOR_HSL) {
		snprintf(out, len, "#%02x%02x%02x", r, g, b);
		return;
	}

	int max = r > g ? (r > b ? r : b) : (g > b ? g : b);
	int min = r < g ? (r < b ? r : b) : (g < b ? g : b);
	int span = max - min, sum = max + min;
	double hue = 0.0, sat = 0.0;

	if (span > 0) {
		sat = (double)span / (sum > 255 ? 510 - sum : sum);

		if (max == r) {
			hue = (double)(g - b) / span + (g < b ? 6.0 : 0.0);
		}
		else if (max == g) {
			hue = (double)(b - r) / span + 2.0;
		}
		else {
			hue = (double)(r - g) / span + 4.0;
		}
	}

	snprintf(out, len, "hsl(%d, %d%%, %d%%)", (int)(hue * 60.0 + 0.5) % 360,
		(int)(sat * 100.0 + 0.5), (int)(sum / 510.0 * 100.0 + 0.5));
}
