/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_IMAGE_H
#define JABO_IMAGE_H

#include "jabo.h"

struct image *image_new(int width, int height);
void image_free(struct image *img);

/* Converts raw pixels in one of the layouts that image.c lists, which are
 * named and numbered as Qt's QImage::Format has them, into an image. Returns
 * NULL on an unsupported format. */
struct image *image_from_pixels(uint32_t qformat, int width, int height,
	int stride, const uint8_t *data, size_t len);

/* The same for pixels described by a wl_shm format, which is what the
 * compositor reports. */
struct image *image_from_shm(uint32_t shm_format, int width, int height,
	int stride, const uint8_t *data, size_t len);

/* Whether a wl_shm format is one of those layouts, and which. */
bool image_shm_qformat(uint32_t shm_format, uint32_t *qformat);

/* A copy of a picture of a turned or mirrored monitor, set upright again.
 * The transform is a wl_output one, 0 to 7. */
struct image *image_upright(const struct image *img, int transform);

struct image *image_crop(const struct image *img, struct rect r);

/* Forces every pixel to be fully opaque. */
void image_make_opaque(struct image *img);

/* Encodes to PNG in memory. The caller frees *out. */
bool image_encode_png(const struct image *img, uint8_t **out, size_t *out_len);

enum image_format {
	IMAGE_PNG,
	IMAGE_JPEG,
	IMAGE_WEBP,
};

/* "png", "jpg", "jpeg" or "webp", in any case. */
bool image_format_from_name(const char *name, enum image_format *out);

/* The same, going by the extension of a file name. */
bool image_format_from_path(const char *path, enum image_format *out);

/* Without the dot. */
const char *image_format_extension(enum image_format format);

/* Encodes to any of the formats in memory. The caller frees *out. Quality
 * runs from 1 to 100 and is ignored for PNG; JPEG has no transparency, so
 * see-through pixels are laid over white; WebP at 100 is lossless. */
bool image_encode(const struct image *img, enum image_format format, int quality,
	uint8_t **out, size_t *out_len);

/* How the colour of a pixel is written out. */
enum color_format {
	COLOR_HEX, /* #1a2b3c */
	COLOR_RGB, /* rgb(26, 43, 60) */
	COLOR_HSL, /* hsl(210, 40%, 17%) */
};

/* "hex", "rgb" or "hsl", in any case. */
bool color_format_from_name(const char *name, enum color_format *out);

/* Writes the colour of an opaque pixel as text. 32 bytes are enough. */
void color_text(uint32_t pixel, enum color_format format, char *out, size_t len);

#endif
