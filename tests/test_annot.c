/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "annot.h"

static bool near(double a, double b) {
	return fabs(a - b) < 1e-6;
}

static void test_color_parse(void) {
	uint32_t c = 0;

	CHECK(annot_color_parse("#e01b24", &c) && c == 0xe01b24);
	CHECK(annot_color_parse("E01B24", &c) && c == 0xe01b24);
	CHECK(annot_color_parse("#f0a", &c) && c == 0xff00aa);
	CHECK(annot_color_parse("red", &c) && c == annot_palette[0]);
	CHECK(annot_color_parse("Black", &c) && c == annot_palette[ANNOT_PALETTE - 1]);

	CHECK(!annot_color_parse("", &c));
	CHECK(!annot_color_parse("#", &c));
	CHECK(!annot_color_parse("#12345", &c));
	CHECK(!annot_color_parse("#1234567", &c));
	CHECK(!annot_color_parse("#12345g", &c));
	CHECK(!annot_color_parse("crimson", &c));
	CHECK(!annot_color_parse(NULL, &c));
}

static void test_list(void) {
	struct annots list = {0};

	CHECK(!annots_undo(&list));

	struct annot *a = annots_add(&list, ANNOT_ARROW, 0xff0000, 4, 1, 10, 10);

	CHECK(a && a->n == 2 && list.n == 1);
	CHECK(annot_trivial(a));
	annot_extend(a, 50, 40, false);
	CHECK(!annot_trivial(a));
	CHECK(near(a->pt[1].x, 50) && near(a->pt[1].y, 40));

	/* Held to steps of 45 degrees, at the length it had. */
	annot_extend(a, 110, 13, true);
	CHECK(near(a->pt[1].y, 10) && near(a->pt[1].x, 10 + hypot(100, 3)));
	annot_extend(a, 50, 52, true);
	CHECK(near(a->pt[1].x - 10, a->pt[1].y - 10));

	a = annots_add(&list, ANNOT_PENCIL, 0xff0000, 4, 1, 0, 0);
	CHECK(a && a->n == 1 && !annot_trivial(a));

	for (int i = 1; i <= 100; i++) {
		annot_extend(a, i * 2, i, false);
	}

	CHECK(a->n == 101);

	/* A step too short to see adds nothing. */
	annot_extend(a, 200.2, 100.1, false);
	CHECK(a->n == 101);

	/* Constrained, the scribble becomes one line from where it began. */
	annot_extend(a, 30, 70, true);
	CHECK(a->n == 2 && near(a->pt[0].x, 0) && near(a->pt[1].y, 70));

	a = annots_add(&list, ANNOT_CENSOR, 0, 4, 1, 100, 100);
	CHECK(a && annot_trivial(a));
	annot_extend(a, 60, 130, true);
	CHECK(near(a->pt[1].x, 60) && near(a->pt[1].y, 140));
	CHECK(!annot_trivial(a));

	annots_move(&list, -5, 7);
	CHECK(near(list.a[0].pt[0].x, 5) && near(list.a[0].pt[0].y, 17));
	CHECK(near(list.a[2].pt[1].x, 55) && near(list.a[2].pt[1].y, 147));

	CHECK(annots_undo(&list) && list.n == 2);
	annots_clear(&list);
	CHECK(list.n == 0 && list.a == NULL);
}

static void test_pixelate(void) {
	/* A checkerboard of black and white, pixel by pixel: the finest detail
	 * there is. */
	enum { W = 20, H = 12 };
	uint32_t px[W * H], out[8 * 8];
	struct image shot = { W, H, px };

	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			px[y * W + x] = (x + y) % 2 ? 0xffffffffu : 0xff000000u;
		}
	}

	/* Blocks of four: each comes out one even grey, and stays opaque. */
	annot_pixelate(&shot, (struct rect){ 3, 2, 8, 8 }, 4, out);

	for (int i = 0; i < 64; i++) {
		CHECK(out[i] == 0xff808080u);
	}

	/* A block is the average of exactly what it covers. */
	px[2 * W + 3] = 0xffff0000u;
	annot_pixelate(&shot, (struct rect){ 3, 2, 2, 1 }, 2, out);
	CHECK(out[0] == out[1]);
	CHECK(out[0] == 0xff800000u);

	/* The blocks at the far edges are whatever is left over. */
	for (int i = 0; i < W * H; i++) {
		px[i] = 0xff000000u;
	}

	px[4 * W + 4] = 0xffffffffu;
	annot_pixelate(&shot, (struct rect){ 0, 0, 5, 5 }, 4, out);
	CHECK(out[0] == 0xff000000u);
	CHECK(out[4 * 5 + 4] == 0xffffffffu);
	CHECK(out[4 * 5 + 3] == 0xff000000u);

	CHECK(annot_block(40, 20, 1.0) == 14);
	CHECK(annot_block(40, 20, 2.0) == 28);
	CHECK(annot_block(900, 600, 1.0) == 60);
	CHECK(annot_block(10, 10, 0.1) == 4);
}

