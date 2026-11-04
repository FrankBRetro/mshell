/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * pwd - print the working directory
 *   pwd [-L|-P]
 */
#include "common.h"
#include <sys/stat.h>

int main(int argc, char **argv)
{
	char buf[1024];
	int logical = 1, i;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-L")) logical = 1;
		else if (!strcmp(argv[i], "-P")) logical = 0;
		else { fprintf(stderr, "usage: pwd [-L|-P]\n"); return 2; }
	}
	if (logical) {
		/* $PWD if it really names the current directory */
		const char *p = getenv("PWD");
		struct stat a, b;
		if (p && *p && stat(p, &a) == 0 && stat(".", &b) == 0 &&
		    a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_ino != 0) {
			puts(p);
			return 0;
		}
	}
	if (!getcwd(buf, sizeof buf)) {
		fprintf(stderr, "pwd: %s\n", strerror(errno));
		return 1;
	}
	puts(buf);
	return 0;
}
