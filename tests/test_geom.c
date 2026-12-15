/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>

#include "check.h"
#include "geom.h"

static bool same(const struct rect *r, int x, int y, int w, int h) {
	return r && r->x == x && r->y == y && r->w == w && r->h == h;
}

static void test_rect_parse(void) {
	struct rect r;

	CHECK(rect_parse("10,20,300x400", &r) && same(&r, 10, 20, 300, 400));
	CHECK(rect_parse("10,20 300x400", &r) && same(&r, 10, 20, 300, 400));
	CHECK(rect_parse("0,0,1x1", &r) && same(&r, 0, 0, 1, 1));

	/* A rectangle may start off the monitor; cropping deals with that. */
	CHECK(rect_parse("-5,-6,10x10", &r) && same(&r, -5, -6, 10, 10));

	CHECK(!rect_parse("", &r));
	CHECK(!rect_parse("10,20", &r));
	CHECK(!rect_parse("10,20,300", &r));
	CHECK(!rect_parse("10,20,300x", &r));
	CHECK(!rect_parse("10,20,300x400x5", &r));
	CHECK(!rect_parse("10,20,300x400 ", &r));
	CHECK(!rect_parse("10,20,0x400", &r));
	CHECK(!rect_parse("10,20,300x-4", &r));
	CHECK(!rect_parse("a,b,cxd", &r));
}

static void test_size_and_aspect(void) {
	int a = 0, b = 0;

	CHECK(size_parse("1280x720", &a, &b) && a == 1280 && b == 720);
	CHECK(size_parse("1x1", &a, &b) && a == 1 && b == 1);
	CHECK(!size_parse("1280", &a, &b));
	CHECK(!size_parse("1280x", &a, &b));
	CHECK(!size_parse("0x720", &a, &b));
	CHECK(!size_parse("1280x720 ", &a, &b));
	CHECK(!size_parse("1280:720", &a, &b));

	CHECK(aspect_parse("16:9", &a, &b) && a == 16 && b == 9);
	CHECK(aspect_parse("4x3", &a, &b) && a == 4 && b == 3);
	CHECK(aspect_parse("1/1", &a, &b) && a == 1 && b == 1);
	CHECK(!aspect_parse("16", &a, &b));
	CHECK(!aspect_parse("16:", &a, &b));
	CHECK(!aspect_parse("0:9", &a, &b));
	CHECK(!aspect_parse("16:-9", &a, &b));
	CHECK(!aspect_parse("16:9:1", &a, &b));
	CHECK(!aspect_parse("1.5:1", &a, &b));
}

static void test_rect_drag(void) {
	struct rect r;

	/* No ratio: the two points, whichever way round, both inclusive. */
	r = rect_drag(10, 20, 109, 69, true, true, 0, 0, 1920, 1080);
	CHECK(same(&r, 10, 20, 100, 50));
	r = rect_drag(109, 69, 10, 20, true, true, 0, 0, 1920, 1080);
	CHECK(same(&r, 10, 20, 100, 50));
	r = rect_drag(5, 5, 5, 5, true, true, 0, 0, 1920, 1080);
	CHECK(same(&r, 5, 5, 1, 1));

	/* A corner with a ratio: the axis pulled further decides. */
	r = rect_drag(100, 100, 259, 120, true, true, 16, 9, 1920, 1080);
	CHECK(same(&r, 100, 100, 160, 90));
	r = rect_drag(100, 100, 120, 189, true, true, 16, 9, 1920, 1080);
	CHECK(same(&r, 100, 100, 160, 90));

	/* Pulled up and to the left, it grows away from the anchor. */
	r = rect_drag(500, 500, 341, 490, true, true, 16, 9, 1920, 1080);
	CHECK(same(&r, 341, 411, 160, 90));

	/* A square. */
	r = rect_drag(0, 0, 49, 9, true, true, 1, 1, 1920, 1080);
	CHECK(same(&r, 0, 0, 50, 50));

	/* It stops where the monitor does, still in shape. */
	r = rect_drag(1000, 1000, 1900, 1010, true, true, 1, 1, 1920, 1080);
	CHECK(same(&r, 1000, 1000, 80, 80));
	r = rect_drag(1900, 100, 1919, 900, true, true, 1, 1, 1920, 1080);
	CHECK(same(&r, 1900, 100, 20, 20));
	r = rect_drag(10, 10, 0, 500, true, true, 1, 1, 1920, 1080);
	CHECK(same(&r, 0, 10, 11, 11));

	/* An edge: 160 wide from x = 100, and the height follows around the
	 * middle of the 100 rows it had. */
	r = rect_drag(100, 200, 259, 299, true, false, 16, 9, 1920, 1080);
	CHECK(same(&r, 100, 205, 160, 90));
	r = rect_drag(100, 200, 299, 289, false, true, 16, 9, 1920, 1080);
	CHECK(same(&r, 120, 200, 160, 90));

	/* The left edge pulled left: the right one stays. */
	r = rect_drag(259, 200, 100, 299, true, false, 16, 9, 1920, 1080);
	CHECK(same(&r, 100, 205, 160, 90));

	/* The axis that follows an edge is pushed back onto the monitor, and
	 * the edge stops when that axis is full. */
	r = rect_drag(0, 0, 399, 9, true, false, 1, 1, 1920, 1080);
	CHECK(same(&r, 0, 0, 400, 400));
	r = rect_drag(0, 500, 1919, 509, true, false, 1, 1, 1920, 1080);
	CHECK(same(&r, 0, 0, 1080, 1080));

	/* A ratio does nothing to a rectangle that is not being pulled. */
	r = rect_drag(10, 20, 109, 69, false, false, 1, 1, 1920, 1080);
	CHECK(same(&r, 10, 20, 100, 50));

	/* Never less than a pixel. */
	r = rect_drag(10, 10, 10, 10, true, true, 1, 100, 1920, 1080);
	CHECK(r.w == 1 && r.h == 100);
}

