/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * killall - end every process with a name
 *   killall [-SIGNAL | -s SIGNAL] [-qvw] name ...
 *   killall -l
 *
 * TOS keeps program names in capitals and cuts them to eight letters, so
 * case does not matter, "killall teapot.app" is the same as "killall
 * teapot", and a longer name is compared as far as the kernel has it.
 */
#include "common.h"
#include "procinfo.h"
#include <ctype.h>
#include <signal.h>

static const struct { const char *name; int sig; } signames[] =
{
	{ "HUP", SIGHUP }, { "INT", SIGINT }, { "QUIT", SIGQUIT }, { "ILL", SIGILL },
	{ "TRAP", SIGTRAP }, { "ABRT", SIGABRT }, { "FPE", SIGFPE }, { "KILL", SIGKILL },
	{ "BUS", SIGBUS }, { "SEGV", SIGSEGV }, { "PIPE", SIGPIPE }, { "ALRM", SIGALRM },
	{ "TERM", SIGTERM }, { "STOP", SIGSTOP }, { "TSTP", SIGTSTP }, { "CONT", SIGCONT },
	{ "CHLD", SIGCHLD }, { "TTIN", SIGTTIN }, { "TTOU", SIGTTOU }, { "USR1", SIGUSR1 },
	{ "USR2", SIGUSR2 },
	{ 0, 0 }
};

static int f_quiet, f_verbose, f_wait;

static int usage(void)
{
	fprintf(stderr, "usage: killall [-SIGNAL | -s SIGNAL] [-qvw] name ...\n"
	                "       killall -l\n");
	return 2;
}

static int sig_number(const char *s)
{
	int i;

	if (isdigit((unsigned char)*s))
	{
		i = atoi(s);
		while (isdigit((unsigned char)*s)) s++;
		return *s || i > 31 ? -1 : i;
	}
	if (!strncasecmp(s, "SIG", 3)) s += 3;
	for (i = 0; signames[i].name; i++)
		if (!strcasecmp(signames[i].name, s)) return signames[i].sig;
	return -1;
}

/* the length of a program's name without .PRG, .TOS, .TTP, .APP ... */
static size_t stem(const char *s)
{
	const char *dot = strrchr(s, '.');

	return dot && dot != s && strlen(dot) <= 4 ? (size_t)(dot - s) : strlen(s);
}

static int same(const char *want, const char *have)
{
	size_t w, h;

	want = base_name(want);
	have = base_name(have);
	w = stem(want);
	h = stem(have);
	if (h == 8 && w > 8) w = 8;             /* the kernel has no more of it */
	return w == h && w > 0 && !strncasecmp(want, have, w);
}

/* sends sig to all with that name (0: only counts them); returns how many there are */
static int all(const char *name, int sig, int *failed)
{
	procinfo *p = 0;
	int n = proc_list(&p), i, k = 0, me = getpid();

	for (i = 0; i < n; i++)
	{
		if (p[i].pid <= 0 || p[i].pid == me || p[i].state == 'Z' || !same(name, p[i].name)) continue;
		/* the shell that waits for us gets nothing: "killall msh" would end itself */
		if (p[i].pid == getppid()) continue;
		k++;
		if (!sig) continue;
		if (kill(p[i].pid, sig) < 0)
		{
			if (!f_quiet) fprintf(stderr, "killall: %s (%d): %s\n", p[i].name, p[i].pid, strerror(errno));
			*failed = 1;
		}
		else if (f_verbose) printf("%s (%d): signal %d sent\n", p[i].name, p[i].pid, sig);
	}
	free(p);
	return k;
}

int main(int argc, char **argv)
{
	int i, k, n, sig = SIGTERM, r = 0;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
	{
		const char *a = argv[i] + 1;

		if (!strcmp(a, "-"))
		{
			i++;
			break;
		}
		if (!strcmp(a, "l"))
		{
			for (k = 0; signames[k].name; k++)
				printf("%2d) SIG%-6s%s", signames[k].sig, signames[k].name, k % 4 == 3 ? "\n" : "  ");
			if (k % 4) printf("\n");
			return 0;
		}
		if (!strcmp(a, "s"))
		{
			if (i + 1 >= argc) return usage();
			a = argv[++i];
		}
		else if (strspn(a, "qvw") == strlen(a))
		{
			f_quiet |= strchr(a, 'q') != 0;
			f_verbose |= strchr(a, 'v') != 0;
			f_wait |= strchr(a, 'w') != 0;
			continue;
		}
		sig = sig_number(a);
		if (sig < 0)
		{
			fprintf(stderr, "killall: %s: unknown signal\n", a);
			return usage();
		}
	}
	if (i >= argc) return usage();
	for (; i < argc; i++)
	{
		n = all(argv[i], sig, &r);
		if (!n)
		{
			if (!f_quiet) fprintf(stderr, "killall: %s: no process found\n", argv[i]);
			r = 1;
			continue;
		}
		/* ten seconds at most: a program may ask its user something first */
		for (k = 0; f_wait && sig && k < 10 && all(argv[i], 0, &n); k++) sleep(1);
	}
	fflush(stdout);
	return r;
}
