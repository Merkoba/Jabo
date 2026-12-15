/* SPDX-License-Identifier: GPL-3.0-or-later */

/* The whole test harness: CHECK() notes a failure and carries on, and
 * check_result() turns the count into an exit status. */

#ifndef JABO_CHECK_H
#define JABO_CHECK_H

#include <stdarg.h>
#include <stdio.h>

#include "jabo.h"

static int check_failures;
static int check_complaints;

/* The code under test reports its errors through this. The tests count
 * them, so that a failure that should have been announced can be checked. */
void complain(const char *fmt, ...) {
	(void)fmt;
	check_complaints++;
}

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: %s: check failed: %s\n", __FILE__, __LINE__, __func__, #cond); \
			check_failures++; \
		} \
	} while (0)

static inline int check_result(void) {
	if (check_failures) {
		fprintf(stderr, "%d check(s) failed\n", check_failures);
		return 1;
	}

	return 0;
}

#endif
