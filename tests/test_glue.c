/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "glue.h"
#include "json.h"

static void test_json_values(void) {
	struct json *v = json_parse(" {\"a\": 1.5, \"b\": [true, false, null], \"c\": {\"d\": \"e\"}, \"n\": -3} ");

	CHECK(v && v->type == JSON_OBJECT);
	CHECK(json_number(json_get(v, "a"), 0) == 1.5);
	CHECK(json_number(json_get(v, "n"), 0) == -3);
	json_free(v);

	v = json_parse("[1e3, -0.25, 12E-1]");
	CHECK(v && v->child && v->child->number == 1000 && v->child->next->number == -0.25);
	CHECK(v && v->child->next->next->number == 1.2);
	json_free(v);

	v = json_parse(" {\"a\": 1.5, \"b\": [true, false, null], \"c\": {\"d\": \"e\"}, \"n\": -3} ");
	CHECK(json_number(json_get(v, "missing"), 7) == 7);
	CHECK(json_number(json_get(v, "c"), 7) == 7);

	const struct json *b = json_get(v, "b");

	CHECK(b && b->type == JSON_ARRAY && b->child && b->child->next && b->child->next->next);
	CHECK(b && json_bool(b->child, false));
	CHECK(b && !json_bool(b->child->next, true));
	CHECK(b && b->child->next->next->type == JSON_NULL && !b->child->next->next->next);
	CHECK(json_bool(json_get(v, "a"), true));

	const char *e = json_string(json_get(json_get(v, "c"), "d"));

	CHECK(e && strcmp(e, "e") == 0);
	CHECK(json_string(json_get(v, "a")) == NULL);
	CHECK(json_get(json_get(v, "a"), "x") == NULL);
	CHECK(json_get(NULL, "x") == NULL);
	json_free(v);
	json_free(NULL);

	v = json_parse("[]");
	CHECK(v && v->type == JSON_ARRAY && !v->child);
	json_free(v);

	v = json_parse("{}");
	CHECK(v && v->type == JSON_OBJECT && !v->child);
	json_free(v);
}

static void test_json_strings(void) {
	struct json *v = json_parse("\"a\\\"b\\\\c\\/d\\n\\t\\u00e9\\u20ac\\ud83d\\ude00\\u0000\"");
	const char *s = json_string(v);

	CHECK(s && strcmp(s, "a\"b\\c/d\n\t\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\xef\xbf\xbd") == 0);
	json_free(v);

	/* What is already UTF-8 is left alone. */
	v = json_parse("\"caf\xc3\xa9\"");
	s = json_string(v);
	CHECK(s && strcmp(s, "caf\xc3\xa9") == 0);
	json_free(v);
}

static void test_json_rejects(void) {
	static const char *const bad[] = {
		"", " ", "{", "[1,", "[1 2]", "{\"a\"}", "{\"a\":}", "{a:1}", "\"open",
		"\"bad \\x escape\"", "\"\\u12\"", "tru", "nul", "1 2", "{} x", "[1,]",
		"{\"a\":1,}", "\"line\nbreak\"", "-inf", "-", "0x10", "1e", "--1", "1.2.3",
		"\"ends in a backslash\\",
	};

	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		struct json *v = json_parse(bad[i]);

		CHECK(v == NULL);
		json_free(v);
	}

	/* Nested deeper than anyone means it. */
	char deep[200];

	memset(deep, '[', 100);
	memset(deep + 100, ']', 99);
	deep[199] = '\0';
	CHECK(json_parse(deep) == NULL);
}

/* What gluewm sends: two monitors side by side, and three windows. */
static const char reply[] =
	"{\"type\":\"layout\",\"outputs\":["
	"{\"id\":1,\"name\":\"DP-1\",\"x\":0,\"y\":0,\"width\":1920,\"height\":1080,\"workspace\":0,\"active\":false},"
	"{\"id\":2,\"name\":\"HDMI-A-1\",\"x\":1920,\"y\":0,\"width\":1280,\"height\":720,\"workspace\":2,\"active\":true},"
	"{\"id\":3,\"name\":null,\"x\":0,\"y\":0,\"width\":10,\"height\":10,\"workspace\":0,\"active\":false}"
	"],\"windows\":["
	"{\"id\":7,\"output\":1,\"focused\":false,"
	"\"frame\":{\"x\":98,\"y\":20,\"width\":404,\"height\":332},"
	"\"content\":{\"x\":100,\"y\":50,\"width\":400,\"height\":300}},"
	"{\"id\":9,\"output\":2,\"focused\":true,"
	"\"frame\":{\"x\":2000,\"y\":100,\"width\":300,\"height\":200},"
	"\"content\":{\"x\":2002,\"y\":130,\"width\":296,\"height\":168}},"
	"{\"id\":4,\"output\":1,\"focused\":false,"
	"\"frame\":{\"x\":0,\"y\":0,\"width\":0,\"height\":0},"
	"\"content\":{\"x\":0,\"y\":0,\"width\":0,\"height\":0}}"
	"]}";

