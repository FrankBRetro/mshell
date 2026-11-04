/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * chmod - change file modes
 *   chmod [-Rcfv] mode file...
 *   mode: octal (644) or symbolic ([ugoa]*[+-=][rwxXst]*, comma separated)
 */
#include "common.h"
#include <ctype.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>

static int f_rec, f_changes, f_quiet, f_verbose;
static int errors;

static mode_t umask_value(void)
{
	mode_t m = umask(0);
	umask(m);
	return m;
}

/* apply a mode string to an old mode; returns -1 on syntax error */
static long apply_mode(const char *spec, mode_t old, int is_dir)
{
	const char *p = spec;
	mode_t m = old & 07777;

	if (isdigit((unsigned char)*p)) {
		char *end;
		long v = strtol(p, &end, 8);
		if (*end || v < 0 || v > 07777) return -1;
		return v;
	}
	while (*p) {
		mode_t who = 0, bits;
		while (*p && strchr("ugoa", *p)) {
			if (*p == 'u') who |= 04700;
			else if (*p == 'g') who |= 02070;
			else if (*p == 'o') who |= 01007;
			else who |= 07777;
			p++;
		}
		if (!who) who = 07777 & ~umask_value();
		if (!*p || !strchr("+-=", *p)) return -1;
		while (*p && strchr("+-=", *p)) {
			char op = *p++;
			bits = 0;
			while (*p && strchr("rwxXstugo", *p)) {
				switch (*p) {
				case 'r': bits |= 0444; break;
				case 'w': bits |= 0222; break;
				case 'x': bits |= 0111; break;
				case 'X': if (is_dir || (old & 0111)) bits |= 0111; break;
				case 's': bits |= 06000; break;
				case 't': bits |= 01000; break;
				case 'u': bits |= ((old >> 6) & 7) * 0111; break;
				case 'g': bits |= ((old >> 3) & 7) * 0111; break;
				case 'o': bits |= (old & 7) * 0111; break;
				}
				p++;
			}
			bits &= who;
			if (op == '+') m |= bits;
			else if (op == '-') m &= ~bits;
			else m = (m & ~(who & 07777)) | bits;
		}
		if (*p == ',') p++;
		else if (*p) return -1;
	}
	return m;
}

static void chmod_path(const char *spec, const char *path)
{
	struct stat st;
	long nm;
	if (stat(path, &st) < 0) {
		if (!f_quiet) fprintf(stderr, "chmod: %s: %s\n", path, strerror(errno));
		errors = 1;
		return;
	}
	nm = apply_mode(spec, st.st_mode, S_ISDIR(st.st_mode));
	if (nm < 0) { fprintf(stderr, "chmod: invalid mode '%s'\n", spec); exit(2); }
	if (chmod(path, (mode_t)nm) < 0) {
		if (!f_quiet) fprintf(stderr, "chmod: %s: %s\n", path, strerror(errno));
		errors = 1;
	} else if (f_verbose || (f_changes && (long)(st.st_mode & 07777) != nm)) {
		printf("mode of '%s' changed from %04o to %04lo\n", path, (unsigned)(st.st_mode & 07777), nm);
	}
	if (f_rec && S_ISDIR(st.st_mode)) {
		DIR *d = opendir(path);
		struct dirent *e;
		if (!d) return;
		while ((e = readdir(d)) != 0) {
			char sub[1024];
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			path_join(sub, sizeof sub, path, e->d_name);
			chmod_path(spec, sub);
		}
		closedir(d);
	}
}

int main(int argc, char **argv)
{
	int i;
	const char *spec;
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1] && strchr("Rcfv", argv[i][1]); i++) {
		const char *o;
		for (o = argv[i] + 1; *o; o++) {
			if (*o == 'R') f_rec = 1;
			else if (*o == 'c') f_changes = 1;
			else if (*o == 'f') f_quiet = 1;
			else if (*o == 'v') f_verbose = 1;
			else goto usage;
		}
	}
	if (i + 2 > argc) goto usage;
	spec = argv[i++];
	if (apply_mode(spec, 0644, 0) < 0) { fprintf(stderr, "chmod: invalid mode '%s'\n", spec); return 2; }
	for (; i < argc; i++) chmod_path(spec, argv[i]);
	return errors;
usage:
	fprintf(stderr, "usage: chmod [-Rcfv] mode file...\n"
	                "  mode: 755, u+x, go-w, a=r, ...\n");
	return 2;
}
