/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * misc.c - the rest (see cmini.h).
 */
#include "real.h"

int strverscmp(const char *a, const char *b)
{
	while (*a && *a == *b && !isdigit((unsigned char)*a)) a++, b++;
	if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
		unsigned long x = strtoul(a, 0, 10), y = strtoul(b, 0, 10);
		if (x != y) return x < y ? -1 : 1;
		while (isdigit((unsigned char)*a)) a++;
		while (isdigit((unsigned char)*b)) b++;
		return strverscmp(a, b);
	}
	return (unsigned char)*a - (unsigned char)*b;
}
