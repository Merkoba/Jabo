/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>

#include "json.h"

#define MAX_DEPTH 32

struct parser {
	const char *at;
	int depth;
};

static struct json *parse_value(struct parser *p);

static void skip_space(struct parser *p) {
	while (*p->at == ' ' || *p->at == '\t' || *p->at == '\n' || *p->at == '\r') {
		p->at++;
	}
}

static bool hex4(const char *s, unsigned *out) {
	unsigned v = 0;

	for (int i = 0; i < 4; i++) {
		char c = s[i];

		if (c >= '0' && c <= '9') {
			v = v * 16 + (unsigned)(c - '0');
		}
		else if (c >= 'a' && c <= 'f') {
			v = v * 16 + (unsigned)(c - 'a' + 10);
		}
		else if (c >= 'A' && c <= 'F') {
			v = v * 16 + (unsigned)(c - 'A' + 10);
		}
		else {
			return false;
		}
	}

	*out = v;
	return true;
}

static char *put_utf8(char *out, unsigned cp) {
	if (cp < 0x80) {
		*out++ = (char)cp;
	}
	else if (cp < 0x800) {
		*out++ = (char)(0xc0 | (cp >> 6));
		*out++ = (char)(0x80 | (cp & 0x3f));
	}
	else if (cp < 0x10000) {
		*out++ = (char)(0xe0 | (cp >> 12));
		*out++ = (char)(0x80 | ((cp >> 6) & 0x3f));
		*out++ = (char)(0x80 | (cp & 0x3f));
	}
	else {
		*out++ = (char)(0xf0 | (cp >> 18));
		*out++ = (char)(0x80 | ((cp >> 12) & 0x3f));
		*out++ = (char)(0x80 | ((cp >> 6) & 0x3f));
		*out++ = (char)(0x80 | (cp & 0x3f));
	}

	return out;
}

/* A string, from its opening quote on. Unescaping never makes it longer,
 * so as much as there is between the quotes is room enough. */
static char *parse_string(struct parser *p) {
	if (*p->at != '"') {
		return NULL;
	}

	const char *s = p->at + 1;
	size_t room = 0;

	while (s[room] && s[room] != '"') {
		room += s[room] == '\\' && s[room + 1] ? 2 : 1;
	}

	char *text = malloc(room + 1);
	char *out = text;

	if (!text) {
		return NULL;
	}

	for (;;) {
		unsigned char c = (unsigned char)*s++;

		if (c == '"') {
			break;
		}

		if (c < 0x20) {
			goto bad;
		}

		if (c != '\\') {
			*out++ = (char)c;
			continue;
		}

		c = (unsigned char)*s++;

		switch (c) {
		case '"':
		case '\\':
		case '/':
			*out++ = (char)c;
			break;
		case 'b':
			*out++ = '\b';
			break;
		case 'f':
			*out++ = '\f';
			break;
		case 'n':
			*out++ = '\n';
			break;
		case 'r':
			*out++ = '\r';
			break;
		case 't':
			*out++ = '\t';
			break;
		case 'u': {
			unsigned cp, low;

			if (!hex4(s, &cp)) {
				goto bad;
			}

			s += 4;

			/* Two halves of one character beyond the first 65536. */
			if (cp >= 0xd800 && cp < 0xdc00 && s[0] == '\\' && s[1] == 'u' &&
					hex4(s + 2, &low) && low >= 0xdc00 && low < 0xe000) {
				cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
				s += 6;
			}

			/* A half on its own, or a zero that would end the string. */
			if ((cp >= 0xd800 && cp < 0xe000) || cp == 0) {
				cp = 0xfffd;
			}

			out = put_utf8(out, cp);
			break;
		}
		default:
			goto bad;
		}
	}

	*out = '\0';
	p->at = s;
	return text;

bad:
	free(text);
	return NULL;
}

static bool parse_members(struct parser *p, struct json *parent, bool object) {
	char close = object ? '}' : ']';
	struct json **tail = &parent->child;

	p->at++;
	skip_space(p);

	if (*p->at == close) {
		p->at++;
		return true;
	}

	for (;;) {
		char *key = NULL;

		skip_space(p);

		if (object) {
			key = parse_string(p);

			if (!key) {
				return false;
			}

			skip_space(p);

			if (*p->at != ':') {
				free(key);
				return false;
			}

			p->at++;
		}

		struct json *value = parse_value(p);

		if (!value) {
			free(key);
			return false;
		}

		value->key = key;
		*tail = value;
		tail = &value->next;
		skip_space(p);

		if (*p->at == ',') {
			p->at++;
			continue;
		}

		if (*p->at == close) {
			p->at++;
			return true;
		}

		return false;
	}
}

static bool literal(struct parser *p, const char *word) {
	size_t len = strlen(word);

	if (strncmp(p->at, word, len) != 0) {
		return false;
	}

	p->at += len;
	return true;
}

static struct json *parse_value(struct parser *p) {
	struct json *value = calloc(1, sizeof(*value));
	bool ok = false;

	if (!value) {
		return NULL;
	}

	skip_space(p);

	if (*p->at == '{' || *p->at == '[') {
		value->type = *p->at == '{' ? JSON_OBJECT : JSON_ARRAY;

		if (p->depth < MAX_DEPTH) {
			p->depth++;
			ok = parse_members(p, value, value->type == JSON_OBJECT);
			p->depth--;
		}
	}
	else if (*p->at == '"') {
		value->type = JSON_STRING;
		value->string = parse_string(p);
		ok = value->string != NULL;
	}
	else if (literal(p, "true") || literal(p, "false")) {
		value->type = JSON_BOOL;
		value->boolean = p->at[-2] == 'u';
		ok = true;
	}
	else if (literal(p, "null")) {
		ok = true;
	}
	else if (*p->at == '-' || (*p->at >= '0' && *p->at <= '9')) {
		/* strtod reads more than JSON writes ("-inf", "0x10"): it only
		 * gets what is made of a number's characters, and has to use all
		 * of it. */
		size_t len = strspn(p->at, "-+.0123456789eE");
		char buf[64], *end = NULL;

		if (len < sizeof(buf)) {
			memcpy(buf, p->at, len);
			buf[len] = '\0';
			value->type = JSON_NUMBER;
			value->number = strtod(buf, &end);
			ok = end == buf + len;
			p->at += len;
		}
	}

	if (!ok) {
		json_free(value);
		return NULL;
	}

	return value;
}

struct json *json_parse(const char *text) {
	struct parser p = { .at = text };
	struct json *value = parse_value(&p);

	if (value) {
		skip_space(&p);

		if (*p.at) {
			json_free(value);
			return NULL;
		}
	}

	return value;
}

void json_free(struct json *value) {
	while (value) {
		struct json *next = value->next;

		json_free(value->child);
		free(value->string);
		free(value->key);
		free(value);
		value = next;
	}
}

const struct json *json_get(const struct json *object, const char *key) {
	if (!object || object->type != JSON_OBJECT) {
		return NULL;
	}

	for (const struct json *v = object->child; v; v = v->next) {
		if (v->key && strcmp(v->key, key) == 0) {
			return v;
		}
	}

	return NULL;
}

double json_number(const struct json *value, double fallback) {
	return value && value->type == JSON_NUMBER ? value->number : fallback;
}

bool json_bool(const struct json *value, bool fallback) {
	return value && value->type == JSON_BOOL ? value->boolean : fallback;
}

const char *json_string(const struct json *value) {
	return value && value->type == JSON_STRING ? value->string : NULL;
}
