/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/* common.h - small helpers shared by the MSH command set */
#ifndef MSH_COMMON_H
#define MSH_COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/stat.h>

#ifdef __MINT__
/* the stack MiNTLib keeps for a command (the heap comes from Malloc() as
 * it is needed): small, so a command doesn't hold more memory than it
 * uses.  Commands that recurse deeply or keep big buffers on the stack
 * (find, tar, zip, gzip) ask for more before including this file. */
#ifndef CMD_STACK
#define CMD_STACK 32768L
#endif
long _stksize = CMD_STACK;
#endif

/* terminal size: TIOCGWINSZ on the given fd, then $COLUMNS/$LINES, then 80x25 */
static __attribute__((unused)) int term_size(int fd, int *rows)
{
	int cols = 0, r = 0;
	const char *e;
#ifdef TIOCGWINSZ
	struct winsize ws;
	if (ioctl(fd, TIOCGWINSZ, &ws) == 0) { cols = ws.ws_col; r = ws.ws_row; }
#endif
	if (cols <= 0 && (e = getenv("COLUMNS")) != 0) cols = atoi(e);
	if (r <= 0 && (e = getenv("LINES")) != 0) r = atoi(e);
	if (cols <= 0) cols = 80;
	if (r <= 0) r = 25;
	if (rows) *rows = r;
	return cols;
}

/* last path component, accepting both / and \ */
static __attribute__((unused)) const char *base_name(const char *p)
{
	const char *b = p;
	for (; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
	return b;
}

/* join dir and name with the separator the dir already uses */
static __attribute__((unused)) void path_join(char *out, size_t max, const char *dir, const char *name)
{
	size_t n = strlen(dir);
	const char *sep = (n && (dir[n - 1] == '/' || dir[n - 1] == '\\' || dir[n - 1] == ':')) ? "" :
	                  (strchr(dir, '\\') && !strchr(dir, '/')) ? "\\" : "/";
	snprintf(out, max, "%s%s%s", dir, sep, name);
}

/* ask a y/n question on stderr, answer read from the terminal */
static __attribute__((unused)) int ask(const char *fmt, const char *a)
{
	char buf[16];
	FILE *tty = fopen("/dev/tty", "r");
	int ok = 0;
	fprintf(stderr, fmt, a);
	fflush(stderr);
	if (fgets(buf, sizeof buf, tty ? tty : stdin)) ok = (buf[0] == 'y' || buf[0] == 'Y');
	if (tty) fclose(tty);
	return ok;
}

/* find a program on $PATH, trying the TOS extensions; static result */
static __attribute__((unused)) const char *find_exe(const char *name)
{
	static char cand[600];
	static const char *ext[] = { "", ".ttp", ".tos", ".prg", ".app", ".gtp", 0 };
	const char *p = getenv("PATH");
	char dir[256];
	int i, has_dot = strchr(base_name(name), '.') != 0;
	struct stat st;

	if (strchr(name, '/') || strchr(name, '\\') || strchr(name, ':')) {
		for (i = 0; ext[i]; i++) {
			if (i && has_dot) break;
			snprintf(cand, sizeof cand, "%s%s", name, ext[i]);
			if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) return cand;
		}
		return 0;
	}
	if (!p || !*p) p = ".";
	while (*p) {
		int semi = strchr(p, ';') || strchr(p, ','), n = 0;
		const char *seps = semi ? ";," : ":";
		if (!semi && ((p[0] >= 'a' && p[0] <= 'z') || (p[0] >= 'A' && p[0] <= 'Z')) &&
		    p[1] == ':' && (p[2] == '\\' || p[2] == '/')) {
			dir[n++] = *p++; dir[n++] = *p++;
		}
		while (*p && !strchr(seps, *p) && n < (int)sizeof dir - 1) dir[n++] = *p++;
		dir[n] = 0;
		if (*p) p++;
		if (!n) strcpy(dir, ".");
		for (i = 0; ext[i]; i++) {
			char nm[300];
			if (i && has_dot) break;
			snprintf(nm, sizeof nm, "%s%s", name, ext[i]);
			path_join(cand, sizeof cand, dir, nm);
			if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)
#ifndef __MINT__
			    && access(cand, X_OK) == 0
#endif
			   ) return cand;
		}
	}
	return 0;
}

/*
 * MiNT reads "/dev/c" like "C:": the *current folder* of drive C, not
 * its root ("/dev/c/" or "C:\").  People typing /dev/c mean the root,
 * so a bare /dev/x (also u:/dev/x, U:\dev\x) gets its trailing
 * separator.  Returns p itself when nothing needs changing.
 */
static __attribute__((unused)) const char *dev_root(const char *p)
{
	const char *q = p;
	char *r;
	size_t n;
	if ((q[0] == 'u' || q[0] == 'U') && q[1] == ':') q += 2;
	if (!((q[0] == '/' || q[0] == '\\') && !strncasecmp(q + 1, "dev", 3) &&
	      (q[4] == '/' || q[4] == '\\') &&
	      ((q[5] >= 'a' && q[5] <= 'z') || (q[5] >= 'A' && q[5] <= 'Z')) && q[6] == 0))
		return p;
	n = strlen(p);
	r = malloc(n + 2);
	if (!r) return p;
	memcpy(r, p, n);
	r[n] = q[4];                      /* the separator the path already uses */
	r[n + 1] = 0;
	return r;
}

#include "tosproc.h"            /* starting programs (MiNT or MagiC) */
#include "faststat.h"           /* stat() without MiNTLib's slow fallback */

/* apply dev_root() to every argument (call first thing in main) */
static __attribute__((unused)) void fix_dev_args(int argc, char **argv)
{
	int i;
	for (i = 1; i < argc; i++) argv[i] = (char *)dev_root(argv[i]);
}

#endif
