/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cp - copy files and directories
 *   cp [-finprRv] source dest
 *   cp [-finprRv] source... directory
 */
#include "common.h"
#include <fcntl.h>
#include <dirent.h>
#include <utime.h>
#include <sys/types.h>
#include <sys/stat.h>

static int f_force, f_inter, f_noclob, f_pres, f_rec, f_verb;
static int errors;

static void errno_msg(const char *name)
{
	fprintf(stderr, "cp: %s: %s\n", name, strerror(errno));
	errors = 1;
}

static int same_file(const struct stat *a, const struct stat *b)
{
	return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_ino != 0;
}

static void preserve(const char *dst, const struct stat *st)
{
	struct utimbuf ut;
	ut.actime = st->st_atime;
	ut.modtime = st->st_mtime;
	utime(dst, &ut);
	chmod(dst, st->st_mode & 07777);
}

static int copy_file(const char *src, const char *dst, const struct stat *sst)
{
	static char buf[32768];
	struct stat dst_st;
	int in, out;
	long n;

	if (stat(dst, &dst_st) == 0) {
		if (same_file(sst, &dst_st)) {
			fprintf(stderr, "cp: '%s' and '%s' are the same file\n", src, dst);
			errors = 1;
			return -1;
		}
		if (f_noclob) return 0;
		if (f_inter && !ask("cp: overwrite '%s'? ", dst)) return 0;
	}
	in = open(src, O_RDONLY);
	if (in < 0) { errno_msg(src); return -1; }
	out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, sst->st_mode & 0777);
	if (out < 0 && f_force) { unlink(dst); out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, sst->st_mode & 0777); }
	if (out < 0) { errno_msg(dst); close(in); return -1; }
	while ((n = read(in, buf, sizeof buf)) > 0) {
		if (write(out, buf, n) != n) { errno_msg(dst); close(in); close(out); return -1; }
	}
	if (n < 0) errno_msg(src);
	close(in);
	if (close(out) < 0) errno_msg(dst);
	if (f_pres) preserve(dst, sst);
	if (f_verb) printf("'%s' -> '%s'\n", src, dst);
	return 0;
}

static int copy_any(const char *src, const char *dst);

static int copy_dir(const char *src, const char *dst, const struct stat *sst)
{
	DIR *d;
	struct dirent *e;
	struct stat dst_st;

	if (stat(dst, &dst_st) < 0) {
		if (mkdir(dst, (sst->st_mode & 0777) | 0700) < 0) { errno_msg(dst); return -1; }
		if (f_verb) printf("'%s' -> '%s'\n", src, dst);
	} else if (!S_ISDIR(dst_st.st_mode)) {
		fprintf(stderr, "cp: cannot overwrite non-directory '%s' with directory '%s'\n", dst, src);
		errors = 1;
		return -1;
	} else if (same_file(sst, &dst_st)) {
		fprintf(stderr, "cp: cannot copy a directory into itself: '%s'\n", src);
		errors = 1;
		return -1;
	}
	d = opendir(src);
	if (!d) { errno_msg(src); return -1; }
	while ((e = readdir(d)) != 0) {
		char s2[1024], d2[1024];
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		path_join(s2, sizeof s2, src, e->d_name);
		path_join(d2, sizeof d2, dst, e->d_name);
		copy_any(s2, d2);
	}
	closedir(d);
	if (f_pres) preserve(dst, sst);
	return 0;
}

static int copy_any(const char *src, const char *dst)
{
	struct stat st;
	if (stat(src, &st) < 0) { errno_msg(src); return -1; }
	if (S_ISDIR(st.st_mode)) {
		if (!f_rec) {
			fprintf(stderr, "cp: -r not specified; omitting directory '%s'\n", src);
			errors = 1;
			return -1;
		}
		return copy_dir(src, dst, &st);
	}
	return copy_file(src, dst, &st);
}

static void usage(void)
{
	fprintf(stderr,
	        "usage: cp [-finprRv] source dest\n"
	        "       cp [-finprRv] source... directory\n");
	exit(2);
}

int main(int argc, char **argv)
{
	struct stat st;
	const char *target;
	int i, nsrc, target_is_dir;

	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (!strcmp(argv[i], "--help")) usage();
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'f': f_force = 1; f_inter = 0; f_noclob = 0; break;
			case 'i': f_inter = 1; f_force = 0; f_noclob = 0; break;
			case 'n': f_noclob = 1; f_inter = 0; break;
			case 'p': f_pres = 1; break;
			case 'r': case 'R': f_rec = 1; break;
			case 'v': f_verb = 1; break;
			case 'a': f_rec = f_pres = 1; break;
			default: fprintf(stderr, "cp: unknown option -%c\n", *o); usage();
			}
		}
	}
	nsrc = argc - i - 1;
	if (nsrc < 1) usage();
	target = argv[argc - 1];
	target_is_dir = stat(target, &st) == 0 && S_ISDIR(st.st_mode);
	if (nsrc > 1 && !target_is_dir) {
		fprintf(stderr, "cp: target '%s' is not a directory\n", target);
		return 1;
	}
	for (; i < argc - 1; i++) {
		char dst[1024];
		if (target_is_dir) path_join(dst, sizeof dst, target, base_name(argv[i]));
		else { strncpy(dst, target, sizeof dst - 1); dst[sizeof dst - 1] = 0; }
		copy_any(argv[i], dst);
	}
	return errors;
}
