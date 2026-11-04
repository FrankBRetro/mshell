/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * du - estimate disk usage
 *   du [-achks] [-d depth] [file...]
 */
#include "common.h"
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>

static int f_all, f_total, f_human, f_summary;
static int max_depth = -1;
static int errors;

static long long usage_of(const struct stat *st)
{
#ifdef __MINT__
	/* TOS drives do not report blocks: round to 1K */
	return ((long long)st->st_size + 1023) / 1024 * 1024;
#else
	if (st->st_blocks > 0) return (long long)st->st_blocks * 512;
	return ((long long)st->st_size + 1023) / 1024 * 1024;
#endif
}

static void print_size(long long bytes, const char *name)
{
	if (f_human) {
		const char *u = "KMGT";
		double v = bytes / 1024.0;
		int i = 0;
		while (v >= 1024 && i < 3) { v /= 1024; i++; }
		if (v < 10 && i > 0) printf("%.1f%c\t%s\n", v, u[i], name);
		else printf("%.0f%c\t%s\n", v, u[i], name);
	} else printf("%lld\t%s\n", (bytes + 1023) / 1024, name);
}

static long long du(const char *path, int depth)
{
	struct stat st;
	long long total;
	if (lstat(path, &st) < 0) {
		fprintf(stderr, "du: %s: %s\n", path, strerror(errno));
		errors = 1;
		return 0;
	}
	total = usage_of(&st);
	if (S_ISDIR(st.st_mode)) {
		DIR *d = opendir(path);
		struct dirent *e;
		if (!d) {
			fprintf(stderr, "du: %s: %s\n", path, strerror(errno));
			errors = 1;
		} else {
			while ((e = readdir(d)) != 0) {
				char sub[1024];
				if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
				path_join(sub, sizeof sub, path, e->d_name);
				total += du(sub, depth + 1);
			}
			closedir(d);
		}
		if (!f_summary && (max_depth < 0 || depth <= max_depth)) print_size(total, path);
	} else if ((f_all && !f_summary && (max_depth < 0 || depth <= max_depth)) || depth == 0) {
		print_size(total, path);
	}
	return total;
}

int main(int argc, char **argv)
{
	int i;
	long long grand = 0;
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'a': f_all = 1; break;
			case 'c': f_total = 1; break;
			case 'h': f_human = 1; break;
			case 'k': f_human = 0; break;
			case 's': f_summary = 1; break;
			case 'd':
				if (o[1]) { max_depth = atoi(o + 1); o += strlen(o) - 1; }
				else if (i + 1 < argc) max_depth = atoi(argv[++i]);
				else goto usage;
				break;
			default: goto usage;
			}
		}
	}
	if (i >= argc) {
		long long t = du(".", 0);
		if (f_summary) print_size(t, ".");
		grand = t;
	}
	for (; i < argc; i++) {
		long long t = du(argv[i], 0);
		if (f_summary) {
			struct stat st;
			if (stat(argv[i], &st) == 0 && S_ISDIR(st.st_mode)) print_size(t, argv[i]);
		}
		grand += t;
	}
	if (f_total) print_size(grand, "total");
	return errors;
usage:
	fprintf(stderr, "usage: du [-achks] [-d depth] [file...]\n");
	return 2;
}
