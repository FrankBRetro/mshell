/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * mv - move or rename files
 *   mv [-finv] source dest
 *   mv [-finv] source... directory
 *
 * Moves between drives are done by copying and then deleting.
 */
#include "common.h"
#include <fcntl.h>
#include <dirent.h>
#include <utime.h>
#include <sys/types.h>
#include <sys/stat.h>

static int f_force, f_inter, f_noclob, f_verbose;
static int errors;

static void fail(const char *what, const char *name)
{
	fprintf(stderr, "mv: %s%s: %s\n", what, name, strerror(errno));
	errors = 1;
}

static int copy_file(const char *src, const char *dst, const struct stat *st)
{
	static char buf[32768];
	int in, out;
	long n;
	struct utimbuf ut;
	in = open(src, O_RDONLY);
	if (in < 0) { fail("", src); return -1; }
	out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, st->st_mode & 0777);
	if (out < 0) { fail("", dst); close(in); return -1; }
	while ((n = read(in, buf, sizeof buf)) > 0)
		if (write(out, buf, n) != n) { fail("", dst); close(in); close(out); unlink(dst); return -1; }
	close(in);
	if (close(out) < 0 || n < 0) { fail("", dst); unlink(dst); return -1; }
	ut.actime = st->st_atime;
	ut.modtime = st->st_mtime;
	utime(dst, &ut);
	chmod(dst, st->st_mode & 07777);
	return 0;
}

static int remove_tree(const char *path)
{
	struct stat st;
	if (lstat(path, &st) < 0) return -1;
	if (S_ISDIR(st.st_mode)) {
		DIR *d = opendir(path);
		struct dirent *e;
		if (!d) return -1;
		while ((e = readdir(d)) != 0) {
			char sub[1024];
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			path_join(sub, sizeof sub, path, e->d_name);
			remove_tree(sub);
		}
		closedir(d);
		return rmdir(path);
	}
	return unlink(path);
}

/* copy src to dst recursively; used when rename() cannot cross drives */
static int copy_tree(const char *src, const char *dst)
{
	struct stat st;
	if (lstat(src, &st) < 0) { fail("", src); return -1; }
	if (S_ISDIR(st.st_mode)) {
		DIR *d;
		struct dirent *e;
		int r = 0;
		if (mkdir(dst, st.st_mode & 0777) < 0 && errno != EEXIST) { fail("", dst); return -1; }
		d = opendir(src);
		if (!d) { fail("", src); return -1; }
		while ((e = readdir(d)) != 0) {
			char s2[1024], d2[1024];
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			path_join(s2, sizeof s2, src, e->d_name);
			path_join(d2, sizeof d2, dst, e->d_name);
			if (copy_tree(s2, d2) < 0) r = -1;
		}
		closedir(d);
		return r;
	}
	return copy_file(src, dst, &st);
}

static void move(const char *src, const char *dst)
{
	struct stat ss, ds;
	if (lstat(src, &ss) < 0) { fail("", src); return; }
	if (lstat(dst, &ds) == 0) {
		if (ss.st_dev == ds.st_dev && ss.st_ino == ds.st_ino && ss.st_ino != 0 &&
		    strcmp(src, dst) && !strcasecmp(src, dst)) {
			/* same file, different case: a rename on TOS drives */
		} else if (ss.st_dev == ds.st_dev && ss.st_ino == ds.st_ino && ss.st_ino != 0) {
			fprintf(stderr, "mv: '%s' and '%s' are the same file\n", src, dst);
			errors = 1;
			return;
		} else {
			if (f_noclob) return;
			if (f_inter && !ask("mv: overwrite '%s'? ", dst)) return;
			if (S_ISDIR(ds.st_mode) && !S_ISDIR(ss.st_mode)) {
				fprintf(stderr, "mv: cannot overwrite directory '%s' with a file\n", dst);
				errors = 1;
				return;
			}
			/* TOS rename() will not replace an existing file */
			if (!S_ISDIR(ds.st_mode)) unlink(dst);
		}
	}
	if (rename(src, dst) == 0) {
		if (f_verbose) printf("renamed '%s' -> '%s'\n", src, dst);
		return;
	}
	if (errno != EXDEV
#ifdef __MINT__
	    && errno != EACCES && errno != EPERM     /* TOS reports cross-drive moves oddly */
#endif
	   ) {
		struct stat tmp;
		/* the source is fine, so the problem is the destination */
		if (errno == ENOENT && lstat(src, &tmp) == 0) fail("", dst);
		else fail("", src);
		return;
	}
	/* different drive: copy, then delete the original */
	if (copy_tree(src, dst) < 0) {
		fprintf(stderr, "mv: '%s' not moved; the original is untouched\n", src);
		errors = 1;
		return;
	}
	if (remove_tree(src) < 0) fail("copied, but could not remove ", src);
	else if (f_verbose) printf("moved '%s' -> '%s'\n", src, dst);
}

int main(int argc, char **argv)
{
	struct stat st;
	const char *target;
	int i, nsrc, isdir;

	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'f': f_force = 1; f_inter = f_noclob = 0; break;
			case 'i': f_inter = 1; f_force = f_noclob = 0; break;
			case 'n': f_noclob = 1; f_inter = 0; break;
			case 'v': f_verbose = 1; break;
			default: goto usage;
			}
		}
	}
	nsrc = argc - i - 1;
	if (nsrc < 1) goto usage;
	target = argv[argc - 1];
	isdir = stat(target, &st) == 0 && S_ISDIR(st.st_mode);
	if (nsrc > 1 && !isdir) {
		fprintf(stderr, "mv: target '%s' is not a directory\n", target);
		return 1;
	}
	for (; i < argc - 1; i++) {
		char dst[1024];
		if (isdir) {
			/* "mv a A" on a case-blind drive is a rename, not a move into A */
			struct stat s1;
			if (nsrc == 1 && stat(argv[i], &s1) == 0 && s1.st_ino == st.st_ino && s1.st_dev == st.st_dev && s1.st_ino)
				strncpy(dst, target, sizeof dst - 1), dst[sizeof dst - 1] = 0;
			else path_join(dst, sizeof dst, target, base_name(argv[i]));
		} else {
			strncpy(dst, target, sizeof dst - 1);
			dst[sizeof dst - 1] = 0;
		}
		move(argv[i], dst);
	}
	(void)f_force;
	return errors;
usage:
	fprintf(stderr, "usage: mv [-finv] source dest\n"
	                "       mv [-finv] source... directory\n");
	return 2;
}
