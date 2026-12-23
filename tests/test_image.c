/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <png.h>
#include <stdlib.h>
#include <string.h>
#include <webp/decode.h>

#include "check.h"
#include "image.h"

/* The pixel layouts, numbered as image.c has them. */
enum {
	RGB32 = 4, ARGB32 = 5, ARGB32_PRE = 6,
	RGBX8888 = 16, RGBA8888 = 17, RGBA8888_PRE = 18,
	BGR30 = 19, A2BGR30_PRE = 20, RGB30 = 21, A2RGB30_PRE = 22,
	RGBX64 = 25, RGBA64 = 26, RGBA64_PRE = 27,
};

/* A picture in which every pixel says where it is. */
static struct image *numbered(int w, int h) {
	struct image *img = image_new(w, h);

	for (int y = 0; img && y < h; y++) {
		for (int x = 0; x < w; x++) {
			img->px[y * w + x] = 0xff000000u | ((uint32_t)x << 16) | ((uint32_t)y << 8) | 0x7f;
		}
	}

	return img;
}

static void test_new(void) {
	struct image *img = image_new(3, 2);

	CHECK(img && img->width == 3 && img->height == 2 && img->px);
	image_free(img);
	image_free(NULL);

	CHECK(image_new(0, 5) == NULL);
	CHECK(image_new(5, 0) == NULL);
	CHECK(image_new(-1, 5) == NULL);
	CHECK(image_new(65536, 1) == NULL);
}

static void test_crop(void) {
	struct image *img = numbered(8, 6);
	struct image *c = image_crop(img, (struct rect){ 2, 1, 3, 4 });

	CHECK(c && c->width == 3 && c->height == 4);

	for (int y = 0; c && y < c->height; y++) {
		for (int x = 0; x < c->width; x++) {
			CHECK(c->px[y * c->width + x] == img->px[(y + 1) * 8 + (x + 2)]);
		}
	}

	image_free(c);

	/* The whole picture. */
	c = image_crop(img, (struct rect){ 0, 0, 8, 6 });
	CHECK(c && c->width == 8 && c->height == 6);
	CHECK(c && memcmp(c->px, img->px, 8 * 6 * 4) == 0);
	image_free(c);

	/* One pixel, the last one. */
	c = image_crop(img, (struct rect){ 7, 5, 1, 1 });
	CHECK(c && c->width == 1 && c->height == 1 && c->px[0] == img->px[5 * 8 + 7]);
	image_free(c);

	/* Hanging off the edges: only what is inside comes back. */
	c = image_crop(img, (struct rect){ -2, -3, 5, 5 });
	CHECK(c && c->width == 3 && c->height == 2 && c->px[0] == img->px[0]);
	image_free(c);

	c = image_crop(img, (struct rect){ 6, 4, 10, 10 });
	CHECK(c && c->width == 2 && c->height == 2 && c->px[3] == img->px[5 * 8 + 7]);
	image_free(c);

	/* Entirely outside, or empty: nothing. */
	CHECK(image_crop(img, (struct rect){ 8, 0, 4, 4 }) == NULL);
	CHECK(image_crop(img, (struct rect){ -4, 0, 4, 4 }) == NULL);
	CHECK(image_crop(img, (struct rect){ 2, 2, 0, 3 }) == NULL);

	image_free(img);
}

static void test_make_opaque(void) {
	struct image *img = image_new(2, 1);

	img->px[0] = 0x00123456u;
	img->px[1] = 0x80402010u;
	image_make_opaque(img);
	CHECK(img->px[0] == 0xff123456u);
	CHECK(img->px[1] == 0xff402010u);
	image_free(img);
}

/* Converts a single pixel given as bytes in memory order. */
static uint32_t one(uint32_t format, const uint8_t *bytes, size_t len) {
	struct image *img = image_from_pixels(format, 1, 1, (int)len, bytes, len);
	uint32_t p = img ? img->px[0] : 0xdeadbeefu;

	image_free(img);
	return p;
}

static uint32_t one32(uint32_t format, uint32_t value) {
	uint8_t bytes[4];

	memcpy(bytes, &value, 4);
	return one(format, bytes, 4);
}

static uint32_t one64(uint32_t format, uint64_t value) {
	uint8_t bytes[8];

	memcpy(bytes, &value, 8);
	return one(format, bytes, 8);
}

