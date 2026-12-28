/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * rmdir - remove empty directories
 *   rmdir [-p] dir...
 */
#define CMD_STACK 16384L
#include "common.h"

int main(int argc, char **argv)
{
	int i, up = 0, err = 0;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (strcmp(argv[i], "-p")) { i = argc; break; }
		up = 1;
	}
	if (i >= argc) { fprintf(stderr, "usage: rmdir [-p] dir...\n"); return 2; }
	for (; i < argc; i++) {
		char *s = argv[i], *cut;
		for (cut = s + strlen(s); cut > s + 1 && (cut[-1] == '/' || cut[-1] == '\\'); ) *--cut = 0;
		for (;;) {
			if (rmdir(s) < 0) { fprintf(stderr, "rmdir: %s: %s\n", s, strerror(errno)); err = 1; break; }
			if (!up) break;
			for (cut = s + strlen(s); cut > s && cut[-1] != '/' && cut[-1] != '\\'; ) cut--;
			if (cut <= s + 1) break;
			cut[-1] = 0;
			if (cut[-2] == ':' || !strcmp(s, ".") || !strcmp(s, "..")) break;
		}
	}
	return err;
}
