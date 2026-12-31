/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vcon - a console over the whole screen, in a workspace of its own
 *   vcon [-n count] [msh|ash|vsh|cpm|dos | program [args...]]
 *
 * As the virtual consoles of Linux: a window without a frame, as large as the screen below the
 * menu bar.  It is MShell (MSHELL.PRG -v), started by the AES in a new workspace, so
 * Control-Alternate and a digit goes from one to the other, and the workspace is gone when
 * the shell in it ends.
 */
#include "common.h"
#include <gem.h>
#include <osbind.h>
#include <mintbind.h>
#include <support.h>
#include "dospath.h"

#define WORKSPACE 0x57          /* shel_write() of SpriNT's AES: a new one, with this program */

int main(int argc, char **argv)
{
	char path[300], tail[128], *p;
	const char *ls;
	int i = 1, count = 1, n, made = 0;
	short yes = 0, a, b, c;

	if (argc > 2 && !strcmp(argv[1], "-n")) { count = atoi(argv[2]); i = 3; }
	if ((argc > i && argv[i][0] == '-') || count < 1 || count > 9) {
		fprintf(stderr, "usage: vcon [-n count] [msh|ash|vsh|cpm|dos | program [args...]]\n");
		return 2;
	}
	/* MSHELL.PRG is in the folder above the one with the commands */
	ls = getenv("MSHELLPRG");
	if (ls && *ls) whole(ls, path, sizeof path);
	else {
		ls = find_exe(base_name(argv[0]));
		if (!ls) ls = find_exe("vcon");
		if (!ls) ls = argv[0];
		whole(ls, path, sizeof path - 12);
		if ((p = strrchr(path, '\\'))) *p = 0;
		if ((p = strrchr(path, '\\'))) p[1] = 0;
		strcat(path, "MSHELL.PRG");
	}
	{
		struct stat st;
		if (stat(path, &st) < 0) { fprintf(stderr, "vcon: %s: not found\n", path); return 1; }
	}

	n = sprintf(tail + 1, "-v");
	if (i < argc && strcasecmp(argv[i], "msh") && strcasecmp(argv[i], "ash") && strcasecmp(argv[i], "vsh") && strcasecmp(argv[i], "cpm") && strcasecmp(argv[i], "dos")) {
		static char prog[300];                          /* another program: MShell wants to know where it is */
		if (!(ls = find_exe(argv[i]))) { fprintf(stderr, "vcon: %s: command not found\n", argv[i]); return 127; }
		whole(ls, prog, sizeof prog);
		argv[i] = prog;
	}
	for (; i < argc; i++) {
		if (n + strlen(argv[i]) + 5 > 124) { fprintf(stderr, "vcon: too long\n"); return 2; }
		n += sprintf(tail + 1 + n, n == 2 ? " -e %s" : " %s", argv[i]);
	}
	tail[0] = (char)n;

	if (appl_init() < 0) return 1;
	if (_AESversion < 0x400 || !appl_getinfo(0x5753, &yes, &a, &b, &c) || yes < 1) {
		fprintf(stderr, "vcon: this needs SpriNT's workspaces\n");
		appl_exit();
		return 1;
	}
	while (count-- > 0 && shel_write(WORKSPACE, 0, 0, path, tail) > 0) made++;
	appl_exit();
	if (!made || count >= 0) fprintf(stderr, "vcon: no%s workspace: too little memory, or there are as many as there can be\n", made ? " further" : "");
	return made && count < 0 ? 0 : 1;
}