static void test_formats(void) {
	/* The 0xAARRGGBB family. */
	CHECK(one32(RGB32, 0x00112233u) == 0xff112233u);
	CHECK(one32(ARGB32_PRE, 0x80402010u) == 0x80402010u);
	CHECK(one32(ARGB32, 0xff112233u) == 0xff112233u);
	CHECK(one32(ARGB32, 0x00ffffffu) == 0x00000000u);

	/* Straight alpha is premultiplied on the way in: 255 * 128 / 255. */
	CHECK(one32(ARGB32, 0x80ff8000u) == 0x80804000u);

	/* The byte-ordered family: R, G, B, A in memory. */
	const uint8_t rgba[4] = { 0x11, 0x22, 0x33, 0xff };
	const uint8_t half[4] = { 0xff, 0x80, 0x00, 0x80 };

	CHECK(one(RGBX8888, rgba, 4) == 0xff112233u);
	CHECK(one(RGBA8888, rgba, 4) == 0xff112233u);
	CHECK(one(RGBA8888_PRE, rgba, 4) == 0xff112233u);
	CHECK(one(RGBX8888, half, 4) == 0xffff8000u);
	CHECK(one(RGBA8888, half, 4) == 0x80804000u);
	CHECK(one(RGBA8888_PRE, half, 4) == 0x80ff8000u);

	/* Ten bits a channel; the top eight of each are kept. RGB30 has red
	 * highest, BGR30 blue. */
	uint32_t deep = (0x3u << 30) | (0x3ffu << 20) | (0x200u << 10) | 0x004u;

	CHECK(one32(RGB30, deep) == 0xffff8001u);
	CHECK(one32(BGR30, deep) == 0xff0180ffu);
	CHECK(one32(A2RGB30_PRE, deep) == 0xffff8001u);
	CHECK(one32(A2BGR30_PRE, deep) == 0xff0180ffu);
	CHECK(one32(RGB30, deep & 0x3fffffffu) == 0xffff8001u);
	CHECK((one32(A2RGB30_PRE, 0x40000000u) >> 24) == 85);
	CHECK((one32(A2RGB30_PRE, 0x00000000u) >> 24) == 0);

	/* Sixteen bits a channel, red lowest; the high byte of each is kept. */
	uint64_t wide = 0xffff332222221111ull;
	uint64_t wide_half = 0x80000000808fffffull;

	CHECK(one64(RGBX64, wide) == 0xff112233u);
	CHECK(one64(RGBA64, wide) == 0xff112233u);
	CHECK(one64(RGBA64_PRE, wide) == 0xff112233u);
	CHECK(one64(RGBX64, wide_half) == 0xffff8000u);
	CHECK(one64(RGBA64, wide_half) == 0x80804000u);
	CHECK(one64(RGBA64_PRE, wide_half) == 0x80ff8000u);
}

static void test_layout(void) {
	/* Two rows of two pixels with four bytes of padding after each. */
	uint8_t data[24];
	uint32_t px[4] = { 0xff000001u, 0xff000002u, 0xff000003u, 0xff000004u };

	memset(data, 0xee, sizeof(data));
	memcpy(data, &px[0], 8);
	memcpy(data + 12, &px[2], 8);

	struct image *img = image_from_pixels(ARGB32_PRE, 2, 2, 12, data, sizeof(data));

	CHECK(img && img->width == 2 && img->height == 2);
	CHECK(img && memcmp(img->px, px, sizeof(px)) == 0);
	image_free(img);

	/* The last row may come without its padding. */
	img = image_from_pixels(ARGB32_PRE, 2, 2, 12, data, 20);
	CHECK(img != NULL);
	image_free(img);

	/* What cannot be right is refused, and said to be. */
	int before = check_complaints;

	CHECK(image_from_pixels(ARGB32_PRE, 2, 2, 12, data, 19) == NULL);
	CHECK(image_from_pixels(ARGB32_PRE, 2, 2, 7, data, sizeof(data)) == NULL);
	CHECK(image_from_pixels(ARGB32_PRE, 0, 2, 12, data, sizeof(data)) == NULL);
	CHECK(image_from_pixels(ARGB32_PRE, 2, -1, 12, data, sizeof(data)) == NULL);
	CHECK(image_from_pixels(RGBA64, 2, 2, 12, data, sizeof(data)) == NULL);
	CHECK(image_from_pixels(3, 2, 2, 12, data, sizeof(data)) == NULL);
	CHECK(image_from_pixels(999, 2, 2, 12, data, sizeof(data)) == NULL);
	CHECK(check_complaints == before + 7);
}

/* ------------------------------------------------------------------------
 * Encoding
 * --------------------------------------------------------------------- */

struct source {
	const uint8_t *data;
	size_t len, at;
};

