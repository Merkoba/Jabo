/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>

#include "check.h"
#include "conf.h"

/* Splits a copy of `text` and compares what comes out. A NULL `value` means
 * the name stood alone. */
static bool splits(const char *text, const char *name, const char *value) {
	char line[128], *n = NULL, *v = NULL;

	strcpy(line, text);

	if (conf_split(line, &n, &v) != CONF_SETTING || strcmp(n, name) != 0) {
		return false;
	}

	return value ? v && strcmp(v, value) == 0 : v == NULL;
}

static enum conf_line kind(const char *text) {
	char line[128], *n = NULL, *v = NULL;

	strcpy(line, text);
	return conf_split(line, &n, &v);
}

static void test_split(void) {
	CHECK(splits("format = webp", "format", "webp"));
	CHECK(splits("format=webp\n", "format", "webp"));
	CHECK(splits("  quality\t=  80  \r\n", "quality", "80"));
	CHECK(splits("hints", "hints", NULL));
	CHECK(splits("  hints  \n", "hints", NULL));

	/* The way it is written on the command line works too. */
	CHECK(splits("--no-snap", "no-snap", NULL));
	CHECK(splits("--format = jpg", "format", "jpg"));

	/* A value keeps what is inside it, and loses the quotes around it. */
	CHECK(splits("name = shot %F %T", "name", "shot %F %T"));
	CHECK(splits("name = \"shot %F\"", "name", "shot %F"));
	CHECK(splits("font = 'Noto Sans'", "font", "Noto Sans"));
	CHECK(splits("name = a=b", "name", "a=b"));
	CHECK(splits("name = # not a comment", "name", "# not a comment"));
	CHECK(splits("name =", "name", ""));
	CHECK(splits("name = \"", "name", "\""));

	CHECK(kind("") == CONF_EMPTY);
	CHECK(kind("   \n") == CONF_EMPTY);
	CHECK(kind("# a comment") == CONF_EMPTY);
	CHECK(kind("   # another = one") == CONF_EMPTY);

	CHECK(kind("= webp") == CONF_BROKEN);
	CHECK(kind("two words") == CONF_BROKEN);
	CHECK(kind("two words = 1") == CONF_BROKEN);
	CHECK(kind("--") == CONF_BROKEN);
}

static void test_bool(void) {
	bool b = false;

	CHECK(conf_bool(NULL, &b) && b);
	CHECK(conf_bool("yes", &b) && b);
	CHECK(conf_bool("True", &b) && b);
	CHECK(conf_bool("on", &b) && b);
	CHECK(conf_bool("1", &b) && b);
	CHECK(conf_bool("no", &b) && !b);
	CHECK(conf_bool("FALSE", &b) && !b);
	CHECK(conf_bool("off", &b) && !b);
	CHECK(conf_bool("0", &b) && !b);
	CHECK(!conf_bool("", &b));
	CHECK(!conf_bool("maybe", &b));
}

int main(void) {
	test_split();
	test_bool();
	return check_result();
}
