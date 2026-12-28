/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * head - the first part of files
 *   head [-n N | -N] [-c N] [-q | -v] [file...]
 */
#define CMD_STACK 16384L
#include "common.h"
#include <fcntl.h>

static long count = 10;
static int bytes;

static void head(int fd)
{
	char buf[4096];
	long n, i, left = count;

	while (left > 0 && (n = read(fd, buf, sizeof buf)) > 0) {
		if (bytes) { i = n < left ? n : left; left -= i; }
		else for (i = 0; i < n && left > 0; i++) if (buf[i] == '\n') left--;
		fwrite(buf, 1, i, stdout);
	}
}

static int usage(void)
{
	fprintf(stderr, "usage: head [-n N | -N] [-c N] [-q | -v] [file...]\n");
	return 2;
}

int main(int argc, char **argv)
{
	int i, fd, names = -1, err = 0, first = 1;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *a = argv[i] + 1;
		if (!strcmp(a, "-")) { i++; break; }
		if (!strcmp(a, "q")) names = 0;
		else if (!strcmp(a, "v")) names = 1;
		else {
			if (*a == 'n' || *a == 'c') {
				bytes = *a++ == 'c';
				if (!*a && !(a = argv[++i])) return usage();
			}
			if (*a < '0' || *a > '9') return usage();
			count = atol(a);
		}
	}
	if (names < 0) names = argc - i > 1;
	if (i >= argc) { head(0); return 0; }
	for (; i < argc; i++) {
		fd = strcmp(argv[i], "-") ? open(argv[i], O_RDONLY) : 0;
		if (fd < 0) { fflush(stdout); fprintf(stderr, "head: %s: %s\n", argv[i], strerror(errno)); err = 1; continue; }
		if (names) printf("%s==> %s <==\n", first ? "" : "\n", argv[i]);
		first = 0;
		head(fd);
		if (fd) close(fd);
	}
	return err;
}
