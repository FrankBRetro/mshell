/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * dos/ext.c - one DOS command as a program of its own, in MSHELL\DOS
 * (as DOS kept its utilities in C:\DOS), so the shell doesn't carry
 * every command in memory.
 *
 * Built once per command:  -DEXT_NAME=\"DIR\" -DEXT_FN=cm_dir
 * DOS passes the arguments as typed in DOS_ARGS (run by hand, they are
 * the program's own arguments); the exit code is the ERRORLEVEL.
 */
#include "../extcmd.h"

/* msh.c's helpers the DOS files use */
static void set_cwd_vars(int x) { (void)x; }
static const char *meagre_prompt(void) { return ""; }

#include "base.c"

static int d_errorlevel;               /* DIR sets it when nothing is found */

typedef struct {
	const char *name;
	int (*fn)(char *args);
	const char *use, *help;
} d_xcmd;

/* HELP's table: every command, with its usage and help */
#define DCMDI(n, f, u, h) { n, 0, u, h },
#define DCMDX(n, f, u, h) { n, 0, u, h },
static const d_xcmd d_cmds[] = {
#include "cmdtab.h"
	{ 0, 0, 0, 0 }
};

#include "files.c"


int main(int argc, char **argv)
{
	const char *args = getenv("DOS_ARGS"), *base = getenv("DOS_BASE");
	str al;
	int i, rc;
	if (base && *base) snprintf(d_base, sizeof d_base, "%s/", base);
	sinit(&al);
	if (args) {
		sadds(&al, args);
		unsetenv("DOS_ARGS");             /* not for the programs it starts */
	} else
		for (i = 1; i < argc; i++) {
			if (i > 1) sadd(&al, ' ');
			if (strchr(argv[i], ' ')) { sadd(&al, '"'); sadds(&al, argv[i]); sadd(&al, '"'); }
			else sadds(&al, argv[i]);
		}
	rc = EXT_FN(al.s);
	fflush(stdout);
	return rc ? rc : d_errorlevel;
}
