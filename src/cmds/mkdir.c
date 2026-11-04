/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * mkdir - make directories
 *   mkdir [-pv] [-m mode] dir...
 */
#include "common.h"
#include <sys/types.h>
#include <sys/stat.h>

static int f_parents, f_verbose;
static mode_t mode = 0777;

static int make_one(const char *path, int last)
{
	struct stat st;
	if (mkdir(path, last ? mode : 0777) == 0) {
		if (f_verbose) printf("mkdir: created directory '%s'\n", path);
		return 0;
	}
	if (f_parents && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) return 0;
	fprintf(stderr, "mkdir: %s: %s\n", path, strerror(errno));
	return 1;
}

static int make_path(const char *path)
{
	char buf[1024];
	size_t i, n = strlen(path);
	if (n >= sizeof buf) { fprintf(stderr, "mkdir: %s: name too long\n", path); return 1; }
	strcpy(buf, path);
	/* create each parent in turn, skipping a drive "c:" or the root */
	for (i = 1; i < n; i++) {
		if (buf[i] != '/' && buf[i] != '\\') continue;
		if (i == 2 && buf[1] == ':') continue;
		if (buf[i - 1] == '/' || buf[i - 1] == '\\') continue;
		buf[i] = 0;
		{
			struct stat st;
			if (stat(buf, &st) < 0 && make_one(buf, 0)) return 1;
		}
		buf[i] = path[i];
	}
	return make_one(path, 1);
}

int main(int argc, char **argv)
{
	int i, r = 0;
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (o = argv[i] + 1; *o; o++) {
			if (*o == 'p') f_parents = 1;
			else if (*o == 'v') f_verbose = 1;
			else if (*o == 'm') {
				const char *m = o[1] ? o + 1 : (i + 1 < argc ? argv[++i] : 0);
				if (!m) goto usage;
				mode = (mode_t)strtol(m, 0, 8);
				break;
			} else goto usage;
		}
	}
	if (i >= argc) goto usage;
	for (; i < argc; i++) r |= f_parents ? make_path(argv[i]) : make_one(argv[i], 1);
	return r;
usage:
	fprintf(stderr, "usage: mkdir [-pv] [-m mode] dir...\n");
	return 2;
}
