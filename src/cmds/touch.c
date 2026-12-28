/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * touch - set the date of files to now, making those that are not there
 *   touch [-c] file...
 */
#define CMD_STACK 16384L
#include "common.h"
#include <fcntl.h>
#include <time.h>
#include <utime.h>

int main(int argc, char **argv)
{
	int i, fd, make = 1, err = 0;
	struct utimbuf t;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (strcmp(argv[i], "-c")) { i = argc; break; }
		make = 0;
	}
	if (i >= argc) { fprintf(stderr, "usage: touch [-c] file...\n"); return 2; }
	for (; i < argc; i++) {
		t.actime = t.modtime = time(0);
		if (access(argv[i], 0) == 0) {
			if (utime(argv[i], &t) == 0) continue;
		} else {
			if (!make) continue;
			fd = open(argv[i], O_WRONLY | O_CREAT, 0666);
			if (fd >= 0) { close(fd); continue; }
		}
		fprintf(stderr, "touch: %s: %s\n", argv[i], strerror(errno));
		err = 1;
	}
	return err;
}
