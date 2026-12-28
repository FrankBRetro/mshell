/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * nice - run a command with another nice value
 *   nice [-n N | -N] command [args...]
 *
 * 10 if no value is given.  20 only gets what the others leave over; below 0
 * goes before them.  renice changes a program that runs already.
 */
#define CMD_STACK 16384L
#include "common.h"
#include "tosproc.h"
#include <mintbind.h>

int main(int argc, char **argv)
{
	int i = 1, n = 10;
	const char *prog;
	long r;

	if (i < argc && argv[i][0] == '-') {
		const char *a = argv[i++] + 1;
		if (*a == 'n' && !*++a) a = i < argc ? argv[i++] : "";
		n = atoi(a);
		if (!((*a >= '0' && *a <= '9') || ((*a == '-' || *a == '+') && a[1] >= '0' && a[1] <= '9')) || n < -20 || n > 20) i = argc;
	}
	if (i >= argc) { fprintf(stderr, "usage: nice [-n N] command [args...]    (N from -20 to 20)\n"); return 2; }
	prog = find_exe(argv[i]);
	if (!prog) { fprintf(stderr, "nice: %s: command not found\n", argv[i]); return 127; }
	if (is_magic()) r = tp_spawn(0, prog, argv + i);        /* it has no nice values */
	else {
		Pnice(n);
		execv(prog, argv + i);
		r = -1;
	}
	if (r < 0) { fprintf(stderr, "nice: %s: cannot run\n", argv[i]); return 126; }
	return (int)r;
}
