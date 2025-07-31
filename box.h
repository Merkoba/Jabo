#ifndef _BOX_H
#define _BOX_H

#include <stdbool.h>
#include <stdint.h>

struct jbox {
	int32_t x, y;
	int32_t width, height;
};

bool parse_box(struct jbox *box, const char *str);
bool is_empty_box(struct jbox *box);
bool intersect_box(struct jbox *a, struct jbox *b);
bool box_intersect(const struct jbox *a, const struct jbox *b);

#endif