static void test_layout(void) {
	struct glue_layout l;

	CHECK(glue_parse_layout(reply, &l));

	CHECK(l.report && strcmp(l.report,
		"S\t0\t0\t1920\t1080\tDP-1\n"
		"S\t1920\t0\t1280\t720\tHDMI-A-1\n"
		"W\t98\t20\t404\t332\n"
		"W\t2000\t100\t300\t200\n") == 0);

	CHECK(l.active_output && strcmp(l.active_output, "HDMI-A-1") == 0);
	CHECK(l.have_window);
	CHECK(l.frame.x == 2000 && l.frame.y == 100 && l.frame.w == 300 && l.frame.h == 200);
	CHECK(l.content.x == 2002 && l.content.y == 130 && l.content.w == 296 && l.content.h == 168);
	glue_layout_finish(&l);
	CHECK(!l.report && !l.active_output && !l.have_window);
}

static void test_layout_odd(void) {
	struct glue_layout l;

	/* Nothing has the focus, and nothing is active. */
	CHECK(glue_parse_layout("{\"type\":\"layout\",\"outputs\":[{\"name\":\"X-1\",\"x\":0,\"y\":0,"
		"\"width\":800,\"height\":600}],\"windows\":[{\"frame\":{\"x\":1,\"y\":2,\"width\":3,\"height\":4}}]}", &l));

	CHECK(l.report && strcmp(l.report, "S\t0\t0\t800\t600\tX-1\nW\t1\t2\t3\t4\n") == 0);
	CHECK(!l.active_output && !l.have_window);
	glue_layout_finish(&l);

	/* A focused window that does not say what its content is. */
	CHECK(glue_parse_layout("{\"type\":\"layout\",\"outputs\":[],\"windows\":[{\"focused\":true,"
		"\"frame\":{\"x\":1,\"y\":2,\"width\":3,\"height\":4}}]}", &l));

	CHECK(l.have_window && l.content.x == 1 && l.content.w == 3 && l.content.h == 4);
	glue_layout_finish(&l);

	/* Numbers nobody could mean are not taken at their word. */
	CHECK(glue_parse_layout("{\"type\":\"layout\",\"outputs\":[],\"windows\":[{\"focused\":true,"
		"\"frame\":{\"x\":1e300,\"y\":-1e300,\"width\":3,\"height\":4}},"
		"{\"frame\":{\"x\":0,\"y\":0,\"width\":1e300,\"height\":4}}]}", &l));

	CHECK(l.report && strcmp(l.report, "W\t0\t0\t3\t4\n") == 0);
	glue_layout_finish(&l);

	/* No windows at all is an answer too. */
	CHECK(glue_parse_layout("{\"type\":\"layout\",\"outputs\":[]}", &l));
	CHECK(l.report && !*l.report);
	glue_layout_finish(&l);

	/* A gluewm from before the question existed, and things that are not
	 * an answer. */
	CHECK(!glue_parse_layout("{\"type\":\"error\",\"message\":\"bad request: unknown variant\"}", &l));
	CHECK(!l.report);
	CHECK(!glue_parse_layout("{\"type\":\"state\",\"outputs\":[],\"windows\":[]}", &l));
	CHECK(!glue_parse_layout("{\"type\":\"layout\"}", &l));
	CHECK(!glue_parse_layout("{\"type\":\"layout\",\"outputs\":{}}", &l));
	CHECK(!glue_parse_layout("", &l));
	CHECK(!glue_parse_layout("not json", &l));
	CHECK(!glue_parse_layout("[]", &l));
}

int main(void) {
	test_json_values();
	test_json_strings();
	test_json_rejects();
	test_layout();
	test_layout_odd();
	return check_result();
}
