/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * basename, dirname - the last part of a path, or what is before it
 *   basename path [suffix]
 *   dirname path
 *
 * One program, built twice (BASENAME.TTP and DIRNAME.TTP).
 */
#define CMD_STACK 8192L
#include "common.h"

#define slash(c) ((c) == '/' || (c) == '\\')

int main(int argc, char **argv)
{
	int dir = !strncasecmp(base_name(argv[0]), "dir", 3);
	char *s, *e, *p;
	size_t n;

	if (argc < 2 || argc > (dir ? 2 : 3)) {
		fprintf(stderr, dir ? "usage: dirname path\n" : "usage: basename path [suffix]\n");
		return 2;
	}
	s = argv[1];
	for (e = s + strlen(s); e > s + 1 && slash(e[-1]); ) *--e = 0;
	for (p = e; p > s && !slash(p[-1]); ) p--;
	if (dir) {
		if (p == s) { puts("."); return 0; }
		while (p > s + 1 && slash(p[-1])) p--;
		if (p[-1] == ':') p++;          /* C:\ stays */
		*p = 0;
		puts(s);
		return 0;
	}
	if (slash(*p) && p[1]) p++;
	if (argc == 3 && (n = strlen(argv[2])) < strlen(p) && !strcasecmp(p + strlen(p) - n, argv[2])) p[strlen(p) - n] = 0;
	puts(p);
	return 0;
}