static void test_bake(void) {
	/* A crop of a white monitor, with a line and a mosaic drawn into it:
	 * what is baked lands where the crop puts it, and nowhere else. */
	enum { W = 64, H = 48 };
	uint32_t *full = malloc(W * H * 4), *crop = malloc(32 * 24 * 4);
	struct image shot = { W, H, full }, img = { 32, 24, crop };
	struct annots list = {0};

	for (int i = 0; i < W * H; i++) {
		full[i] = 0xffffffffu;
	}

	/* A dark patch that the mosaic is going to smear. */
	for (int y = 20; y < 24; y++) {
		for (int x = 36; x < 40; x++) {
			full[y * W + x] = 0xff000000u;
		}
	}

	for (int y = 0; y < 24; y++) {
		for (int x = 0; x < 32; x++) {
			crop[y * 32 + x] = full[(y + 10) * W + x + 20];
		}
	}

	struct annot *a = annots_add(&list, ANNOT_PENCIL, 0xe01b24, 4, 1, 22, 14);
	annot_extend(a, 30, 14, false);
	a = annots_add(&list, ANNOT_CENSOR, 0, 4, 1, 36, 20);
	annot_extend(a, 44, 28, false);

	CHECK(annots_bake(&img, &list, &shot, 20, 10));
	CHECK(crop[4 * 32 + 6] == 0xffe01b24u);
	CHECK(crop[20 * 32 + 6] == 0xffffffffu);

	/* 16 dark pixels out of the 64 under the mosaic: all of it one grey. */
	CHECK(crop[10 * 32 + 16] == crop[17 * 32 + 23]);
	CHECK(crop[10 * 32 + 16] == 0xffbfbfbfu);
	CHECK(crop[18 * 32 + 24] == 0xffffffffu);

	annots_clear(&list);
	free(full);
	free(crop);
}

static void test_text(void) {
	struct annots list = {0};
	struct annot *a = annots_add(&list, ANNOT_TEXT, 0x3584e4, 4, 1, 10, 20);

	CHECK(a && a->n == 1 && a->text && *a->text == '\0');
	CHECK(annot_trivial(a));

	/* Moving the pointer does nothing to words. */
	annot_extend(a, 90, 90, false);
	CHECK(a->n == 1 && near(a->pt[0].x, 10) && near(a->pt[0].y, 20));

	CHECK(annot_text_append(a, " "));
	CHECK(annot_trivial(a));
	CHECK(annot_text_append(a, "h\303\251"));
	CHECK(!annot_trivial(a));
	CHECK(strcmp(a->text, " h\303\251") == 0);

	/* A character of two bytes goes in one go. */
	CHECK(annot_text_backspace(a) && strcmp(a->text, " h") == 0);
	CHECK(annot_text_backspace(a) && annot_text_backspace(a));
	CHECK(!annot_text_backspace(a));
	CHECK(!annot_text_append(a, ""));

	/* Not for anything else. */
	struct annot *b = annots_add(&list, ANNOT_ARROW, 0, 4, 1, 0, 0);
	CHECK(b && !b->text && !annot_text_append(b, "x"));

	/* There is a limit to how much. */
	char block[1025];
	memset(block, 'x', 1024);
	block[1024] = '\0';
	a = &list.a[0];

	for (int i = 0; i < 4; i++) {
		CHECK(annot_text_append(a, block));
	}

	CHECK(!annot_text_append(a, "x"));

	/* The font is not forgotten with the words. */
	list.font = "serif";
	annots_clear(&list);
	CHECK(list.n == 0 && list.font && strcmp(list.font, "serif") == 0);
}

static void test_text_bake(void) {
	/* Black words, a line and a half, on white: they leave dark pixels, and
	 * the caret ends up past the last of them, on the second line. */
	enum { W = 200, H = 100 };
	uint32_t *px = malloc(W * H * 4);
	struct image shot = { W, H, px }, img = { W, H, malloc(W * H * 4) };
	struct annots list = {0};

	for (int i = 0; i < W * H; i++) {
		px[i] = img.px[i] = 0xffffffffu;
	}

	struct annot *a = annots_add(&list, ANNOT_TEXT, 0x000000, 4, 1, 10, 10);
	CHECK(a && annot_text_append(a, "HI\nHI"));
	CHECK(annots_bake(&img, &list, &shot, 0, 0));

	int dark = 0;

	for (int i = 0; i < W * H; i++) {
		dark += (img.px[i] & 0xff) < 0x40;
	}

	CHECK(dark > 50);
	CHECK(img.px[5 * W + 5] == 0xffffffffu);

	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
	cairo_t *cr = cairo_create(surface);
	double x, y, h;

	annot_text_caret(cr, a, NULL, &x, &y, &h);
	CHECK(x > 15 && h > 10 && near(y, 10 + h));
	cairo_destroy(cr);
	cairo_surface_destroy(surface);

	annots_clear(&list);
	free(px);
	free(img.px);
}

int main(void) {
	test_color_parse();
	test_list();
	test_text();
	test_text_bake();
	test_pixelate();
	test_bake();
	return check_result();
}