static void source_read(png_structp png, png_bytep out, png_size_t n) {
	struct source *src = png_get_io_ptr(png);

	if (src->at + n > src->len) {
		png_error(png, "short");
	}

	memcpy(out, src->data + src->at, n);
	src->at += n;
}

/* Decodes a PNG into straight R, G, B, A bytes. */
static uint8_t *decode_png(const uint8_t *data, size_t len, int *w, int *h, int *color_type) {
	struct source src = { data, len, 0 };
	png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
	png_infop info = png_create_info_struct(png);
	uint8_t *volatile out = NULL;

	if (setjmp(png_jmpbuf(png))) {
		png_destroy_read_struct(&png, &info, NULL);
		free(out);
		return NULL;
	}

	png_set_read_fn(png, &src, source_read);
	png_read_info(png, info);
	*w = (int)png_get_image_width(png, info);
	*h = (int)png_get_image_height(png, info);
	*color_type = png_get_color_type(png, info);
	png_set_add_alpha(png, 0xff, PNG_FILLER_AFTER);
	png_read_update_info(png, info);
	out = malloc((size_t)*w * *h * 4);

	for (int y = 0; y < *h; y++) {
		png_read_row(png, out + (size_t)y * *w * 4, NULL);
	}

	png_read_end(png, NULL);
	png_destroy_read_struct(&png, &info, NULL);
	return out;
}

static void test_png(void) {
	/* Opaque: comes back exactly, and without an alpha channel. */
	struct image *img = numbered(7, 5);
	uint8_t *data = NULL, *rgba;
	size_t len = 0;
	int w = 0, h = 0, type = -1;

	CHECK(image_encode_png(img, &data, &len));
	CHECK(len > 8 && memcmp(data, "\x89PNG\r\n\x1a\n", 8) == 0);

	rgba = decode_png(data, len, &w, &h, &type);
	CHECK(rgba && w == 7 && h == 5 && type == PNG_COLOR_TYPE_RGB);

	for (int i = 0; rgba && i < w * h; i++) {
		uint32_t p = img->px[i];

		CHECK(rgba[i * 4] == ((p >> 16) & 0xff) && rgba[i * 4 + 1] == ((p >> 8) & 0xff) &&
			rgba[i * 4 + 2] == (p & 0xff) && rgba[i * 4 + 3] == 0xff);
	}

	free(rgba);
	free(data);
	image_free(img);

	/* With transparency: an alpha channel, and the premultiplication is
	 * undone. */
	img = image_new(3, 1);
	img->px[0] = 0xff102030u;
	img->px[1] = 0x80804000u;
	img->px[2] = 0x00000000u;
	data = NULL;

	CHECK(image_encode_png(img, &data, &len));
	rgba = decode_png(data, len, &w, &h, &type);
	CHECK(rgba && w == 3 && h == 1 && type == PNG_COLOR_TYPE_RGB_ALPHA);
	CHECK(rgba && memcmp(rgba, "\x10\x20\x30\xff", 4) == 0);
	CHECK(rgba && rgba[4] == 0xff && rgba[5] == 0x7f && rgba[6] == 0x00 && rgba[7] == 0x80);
	CHECK(rgba && rgba[11] == 0x00);
	free(rgba);
	free(data);
	image_free(img);
}

static void test_jpeg(void) {
	struct image *img = numbered(16, 16);
	uint8_t *data = NULL;
	size_t len = 0;

	CHECK(image_encode(img, IMAGE_JPEG, 90, &data, &len));
	CHECK(len > 4 && data[0] == 0xff && data[1] == 0xd8);
	CHECK(len > 4 && data[len - 2] == 0xff && data[len - 1] == 0xd9);
	free(data);

	/* Lower quality, smaller file. */
	uint8_t *low = NULL, *high = NULL;
	size_t low_len = 0, high_len = 0;

	CHECK(image_encode(img, IMAGE_JPEG, 10, &low, &low_len));
	CHECK(image_encode(img, IMAGE_JPEG, 100, &high, &high_len));
	CHECK(low_len < high_len);
	free(low);
	free(high);
	image_free(img);
}

