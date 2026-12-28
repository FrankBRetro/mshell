/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * seq - print numbers in a row
 *   seq [-s text] [-w] [first [step]] last
 */
#define CMD_STACK 16384L
#include "common.h"

int main(int argc, char **argv)
{
	const char *sep = "\n";
	long v[3], first = 1, step = 1, last;
	int i, n = 0, wide = 0, any = 0;
	char a[16], b[16];

	for (i = 1; i < argc; i++) {
		char *e;
		if (!strcmp(argv[i], "-w")) { wide = 1; continue; }
		if (!strcmp(argv[i], "-s") && i + 1 < argc) { sep = argv[++i]; continue; }
		if (n == 3) goto usage;
		v[n++] = strtol(argv[i], &e, 10);
		if (*e || e == argv[i]) goto usage;
	}
	if (!n) goto usage;
	last = v[n - 1];
	if (n > 1) first = v[0];
	if (n > 2) step = v[1];
	if (!step) goto usage;
	if (wide) {
		sprintf(a, "%ld", first); sprintf(b, "%ld", last);
		wide = (int)(strlen(a) > strlen(b) ? strlen(a) : strlen(b));
	}
	for (; step > 0 ? first <= last : first >= last; first += step) {
		if (any) fputs(sep, stdout);
		printf("%0*ld", wide, first);
		any = 1;
	}
	if (any) putchar('\n');
	return 0;
usage:
	fprintf(stderr, "usage: seq [-s text] [-w] [first [step]] last\n");
	return 2;
}
