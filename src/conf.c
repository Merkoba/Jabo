/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include <strings.h>

#include "conf.h"

static bool is_blank(char c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Cuts the blanks off both ends, in place. */
static char *trim(char *text) {
	while (is_blank(*text)) {
		text++;
	}

	char *end = text + strlen(text);

	while (end > text && is_blank(end[-1])) {
		end--;
	}

	*end = '\0';
	return text;
}

enum conf_line conf_split(char *line, char **name, char **value) {
	char *key = trim(line);

	if (!*key || *key == '#') {
		return CONF_EMPTY;
	}

	char *equals = strchr(key, '=');
	char *val = NULL;

	if (equals) {
		*equals = '\0';
		val = trim(equals + 1);
		key = trim(key);

		size_t len = strlen(val);

		if (len >= 2 && (val[0] == '"' || val[0] == '\'') && val[len - 1] == val[0]) {
			val[len - 1] = '\0';
			val++;
		}
	}

	if (strncmp(key, "--", 2) == 0) {
		key += 2;
	}

	if (!*key || strpbrk(key, " \t")) {
		return CONF_BROKEN;
	}

	*name = key;
	*value = val;
	return CONF_SETTING;
}

bool conf_bool(const char *value, bool *out) {
	static const char *const yes[] = { "yes", "true", "on", "1" };
	static const char *const no[] = { "no", "false", "off", "0" };

	if (!value) {
		*out = true;
		return true;
	}

	for (int i = 0; i < 4; i++) {
		if (strcasecmp(value, yes[i]) == 0 || strcasecmp(value, no[i]) == 0) {
			*out = strcasecmp(value, yes[i]) == 0;
			return true;
		}
	}

	return false;
}