static void test_webp(void) {
	struct image *img = image_new(4, 2);
	uint8_t *data = NULL;
	size_t len = 0;

	for (int i = 0; i < 8; i++) {
		img->px[i] = 0xff000000u | (uint32_t)(i * 0x1f2b37);
	}

	img->px[5] = 0x80804000u;
	img->px[6] = 0x00000000u;

	/* At 100 it is lossless: every pixel comes back as it went in. */
	CHECK(image_encode(img, IMAGE_WEBP, 100, &data, &len));
	CHECK(len > 12 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WEBP", 4) == 0);

	int w = 0, h = 0;
	uint8_t *rgba = WebPDecodeRGBA(data, len, &w, &h);

	CHECK(rgba && w == 4 && h == 2);

	for (int i = 0; rgba && i < 8; i++) {
		uint32_t p = img->px[i];

		if (i == 5) {
			CHECK(rgba[20] == 0xff && rgba[21] == 0x7f && rgba[22] == 0x00 && rgba[23] == 0x80);
		}
		else if (i == 6) {
			CHECK(rgba[27] == 0x00);
		}
		else {
			CHECK(rgba[i * 4] == ((p >> 16) & 0xff) && rgba[i * 4 + 1] == ((p >> 8) & 0xff) &&
				rgba[i * 4 + 2] == (p & 0xff) && rgba[i * 4 + 3] == 0xff);
		}
	}

	WebPFree(rgba);
	free(data);
	data = NULL;

	CHECK(image_encode(img, IMAGE_WEBP, 80, &data, &len));
	CHECK(len > 12 && memcmp(data, "RIFF", 4) == 0);
	CHECK(WebPGetInfo(data, len, &w, &h) && w == 4 && h == 2);
	free(data);
	image_free(img);
}

static void test_format_names(void) {
	enum image_format f = IMAGE_PNG;

	CHECK(image_format_from_name("png", &f) && f == IMAGE_PNG);
	CHECK(image_format_from_name("jpg", &f) && f == IMAGE_JPEG);
	CHECK(image_format_from_name("JPEG", &f) && f == IMAGE_JPEG);
	CHECK(image_format_from_name("WebP", &f) && f == IMAGE_WEBP);
	CHECK(!image_format_from_name("gif", &f));
	CHECK(!image_format_from_name("", &f));

	CHECK(image_format_from_path("/tmp/shot.jpg", &f) && f == IMAGE_JPEG);
	CHECK(image_format_from_path("shot.v2.webp", &f) && f == IMAGE_WEBP);
	CHECK(image_format_from_path("a/b.c/shot.PNG", &f) && f == IMAGE_PNG);

	/* No extension, an unknown one, or a dot that belongs to a folder. */
	f = IMAGE_PNG;
	CHECK(!image_format_from_path("/tmp/shot", &f) && f == IMAGE_PNG);
	CHECK(!image_format_from_path("/tmp/shot.bmp", &f) && f == IMAGE_PNG);
	CHECK(!image_format_from_path("/tmp/dir.jpg/shot", &f) && f == IMAGE_PNG);

	CHECK(strcmp(image_format_extension(IMAGE_PNG), "png") == 0);
	CHECK(strcmp(image_format_extension(IMAGE_JPEG), "jpg") == 0);
	CHECK(strcmp(image_format_extension(IMAGE_WEBP), "webp") == 0);
}

static bool colour_is(uint32_t pixel, enum color_format format, const char *want) {
	char text[32];

	color_text(pixel, format, text, sizeof(text));
	return strcmp(text, want) == 0;
}

static void test_colours(void) {
	enum color_format f = COLOR_HEX;

	CHECK(color_format_from_name("hex", &f) && f == COLOR_HEX);
	CHECK(color_format_from_name("RGB", &f) && f == COLOR_RGB);
	CHECK(color_format_from_name("hsl", &f) && f == COLOR_HSL);
	CHECK(!color_format_from_name("cmyk", &f));
	CHECK(!color_format_from_name("", &f));

	CHECK(colour_is(0xff1a2b3cu, COLOR_HEX, "#1a2b3c"));
	CHECK(colour_is(0xff000000u, COLOR_HEX, "#000000"));
	CHECK(colour_is(0xffffffffu, COLOR_HEX, "#ffffff"));
	CHECK(colour_is(0xff1a2b3cu, COLOR_RGB, "rgb(26, 43, 60)"));
	CHECK(colour_is(0xffffffffu, COLOR_RGB, "rgb(255, 255, 255)"));

	/* Greys have no hue and no saturation. */
	CHECK(colour_is(0xff000000u, COLOR_HSL, "hsl(0, 0%, 0%)"));
	CHECK(colour_is(0xffffffffu, COLOR_HSL, "hsl(0, 0%, 100%)"));
	CHECK(colour_is(0xff808080u, COLOR_HSL, "hsl(0, 0%, 50%)"));

	CHECK(colour_is(0xffff0000u, COLOR_HSL, "hsl(0, 100%, 50%)"));
	CHECK(colour_is(0xff00ff00u, COLOR_HSL, "hsl(120, 100%, 50%)"));
	CHECK(colour_is(0xff0000ffu, COLOR_HSL, "hsl(240, 100%, 50%)"));
	CHECK(colour_is(0xffff00ffu, COLOR_HSL, "hsl(300, 100%, 50%)"));
	CHECK(colour_is(0xff1a2b3cu, COLOR_HSL, "hsl(210, 40%, 17%)"));

	/* A hue just short of a full turn does not round up to 360. */
	CHECK(colour_is(0xffff0001u, COLOR_HSL, "hsl(0, 100%, 50%)"));
}

/* wl_shm formats: 0 and 1, and DRM's four character codes. */
#define FOURCC(a, b, c, d) \
	((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

static uint32_t one_shm(uint32_t format, uint32_t pixel) {
	struct image *img = image_from_shm(format, 1, 1, 4, (const uint8_t *)&pixel, 4);
	uint32_t out = img ? img->px[0] : 0xdeadbeefu;

	image_free(img);
	return out;
}

static void test_shm_formats(void) {
	uint32_t q = 0;

	CHECK(one_shm(0, 0x80402010u) == 0x80402010u);                       /* ARGB8888 */
	CHECK(one_shm(1, 0x00112233u) == 0xff112233u);                       /* XRGB8888 */
	CHECK(one_shm(FOURCC('X', 'B', '2', '4'), 0x00332211u) == 0xff112233u);
	CHECK(one_shm(FOURCC('A', 'B', '2', '4'), 0x80102030u) == 0x80302010u);
	CHECK(one_shm(FOURCC('X', 'R', '3', '0'), (0x3ffu << 20) | (0x200u << 10)) == 0xffff8000u);
	CHECK(one_shm(FOURCC('X', 'B', '3', '0'), (0x3ffu << 20) | (0x200u << 10)) == 0xff0080ffu);

	CHECK(image_shm_qformat(1, &q) && q == RGB32);
	CHECK(image_shm_qformat(FOURCC('A', 'B', '3', '0'), &q) && q == A2BGR30_PRE);
	CHECK(!image_shm_qformat(FOURCC('N', 'V', '1', '2'), &q));

	int before = check_complaints;

	CHECK(image_from_shm(FOURCC('N', 'V', '1', '2'), 1, 1, 4, (const uint8_t *)&q, 4) == NULL);
	CHECK(check_complaints == before + 1);
}

/* A monitor shows the numbered picture; `transform` says how it is mounted,
 * and so what its own pixels hold. Setting that upright gives the picture
 * back, whichever way it was turned. */
static void test_upright(void) {
	struct image *img = numbered(5, 3);

	/* On a monitor turned by 90 degrees, what is seen at (x, y) is here
	 * among the monitor's own pixels. */
	struct image *turned = image_new(3, 5);

	for (int y = 0; y < 3; y++) {
		for (int x = 0; x < 5; x++) {
			turned->px[(4 - x) * 3 + y] = img->px[y * 5 + x];
		}
	}

	struct image *up = image_upright(turned, 1);

	CHECK(up && up->width == 5 && up->height == 3);
	CHECK(up && memcmp(up->px, img->px, 15 * 4) == 0);
	image_free(up);

	/* Each one is undone by its opposite: the turns by the turn the other
	 * way, the mirrored ones by themselves. */
	static const int opposite[8] = { 0, 3, 2, 1, 4, 5, 6, 7 };

	for (int t = 0; t < 8; t++) {
		struct image *a = image_upright(img, t);
		struct image *b = a ? image_upright(a, opposite[t]) : NULL;

		CHECK(a && a->width == ((t & 1) ? 3 : 5) && a->height == ((t & 1) ? 5 : 3));
		CHECK(b && b->width == 5 && b->height == 3 && memcmp(b->px, img->px, 15 * 4) == 0);

		/* And none of them but the first leaves the picture as it was. */
		if (t != 0 && a && !(t & 1)) {
			CHECK(memcmp(a->px, img->px, 15 * 4) != 0);
		}

		image_free(a);
		image_free(b);
	}

	/* Upside down, the first pixel is the last. */
	up = image_upright(img, 2);
	CHECK(up && up->px[0] == img->px[14] && up->px[14] == img->px[0]);
	image_free(up);

	/* Mirrored, every row runs the other way. */
	up = image_upright(img, 4);
	CHECK(up && up->px[0] == img->px[4] && up->px[5] == img->px[9]);
	image_free(up);

	image_free(turned);
	image_free(img);
}

int main(void) {
	test_new();
	test_crop();
	test_make_opaque();
	test_formats();
	test_shm_formats();
	test_upright();
	test_layout();
	test_png();
	test_jpeg();
	test_webp();
	test_format_names();
	test_colours();
	return check_result();
}
