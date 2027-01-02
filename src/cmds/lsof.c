/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * lsof - which files are open, and in which program
 *   lsof [-at] [-c name] [-p pid[,pid]...] [file | folder | drive:] ...
 *
 * SpriNT writes what a process has open to U:\KERN\<pid>\fd, a line for each:
 *   exe r file C:\APPS\EDWORD\EDWORD.PRG
 *   6 u file C:\LETTERS\TAM.RTF
 * MiNT and MultiTOS keep that to themselves.  Without names everything is shown;
 * with names only what is that file, or is in that folder or on that drive.
 * lsof itself is left out, and so are the handles -1 to -5, which every program has: -a.
 */
#include "common.h"
#include "procinfo.h"
#include <ctype.h>

#define MAXNAMES 16
#define BUF      8192

static char want[MAXNAMES][300];
static int nwant;

#ifdef __MINT__
#include "dospath.h"
#define SEP '\\'
#define WHERE "u:\\kern\\%d\\fd"

static int read_fds(int pid, char *buf, int max)
{
	char path[40];
	sprintf(path, WHERE, pid);
	return read_text(path, buf, max);
}

#else                                   /* to test it on a Linux machine */
#include <dirent.h>
#define SEP '/'

static void whole(const char *name, char *out, int max)
{
	char *r = realpath(name, 0);
	snprintf(out, max, "%s", r ? r : name);
	free(r);
}

static int read_fds(int pid, char *buf, int max)
{
	char path[64], to[300];
	struct dirent *e;
	DIR *d;
	int n = 0, l, i;
	for (i = 0; i < 2; i++) {
		sprintf(path, "/proc/%d/%s", pid, i ? "cwd" : "exe");
		if ((l = readlink(path, to, sizeof to - 1)) < 0) continue;
		to[l] = 0;
		n += snprintf(buf + n, max - n, "%s r %s %s\n", i ? "cwd" : "exe", i ? "dir" : "file", to);
	}
	sprintf(path, "/proc/%d/fd", pid);
	if (!(d = opendir(path))) return -1;
	while ((e = readdir(d)) && n < max - 400) {
		if (!isdigit((unsigned char)e->d_name[0])) continue;
		snprintf(path, sizeof path, "/proc/%d/fd/%.10s", pid, e->d_name);
		if ((l = readlink(path, to, sizeof to - 1)) < 0) continue;
		to[l] = 0;
		n += snprintf(buf + n, max - n, "%s u file %s\n", e->d_name, to);
	}
	closedir(d);
	return n;
}
#endif

/* is it what was asked for: the file itself, or something in that folder or on that drive? */
static int wanted(const char *name)
{
	int i, n;
	if (!nwant) return 1;
	for (i = 0; i < nwant; i++) {
		n = strlen(want[i]);
		if (!strncasecmp(name, want[i], n) && (!name[n] || name[n] == SEP || want[i][n - 1] == SEP)) return 1;
	}
	return 0;
}

static int in_list(const char *list, int pid)
{
	while (*list) {
		if (atoi(list) == pid) return 1;
		while (*list && *list != ',') list++;
		if (*list) list++;
	}
	return 0;
}

static int usage(void)
{
	fprintf(stderr, "usage: lsof [-at] [-c name] [-p pid[,pid]...] [file | folder | drive:] ...\n");
	return 2;
}

int main(int argc, char **argv)
{
	static char buf[BUF];
	const char *prog = 0, *pids = 0;
	procinfo *p = 0;
	int i, n, terse = 0, all = 0, me = getpid(), told = 0, found = 0, head = 0;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "-t")) terse = 1;
		else if (!strcmp(argv[i], "-a")) all = 1;
		else if (!strcmp(argv[i], "-at") || !strcmp(argv[i], "-ta")) terse = all = 1;
		else if (!strcmp(argv[i], "-c") && i + 1 < argc) prog = argv[++i];
		else if (!strcmp(argv[i], "-p") && i + 1 < argc && isdigit((unsigned char)argv[i + 1][0])) pids = argv[++i];
		else return usage();
	}
	for (; i < argc; i++) {
		if (nwant == MAXNAMES) { fprintf(stderr, "lsof: at most %d names\n", MAXNAMES); return 2; }
		whole(argv[i], want[nwant++], sizeof want[0]);
	}
	n = proc_list(&p);
	if (n < 0) { fprintf(stderr, "lsof: no processes to see: this needs SpriNT\n"); return 1; }
	for (i = 0; i < n; i++) {
		char *l, *end;
		if (prog && !proc_named(prog, p[i].name)) continue;
		if (pids && !in_list(pids, p[i].pid)) continue;
		if (p[i].pid == me && !all) continue;
		if (read_fds(p[i].pid, buf, sizeof buf) < 0) continue;  /* or it has ended */
		told = 1;
		for (l = buf; *l; l = end) {
			char *fd = l, *mode, *type, *name;
			end = strchr(l, '\n');
			if (end) *end++ = 0;
			else end = l + strlen(l);
			if (!(mode = strchr(fd, ' '))) continue;
			*mode++ = 0;
			if (!(type = strchr(mode, ' '))) continue;
			*type++ = 0;
			if (!(name = strchr(type, ' '))) continue;
			*name++ = 0;
			if (fd[0] == '-' && !all && !nwant) continue;
			if (!wanted(name)) continue;
			found = 1;
			if (terse) { printf("%d\n", p[i].pid); break; }
			if (!head++) printf("%-9s%5s %5s  %-6s %s\n", "COMMAND", "PID", "FD", "TYPE", "NAME");
			printf("%-9.9s%5d %4s%c  %-6s %s\n", p[i].name, p[i].pid, fd, isalpha((unsigned char)fd[0]) ? ' ' : mode[0], type, name);
		}
	}
	if (!told && !pids && !prog) {
		fprintf(stderr, "lsof: this kernel does not tell which files are open: SpriNT 1.1 does\n");
		return 1;
	}
	return found ? 0 : 1;
}
