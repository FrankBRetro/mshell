/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * renice - change the nice value of running processes
 *   renice [-n] NICE [-qr] [-p | -g] pid|name ...
 *
 * NICE goes from -20 (before all others) to 20 (only when nobody else wants
 * to run).  A process is named by its number or, as with killall, by its name.
 */
#include "common.h"
#include "procinfo.h"
#include <ctype.h>
#include <errno.h>
#ifdef __atarist__
#include <mintbind.h>
#else
#include <sys/resource.h>
#endif

static int f_quiet;

static int usage(void)
{
	fprintf(stderr, "usage: renice [-n] NICE [-qr] [-p | -g] pid|name ...\n"
	                "       NICE: -20 (first) to 20 (last), -r: that much more or less\n");
	return 2;
}

/* a whole number, with or without a sign */
static int number(const char *s, int *n)
{
	const char *d = *s == '-' || *s == '+' ? s + 1 : s;

	if (!isdigit((unsigned char)*d) || strlen(d) > 5) return 0;
	if (strspn(d, "0123456789") != strlen(d)) return 0;
	*n = atoi(*s == '+' ? s + 1 : s);
	return 1;
}

static int clamp(int n) { return n < -20 ? -20 : n > 20 ? 20 : n; }

/* the nice value of a process, changed by delta first; 0: there is an error */
static int change(int pid, int delta, int *now)
{
#ifdef __atarist__
	/* the kernel answers with the priority, which is the nice value turned round */
	long r = Prenice((short)pid, (short)delta);

	if (r < 0)
	{
		errno = r == -33 ? ESRCH : r == -36 ? EACCES : ENOSYS;
		return 0;
	}
	*now = -(short)r;
#else
	int cur;

	errno = 0;
	cur = getpriority(PRIO_PROCESS, pid);
	if (errno) return 0;
	if (delta && setpriority(PRIO_PROCESS, pid, cur + delta) < 0) return 0;
	*now = getpriority(PRIO_PROCESS, pid);
#endif
	return 1;
}

static int one(int pid, const char *name, int nice, int relative)
{
	int old, now;

	if (!change(pid, 0, &old)
	 || !change(pid, clamp(relative ? old + nice : nice) - old, &now))
	{
		fprintf(stderr, "renice: %d: %s\n", pid, errno == ESRCH ? "no such process" : strerror(errno));
		return 1;
	}
	if (!f_quiet) printf("%d (%s): nice %d, was %d\n", pid, name, now, old);
	return 0;
}

int main(int argc, char **argv)
{
	procinfo *p = 0;
	int i, k, n, nice = 0, have = 0, relative = 0, group = 0, r = 0, id, found, me = getpid();

	for (i = 1; i < argc; i++)
	{
		const char *a = argv[i];

		if (!strcmp(a, "-n"))
		{
			if (++i >= argc || !number(argv[i], &nice)) return usage();
			have = 1;
		}
		else if (!strcmp(a, "-p")) group = 0;
		else if (!strcmp(a, "-g")) group = 1;
		else if (!strcmp(a, "-r")) relative = 1;
		else if (!strcmp(a, "-q")) f_quiet = 1;
		else if (!have && number(a, &nice)) have = 1;           /* "renice -5 12" as well */
		else break;
	}
	if (!have || i >= argc || argv[i][0] == '-') return usage();

	n = proc_list(&p);
	for (; i < argc; i++)
	{
		if (!strcmp(argv[i], "-p") || !strcmp(argv[i], "-g"))   /* renice 10 -p 12 -g 14 */
		{
			group = argv[i][1] == 'g';
			continue;
		}
		found = 0;
		if (number(argv[i], &id))
		{
			for (k = 0; k < n; k++)
				if (p[k].pid > 0 && p[k].state != 'Z' && (group ? p[k].pgrp : p[k].pid) == id)
				{
					found++;
					r |= one(p[k].pid, p[k].name, nice, relative);
				}
		}
		else
			for (k = 0; k < n; k++)
				if (p[k].pid > 0 && p[k].pid != me && p[k].state != 'Z' && proc_named(argv[i], p[k].name))
				{
					found++;
					r |= one(p[k].pid, p[k].name, nice, relative);
				}
		if (!found)
		{
			fprintf(stderr, "renice: %s: no such %s\n", argv[i], group ? "process group" : "process");
			r = 1;
		}
	}
	free(p);
	fflush(stdout);
	return r;
}