/* Two monitors side by side, the second at 1.5x; windows topmost first. */
static const char report[] =
	"S\t0\t0\t1920\t1080\tDP-1\n"
	"S\t1920\t0\t1280\t720\tHDMI-A-1\n"
	"W\t100\t50\t400\t300\n"       /* a small one on top, on DP-1 */
	"W\t0\t0\t1920\t1036\n"        /* a maximised one under it */
	"W\t1800\t200\t400\t200\n"     /* one that straddles both monitors */
	"W\t2000.5\t100.25\t100\t100\n" /* fractional, on the second */
	"W\t5000\t5000\t10\t10\n"      /* nowhere */
	"garbage\n"
	"W\tnot\ta\twindow\n";

static void test_snap_build(void) {
	struct snap s;

	CHECK(snap_build(report, "DP-1", 1920, 1080, &s));
	CHECK(s.n == 3);
	CHECK(same(&s.r[0], 100, 50, 400, 300));
	CHECK(same(&s.r[1], 0, 0, 1920, 1036));
	CHECK(same(&s.r[2], 1800, 200, 120, 200)); /* cut at the monitor's edge */
	snap_free(&s);
	CHECK(s.n == 0 && s.r == NULL);

	/* 1280x720 logical shown on 1920x1080 pixels: everything times 1.5,
	 * and measured from the monitor's own corner. */
	CHECK(snap_build(report, "HDMI-A-1", 1920, 1080, &s));
	CHECK(s.n == 2);
	CHECK(same(&s.r[0], 0, 300, 420, 300));
	CHECK(same(&s.r[1], 121, 150, 150, 150));
	snap_free(&s);

	CHECK(!snap_build(report, "DP-9", 1920, 1080, &s));
	CHECK(s.n == 0 && s.r == NULL);

	CHECK(!snap_build("", "DP-1", 1920, 1080, &s));
	CHECK(!snap_build("S\t0\t0\t0\t0\tDP-1\n", "DP-1", 1920, 1080, &s));

	/* No trailing newline, and a monitor with no windows on it. */
	CHECK(snap_build("S\t0\t0\t800\t600\tDP-1", "DP-1", 800, 600, &s));
	CHECK(s.n == 0);
	snap_free(&s);
}

static void test_snap_at(void) {
	struct snap s;

	CHECK(snap_build(report, "DP-1", 1920, 1080, &s));

	/* The topmost window wins where two overlap. */
	CHECK(same(snap_at(&s, 100, 50), 100, 50, 400, 300));
	CHECK(same(snap_at(&s, 499, 349), 100, 50, 400, 300));

	/* The far edges are outside. */
	CHECK(same(snap_at(&s, 500, 350), 0, 0, 1920, 1036));
	CHECK(same(snap_at(&s, 99, 50), 0, 0, 1920, 1036));
	CHECK(same(snap_at(&s, 1850, 300), 0, 0, 1920, 1036));

	/* Below the maximised window there is only the desktop. */
	CHECK(snap_at(&s, 10, 1050) == NULL);
	CHECK(snap_at(&s, -1, -1) == NULL);
	snap_free(&s);

	struct snap none = {0};
	CHECK(snap_at(&none, 0, 0) == NULL);
}

int main(void) {
	test_rect_parse();
	test_size_and_aspect();
	test_rect_drag();
	test_snap_build();
	test_snap_at();
	return check_result();
}
