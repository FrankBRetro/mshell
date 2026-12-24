/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * ext.c - one MeagREDOS command as a program of its own, in SYS:C, as the
 * Amiga keeps its commands in C:.  ASH runs it for the command, so the
 * shell doesn't carry every command in memory.
 *
 * Built once per command:  -DEXT_NAME=\"List\" -DEXT_FN=c_list
 * (the template comes from the command table, cmdtab.h; the other
 * commands' functions are not used, so the compiler leaves them out).
 *
 * ASH passes the arguments exactly as typed in ASH_ARGS (or, run by hand,
 * they are the program's own arguments), and SYS: in AMSH_SYS.  The return
 * code goes back as the exit status; with a fault code ("Why") it is
 * 160 + the fault's place in the table (ext_status()).
 */
#include "../extcmd.h"

#include "core.c"

/* what files.c and the system commands take from shell.c */
static int a_read_answer(char *buf, int max)
{
	int n = 0;
	unsigned char c;
	while (n < max - 1 && read(0, &c, 1) == 1 && c != '\n') if (c != '\r') buf[n++] = c;
	buf[n] = 0;
	return n;
}

static void a_shq(str *o, const char *s)
{
	sadd(o, '\'');
	for (; *s; s++) {
		if (*s == '\'') sadds(o, "'\\''");
		else sadd(o, *s);
	}
	sadd(o, '\'');
}

/* a command line for ASH itself (Dir INTER's commands): ASH -c "line" */
static int a_execute_line(const char *line, int bg)
{
	(void)bg;
#ifdef __MINT__
	{
		char prog[500], tail[128];
		size_t n = strlen(line);
		long r;
		snprintf(prog, sizeof prog, "%sASH.TTP", a_base);
		if (n > 118 || strchr(line, '"')) { fprintf(stderr, "Command line too long\n"); return A_ERROR; }
		tail[0] = (char)(n + 5);
		sprintf(tail + 1, "-c \"%s\"", line);
		r = Pexec(0, prog, tail, 0L);
		return r < 0 ? A_ERROR : (int)(r & 0xff);
	}
#else
	{
		str o;
		int rc;
		sinit(&o);
		sadds(&o, a_base);
		sadds(&o, "ash -c ");
		a_shq(&o, line);
		rc = system(o.s);
		free(o.s);
		return rc;
	}
#endif
}

typedef int (*acmd_fn)(rargs *r, const char *argline);
typedef struct {
	const char *name;
	const char *tmpl;
	acmd_fn fn;
	int internal;
	const char *help;
} acmd;

#include "files.c"
#include "sysext.c"

#define CMDI(n, t, f, h)
#define CMDB(n, t, f, h)
#define CMDX(n, t, f, h) { n, t, 0, 2, h },   /* only EXT_FN is called (and compiled in) */
static const acmd ext_tab[] = {
#include "cmdtab.h"
	{ 0, 0, 0, 0, 0 }
};

/* the exit status for a return code and the fault code behind it */
static int ext_status(int rc)
{
	int i;
	if (rc && a_result2)
		for (i = 0; i < (int)(sizeof a_faults / sizeof a_faults[0]) && i < 64; i++)
			if (a_faults[i].code == a_result2) return 160 + i;
	return rc > 255 ? 20 : rc;
}

int main(int argc, char **argv)
{
	const acmd *c = 0;
	const char *args = getenv("ASH_ARGS"), *sys = getenv("AMSH_SYS");
	str al;
	rargs r;
	int e, rc, i;

	for (i = 0; ext_tab[i].name; i++) if (!strcmp(ext_tab[i].name, EXT_NAME)) c = &ext_tab[i];
	if (!c) return 20;
	if (sys && *sys) snprintf(a_base, sizeof a_base, "%s/", sys);
	else {
		/* SYS: = the folder above this program's (SYS:C) */
		char cwd[400];
		if (getcwd(cwd, sizeof cwd)) snprintf(a_base, sizeof a_base, "%s/", cwd);
	}
	{
		char *d;
		for (d = a_base; *d; d++) if (*d == '\\') *d = '/';
		while ((d = strstr(a_base, "//")) != 0) memmove(d, d + 1, strlen(d));
	}
	sinit(&al);
	if (args) {
		sadds(&al, args);
		unsetenv("ASH_ARGS");             /* not for the programs it starts */
	} else
		for (i = 1; i < argc; i++) {
			if (i > 1) sadd(&al, ' ');
			if (strchr(argv[i], ' ')) { sadd(&al, '"'); sadds(&al, argv[i]); sadd(&al, '"'); }
			else sadds(&al, argv[i]);
		}

	e = ra_parse(&r, c->tmpl, al.s);
	if (e == RA_HELP) {
		char line[LINEMAX];
		ra_free(&r);
		printf("%s: ", c->tmpl);
		fflush(stdout);
		a_read_answer(line, sizeof line);
		e = ra_parse(&r, c->tmpl, line);
	}
	if (e) {
		a_fault(c->name, e);
		ra_free(&r);
		return ext_status(A_ERROR);
	}
	a_result2 = 0;
	(void)a_rc;
	rc = EXT_FN(&r, al.s);
	ra_free(&r);
	fflush(stdout);
	fflush(stderr);
	return ext_status(rc);
}
