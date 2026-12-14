/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_IMAGE_H
#define JABO_IMAGE_H

#include "jabo.h"

struct image *image_new(int width, int height);
void image_free(struct image *img);

/* Converts raw pixels described by a QImage::Format value (which is what
 * KWin reports) into an image. Returns NULL on an unsupported format. */
struct image *image_from_qimage(uint32_t qformat, int width, int height,
	int stride, const uint8_t *data, size_t len);

struct image *image_crop(const struct image *img, struct rect r);

/* Forces every pixel to be fully opaque. */
void image_make_opaque(struct image *img);

/* Encodes to PNG in memory. The caller frees *out. */
bool image_encode_png(const struct image *img, uint8_t **out, size_t *out_len);

#endif
