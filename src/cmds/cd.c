/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cd - standalone cd utility
 *
 * A separate program cannot change its parent shell's directory (that is
 * what the msh builtin "cd" does).  This binary is the POSIX-style
 * stand-alone cd, made useful:
 *
 *   cd [-q] dir               check that dir can be entered and print
 *                             its full path (exit 1 if it cannot)
 *   cd dir command [args...]  run command with dir as working directory
 */
#include "common.h"
#include <sys/types.h>
#include <sys/stat.h>

static void usage(void)
{
	fprintf(stderr, "usage: cd [-q] [dir]\n"
	                "       cd dir command [args...]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	const char *dir;
	char buf[1024];
	int i = 1, quiet = 0;

	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	if (i < argc && !strcmp(argv[i], "--help")) usage();
	if (i < argc && !strcmp(argv[i], "-q")) { quiet = 1; i++; }
	if (i < argc && !strcmp(argv[i], "--")) i++;

	if (i < argc) dir = argv[i++];
	else {
		dir = getenv("HOME");
		if (!dir) dir = "/";
	}
	if (!strcmp(dir, "-")) {
		dir = getenv("OLDPWD");
		if (!dir) { fprintf(stderr, "cd: OLDPWD not set\n"); return 1; }
	}
	if (chdir(dir) < 0) {
		fprintf(stderr, "cd: %s: %s\n", dir, strerror(errno));
		return 1;
	}
	if (i < argc) {
		/* run a command in that directory */
		if (is_magic()) {
			/* MagiC: no exec over ourselves - run it and pass on its code */
			const char *prog = find_exe(argv[i]);
			int st = prog ? tp_run_wait(prog, argv + i) : -1;
			if (st >= 0) return WEXITSTATUS(st);
			errno = ENOENT;
		} else {
			/* find it ourselves: execvp doesn't try .ttp, .tos and .prg */
			const char *prog = find_exe(argv[i]);
			if (prog) execv(prog, argv + i);
			else errno = ENOENT;
		}
		fprintf(stderr, "cd: %s: %s\n", argv[i], strerror(errno));
		return 127;
	}
	if (!quiet) {
		if (!getcwd(buf, sizeof buf)) { perror("cd"); return 1; }
		puts(buf);
		if (isatty(1))
			fprintf(stderr, "cd: note: a program cannot change the shell's directory;\n"
			                "    use the msh builtin (just type 'cd %s').\n", dir);
	}
	return 0;
}
