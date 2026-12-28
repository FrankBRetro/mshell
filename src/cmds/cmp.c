/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cmp - compare two files byte by byte
 *   cmp [-l | -s] file1 file2
 */
#define CMD_STACK 24576L
#include "common.h"
#include <fcntl.h>

int main(int argc, char **argv)
{
	static unsigned char a[4096], b[4096];
	int i, f[2], list = 0, silent = 0, k, differ = 0;
	long at = 0, line = 1, na, nb, j, n;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "-l")) list = 1;
		else if (!strcmp(argv[i], "-s")) silent = 1;
		else { i = argc; break; }
	}
	if (argc - i != 2) { fprintf(stderr, "usage: cmp [-l | -s] file1 file2\n"); return 2; }
	for (k = 0; k < 2; k++) {
		f[k] = strcmp(argv[i + k], "-") ? open(argv[i + k], O_RDONLY) : 0;
		if (f[k] < 0) { if (!silent) fprintf(stderr, "cmp: %s: %s\n", argv[i + k], strerror(errno)); return 2; }
	}
	for (;;) {
		for (na = 0; na < (long)sizeof a && (n = read(f[0], a + na, sizeof a - na)) > 0; na += n) ;
		for (nb = 0; nb < (long)sizeof b && (n = read(f[1], b + nb, sizeof b - nb)) > 0; nb += n) ;
		n = na < nb ? na : nb;
		for (j = 0; j < n; j++) {
			if (a[j] != b[j]) {
				if (silent) return 1;
				if (!list) { printf("%s %s differ: byte %ld, line %ld\n", argv[i], argv[i + 1], at + j + 1, line); return 1; }
				printf("%ld %02x %02x\n", at + j + 1, a[j], b[j]);
				differ = 1;
			}
			if (a[j] == '\n') line++;
		}
		at += n;
		if (na != nb) {
			fflush(stdout);
			if (!silent) fprintf(stderr, "cmp: EOF on %s after byte %ld\n", argv[na < nb ? i : i + 1], at);
			return 1;
		}
		if (na < (long)sizeof a) return differ;
	}
}
