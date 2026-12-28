/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * tee - copy the input to the output and to files
 *   tee [-a] [file...]
 */
#define CMD_STACK 16384L
#include "common.h"
#include <fcntl.h>

#define FILES 8

int main(int argc, char **argv)
{
	static char buf[4096];
	int i, k, n = 0, add = 0, err = 0, fd[FILES];
	long got;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (strcmp(argv[i], "-a")) { fprintf(stderr, "usage: tee [-a] [file...]\n"); return 2; }
		add = 1;
	}
	if (argc - i > FILES) { fprintf(stderr, "tee: %d files at most\n", FILES); return 2; }
	for (; i < argc; i++) {
		fd[n] = open(argv[i], O_WRONLY | O_CREAT | (add ? O_APPEND : O_TRUNC), 0666);
		if (fd[n] < 0) { fprintf(stderr, "tee: %s: %s\n", argv[i], strerror(errno)); err = 1; }
		else n++;
	}
	while ((got = read(0, buf, sizeof buf)) > 0) {
		fwrite(buf, 1, got, stdout);
		fflush(stdout);
		for (k = 0; k < n; k++)
			if (fd[k] >= 0 && write(fd[k], buf, got) != got) {
				fprintf(stderr, "tee: cannot write (disk full?)\n");
				close(fd[k]); fd[k] = -1; err = 1;
			}
	}
	return err;
}
