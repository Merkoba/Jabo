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
	test_snap_build();
	test_snap_at();
	return check_result();
}
