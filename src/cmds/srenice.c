/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * srenice - put running programs into another one of SpriNT's classes of priority
 *   srenice [-q] low|normal|display|realtime pid|name ...
 *   srenice pid|name ...           in which one they are
 *
 * renice, with names instead of numbers.  A process goes there with all its threads,
 * as in TaskMan; the number of a thread (ps -T) means that one alone.
 */
#include "common.h"
#include "procinfo.h"
#include "classes.h"
#include <errno.h>
#ifdef __atarist__
#include "tosproc.h"
#include <mintbind.h>
#else
#include <sys/resource.h>
static int is_magic(void) { return 0; }
#endif

static int f_quiet;

/* the nice value of a process or thread, changed by delta first; 0: there is an error */
static int change(int pid, int delta, int *now)
{
#ifdef __atarist__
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

static int one(const procinfo *p, int cls)
{
	int old, now;

	if (!change(p->pid, 0, &old) || (cls >= 0 && !change(p->pid, class_tab[cls].nice - old, &now)))
	{
		if (p->tgid && errno == ESRCH) return 0;        /* a thread that has just ended */
		fprintf(stderr, "srenice: %d: %s\n", p->pid, errno == ESRCH ? "no such process" : strerror(errno));
		return 1;
	}
	if (cls < 0) printf("%d (%s): %s\n", p->pid, p->name, class_tab[class_of(old)].name);
	else if (!f_quiet && !p->tgid)
		printf("%d (%s): %s, was %s\n", p->pid, p->name, class_tab[class_of(now)].name, class_tab[class_of(old)].name);
	return 0;
}

static int usage(void)
{
	fprintf(stderr, "usage: srenice [-q] low|normal|display|realtime pid|name ...\n"
	                "       srenice pid|name ...        in which class it is\n");
	class_list(stderr);
	return 2;
}

int main(int argc, char **argv)
{
	procinfo *p = 0;
	int i = 1, k, n, r = 0, cls, used, me = getpid();

	if (i < argc && !strcmp(argv[i], "-q")) { f_quiet = 1; i++; }
	if (i >= argc) return usage();
	cls = class_named(argc - i, argv + i, &used);
	if (cls >= 0) i += used;
	if (i >= argc || argv[i][0] == '-') return usage();
	if (is_magic()) { fprintf(stderr, "srenice: MagiC has no priorities to change\n"); return 1; }

	n = proc_list(&p);
	n = proc_threads(&p, n, 0);
	for (; i < argc; i++)
	{
		int id = atoi(argv[i]), num = argv[i][strspn(argv[i], "0123456789")] == 0, found = 0;

		for (k = 0; k < n; k++)
		{
			if (p[k].pid <= 0 || p[k].state == 'Z') continue;
			if (num ? p[k].pid == id || p[k].tgid == id
			        : p[k].pid != me && p[k].tgid != me && proc_named(argv[i], p[k].name))
			{
				found++;
				r |= one(&p[k], cls);
			}
		}
		if (!found)
		{
			fprintf(stderr, "srenice: %s: no such process\n", argv[i]);
			r = 1;
		}
	}
	free(p);
	fflush(stdout);
	return r;
}
