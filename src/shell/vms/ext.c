/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vms/ext.c - one DCL verb as a program of its own, in MSHELL\SYSEXE
 * (VMS's SYS$SYSTEM), so the shell doesn't carry every command in memory.
 *
 * Built once per verb:  -DEXT_NAME=\"DIRECTORY\" -DEXT_FN=c_directory
 * VSH passes the rest of the line as typed (qualifiers and parameters) in
 * VSH_ARGS and its logical names in VSH_LNM; the exit code is the
 * severity of $STATUS, with 8 added for its "inhibit message" bit.
 */
#include "../extcmd.h"

/* what the DCL files take from msh.c and the shell */
static int interactive;
static void set_cwd_vars(int x) { (void)x; }
static int run_line(const char *s) { (void)s; return -1; }
static char *find_program(const char *n) { (void)n; return 0; }

#include "dcl.c"
#include "parse.c"

/* (the rest of VSH, which these verbs don't use) */
static const v_verb v_verbs[];
static const v_verb *v_find_verb(const char *word, int *ambiguous);
static int c_gzip(v_cmd *c) { (void)c; return 0; }
static int c_gunzip(v_cmd *c) { (void)c; return 0; }

#include "fbase.c"
#include "files.c"

#define VERBI(n, f, q, a, b, p, r, fm, h) { n, 0, q, a, b, p, r, fm, h },
#define VERBX(n, f, q, a, b, p, r, fm, h) { n, 0, q, a, b, p, r, fm, h },
static const v_verb v_verbs[] = {
#include "verbs.h"
	{ 0, 0, 0, 0, 0, 0, 0, 0, 0 }
};

/* a verb from what was typed (HELP topics), as the shell finds it */
static const v_verb *v_find_verb(const char *word, int *ambiguous)
{
	int i, found = -1, n = 0;
	size_t len = strlen(word);
	*ambiguous = 0;
	for (i = 0; v_verbs[i].name; i++) if (!strcasecmp(v_verbs[i].name, word)) return &v_verbs[i];
	if (len > 4) len = 4;
	for (i = 0; v_verbs[i].name; i++)
		if (!strncasecmp(v_verbs[i].name, word, len)) { found = i; n++; }
	if (n > 1) *ambiguous = 1;
	return n == 1 ? &v_verbs[found] : 0;
}

static int v_is_tt(const char *n)
{
	return !strcasecmp(n, "SYS$OUTPUT") || !strcasecmp(n, "SYS$INPUT") || !strcasecmp(n, "SYS$COMMAND") ||
	       !strcasecmp(n, "SYS$ERROR") || !strcasecmp(n, "TT") || !strcasecmp(n, "TT:");
}

int main(int argc, char **argv)
{
	const char *args = getenv("VSH_ARGS"), *lnm = getenv("VSH_LNM"), *e;
	const v_verb *vb = 0;
	str al;
	v_cmd c;
	int i;

	for (i = 0; v_verbs[i].name; i++) if (!strcmp(v_verbs[i].name, EXT_NAME)) vb = &v_verbs[i];
	if (!vb) return V_FATAL;
	e = getenv("VSH_INTERACTIVE");
	interactive = e ? atoi(e) : isatty(0);
	/* the shell's logical names */
	if (lnm) {
		const char *p = lnm;
		while (*p) {
			const char *nl = strchr(p, '\n'), *eq;
			size_t len = nl ? (size_t)(nl - p) : strlen(p);
			char line[600];
			if (len >= sizeof line) len = sizeof line - 1;
			memcpy(line, p, len);
			line[len] = 0;
			eq = strchr(line, '=');
			if (eq && line[0]) {
				*(char *)eq = 0;
				v_lnm_set(line + 1, eq + 1, line[0] == 'S');
			}
			p += nl ? len + 1 : len;
		}
	}
	sinit(&al);
	if (args) {
		sadds(&al, args);
		unsetenv("VSH_ARGS");              /* not for the programs it starts */
	} else
		for (i = 1; i < argc; i++) {
			if (i > 1) sadd(&al, ' ');
			if (strchr(argv[i], ' ')) { sadd(&al, '"'); sadds(&al, argv[i]); sadd(&al, '"'); }
			else sadds(&al, argv[i]);
		}

	(void)v_procname; (void)v_prompt_str; (void)v_verify;
	v_status = V_SUCCESS;
	v_cmd_init(&c);
	c.verb = vb;
	snprintf(c.word, sizeof c.word, "%s", vb->name);
	if (v_parse_args(al.s, vb, &c) == 0 && v_prompt_params(vb, &c) == 0) {
		/* /OUTPUT=file */
		const char *o = v_qval(&c, "OUTPUT");
		int ok = 1;
		if (o && !v_is_tt(o) && vb->fn != c_help) {
			char *h = v_host_path(o, ".LIS", "DCL");
			int fd = h ? open(h, O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
			if (fd < 0) {
				if (h) { v_msg("DCL", 'E', "OPENOUT", "error opening %s as output", o); v_rms(errno); }
				ok = 0;
			} else {
				fflush(stdout);
				dup2(fd, 1);
				close(fd);
			}
			free(h);
		}
		if (ok) EXT_FN(&c);
	}
	fflush(stdout);
	fflush(stderr);
	v_cmd_free(&c);
	return (int)(v_status & 7) | ((v_status & 0x10000000L) ? 8 : 0);
}
