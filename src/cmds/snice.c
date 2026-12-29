/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * snice - run a command in one of SpriNT's classes of priority
 *   snice low|normal|display|realtime command [args...]
 *
 * nice, with names instead of numbers.  Alone it lists the classes.
 */
#define CMD_STACK 16384L
#include "common.h"
#include "tosproc.h"
#include "classes.h"
#ifdef __atarist__
#include <mintbind.h>
#else
#include <sys/resource.h>
#endif

int main(int argc, char **argv)
{
	int cls, used;
	const char *prog;
	long r = -1;

	if (argc < 2) { printf("The classes, the most urgent one last:\n"); class_list(stdout); fflush(stdout); return 0; }
	cls = class_named(argc - 1, argv + 1, &used);
	if (cls < 0 || 1 + used >= argc)
	{
		fprintf(stderr, "usage: snice low|normal|display|realtime command [args...]\n");
		return 2;
	}
	argv += 1 + used;
	prog = find_exe(argv[0]);
	if (!prog) { fprintf(stderr, "snice: %s: command not found\n", argv[0]); return 127; }
	if (is_magic()) r = tp_spawn(0, prog, argv);            /* it has no classes */
	else
	{
#ifdef __atarist__
		short now = -(short)Prenice(Pgetpid(), 0);

		Prenice(Pgetpid(), class_tab[cls].nice - now);
#else
		setpriority(PRIO_PROCESS, 0, class_tab[cls].nice);
#endif
		execv(prog, argv);
	}
	if (r < 0) { fprintf(stderr, "snice: %s: cannot run\n", argv[0]); return 126; }
	return (int)r;
}
