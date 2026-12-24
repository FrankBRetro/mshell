/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cpm/ext.c - one CP/M utility as a program of its own, in
 * MSHELL\CPM\CMD (as CP/M kept its transient commands on disk), so the
 * shell doesn't carry every command in memory.
 *
 * Built once per command:  -DEXT_NAME=\"PIP\" -DEXT_FN=cm_pip
 * CPM passes the tail as typed in CPM_ARGS, and its state in CPM_A ...
 * CPM_P (the drives' folders), CPM_RO, CPM_DU (drive and user area),
 * CPM_BASE and CPM_ROOT; run by hand, the tail is the program's own
 * arguments and the drives are found as CPM finds them.
 */
#include "../extcmd.h"

/* what the CP/M files take from msh.c and the shell */
static void set_cwd_vars(int x) { (void)x; }
static int run_line(const char *s) { (void)s; return -1; }
static char *find_program(const char *n) { (void)n; return 0; }

#include "ccp.c"

static void c_go(void) { }
static void c_unused(void) { (void)c_path; (void)c_tmpdrv; (void)c_page; (void)c_display; (void)c_subdepth; }

typedef struct {
	const char *name;
	int (*fn)(char *tail);
	const char *use, *help;
} c_cmd;

/* HELP's table: every command, with its usage and help */
#define CCMDI(n, f, u, h) { n, 0, u, h },
#define CCMDX(n, f, u, h) { n, 0, u, h },
static const c_cmd c_cmds[] = {
#include "cmdtab.h"
	{ 0, 0, 0, 0 }
};

#include "files.c"

int main(int argc, char **argv)
{
	const char *args = getenv("CPM_ARGS"), *e;
	str al;
	int i, d, rc;

	if ((e = getenv("CPM_BASE")) != 0) snprintf(c_base, sizeof c_base, "%s", e);
	if ((e = getenv("CPM_ROOT")) != 0) snprintf(c_root, sizeof c_root, "%s", e);
	else snprintf(c_root, sizeof c_root, "%sCPM/", c_base);
	for (d = 0; d < C_NDRV; d++) {
		char k[8];
		sprintf(k, "CPM_%c", 'A' + d);
		e = getenv(k);
		if (e && *e) c_mount_set(d, e);
		else {
			/* run by hand: CPM's own drive folders */
			char t[440];
			snprintf(t, sizeof t, "%s%c", c_root, 'A' + d);
			if (c_root[0] && c_isdir(t)) c_mount_set(d, t);
		}
	}
	if ((e = getenv("CPM_RO")) != 0) for (d = 0; d < C_NDRV; d++) c_ro[d] = (atoi(e) >> d) & 1;
	if ((e = getenv("CPM_DU")) != 0) sscanf(e, "%d %d", &c_drv, &c_usr);
	if (c_drv < 0 || c_drv >= C_NDRV) c_drv = 0;
	if (c_usr < 0 || c_usr > 15) c_usr = 0;

	sinit(&al);
	if (args) {
		sadds(&al, args);
		unsetenv("CPM_ARGS");             /* not for the programs it starts */
	} else
		for (i = 1; i < argc; i++) {
			if (i > 1) sadd(&al, ' ');
			if (strchr(argv[i], ' ')) { sadd(&al, '"'); sadds(&al, argv[i]); sadd(&al, '"'); }
			else sadds(&al, argv[i]);
		}
	rc = EXT_FN(al.s);
	fflush(stdout);
	return rc ? rc : c_rc;
}
