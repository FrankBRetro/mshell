/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * rm - remove files and directories
 *   rm [-dfirRv] file...
 */
#include "common.h"
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>

static int f_force, f_inter, f_rec, f_dir, f_verb;
static int errors;

static void fail(const char *name)
{
	if (f_force && errno == ENOENT) return;
	fprintf(stderr, "rm: %s: %s\n", name, strerror(errno));
	errors = 1;
}

static int is_dot(const char *p)
{
	const char *b = base_name(p);
	return !strcmp(b, ".") || !strcmp(b, "..");
}

static int is_root(const char *p)
{
	/* "/", "\", "c:", "c:\", "c:/", "u:\" ... */
	if (!strcmp(p, "/") || !strcmp(p, "\\")) return 1;
	if (p[0] && p[1] == ':' && (!p[2] || ((p[2] == '/' || p[2] == '\\') && !p[3]))) return 1;
	return 0;
}

static void remove_path(const char *path)
{
	struct stat st;

	if (lstat(path, &st) < 0) { fail(path); return; }

	if (S_ISDIR(st.st_mode)) {
		if (f_rec) {
			DIR *d;
			struct dirent *e;
			if (f_inter && !ask("rm: descend into directory '%s'? ", path)) return;
			d = opendir(path);
			if (!d) { fail(path); return; }
			while ((e = readdir(d)) != 0) {
				char sub[1024];
				if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
				path_join(sub, sizeof sub, path, e->d_name);
				remove_path(sub);
			}
			closedir(d);
		} else if (!f_dir) {
			fprintf(stderr, "rm: %s: is a directory (use -r)\n", path);
			errors = 1;
			return;
		}
		if (f_inter && !ask("rm: remove directory '%s'? ", path)) return;
		if (rmdir(path) < 0) fail(path);
		else if (f_verb) printf("removed directory '%s'\n", path);
		return;
	}

	if (f_inter && !ask("rm: remove '%s'? ", path)) return;
	if (!f_force && !f_inter && access(path, W_OK) < 0 && isatty(0) &&
	    !ask("rm: remove write-protected file '%s'? ", path)) return;
	if (unlink(path) < 0) {
#ifdef __MINT__
		/* TOS read-only files: clear the flag with chmod and retry */
		if (f_force && chmod(path, 0666) == 0 && unlink(path) == 0) {
			if (f_verb) printf("removed '%s'\n", path);
			return;
		}
#endif
		fail(path);
	} else if (f_verb) printf("removed '%s'\n", path);
}

static void usage(void)
{
	fprintf(stderr, "usage: rm [-dfirRv] file...\n");
	exit(2);
}

int main(int argc, char **argv)
{
	int i;
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (!strcmp(argv[i], "--help")) usage();
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'f': f_force = 1; f_inter = 0; break;
			case 'i': f_inter = 1; f_force = 0; break;
			case 'r': case 'R': f_rec = 1; break;
			case 'd': f_dir = 1; break;
			case 'v': f_verb = 1; break;
			default: fprintf(stderr, "rm: unknown option -%c\n", *o); usage();
			}
		}
	}
	if (i >= argc) {
		if (f_force) return 0;
		usage();
	}
	for (; i < argc; i++) {
		if (is_dot(argv[i])) {
			fprintf(stderr, "rm: refusing to remove '.' or '..': %s\n", argv[i]);
			errors = 1;
			continue;
		}
		if (is_root(argv[i])) {
			fprintf(stderr, "rm: refusing to remove root directory '%s'\n", argv[i]);
			errors = 1;
			continue;
		}
		remove_path(argv[i]);
	}
	return errors;
}
