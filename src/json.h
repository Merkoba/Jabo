/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef JABO_JSON_H
#define JABO_JSON_H

#include <stdbool.h>

/* Just enough JSON to read what a window manager answers. */

enum json_type {
	JSON_NULL,
	JSON_BOOL,
	JSON_NUMBER,
	JSON_STRING,
	JSON_ARRAY,
	JSON_OBJECT,
};

struct json {
	enum json_type type;
	bool boolean;
	double number;
	char *string;        /* of a string, without its quotes */
	char *key;           /* of a member of an object */
	struct json *child;  /* the first of an array's or an object's values */
	struct json *next;   /* the one after this in the same array or object */
};

/* Reads one value, which has to be all there is in the text. Returns NULL
 * when it is not JSON, or is nested deeper than anything sensible. */
struct json *json_parse(const char *text);
void json_free(struct json *value);

/* The member of an object with this name, or NULL. Any value may be asked,
 * NULL included: what is not an object has no members. */
const struct json *json_get(const struct json *object, const char *key);

/* What a value is, or the fallback when it is something else or missing. */
double json_number(const struct json *value, double fallback);
bool json_bool(const struct json *value, bool fallback);
const char *json_string(const struct json *value);

#endif
