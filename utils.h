#ifndef UTILS_H
#define UTILS_H

#include <pixman.h>
#include "buffer.h"
#include "write_png.h"
#include "write_jpg.h"
#include "structs.h"

void save_file(struct joutput *output);
void save_frozen_file(struct joutput *output);

#endif // UTILS_H