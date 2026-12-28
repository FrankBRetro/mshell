/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * pstree - the processes as a tree, each below the one that started it
 *   pstree [-cpT] [pid]
 */
#include "common.h"
#include "procinfo.h"

#define DEEP 40

static procinfo *p;
static int n;
static int f_each, f_pids, f_nothreads;
static char *done;                              /* shown already */
static char stem[DEEP * 3 + 1];                 /* the lines at the left */

static void usage(void)
{
	fprintf(stderr, "usage: pstree [-cpT] [pid]\n");
	exit(2);
}

static int cmp(const void *a, const void *b)
{
	return ((const procinfo *)a)->pid - ((const procinfo *)b)->pid;
}

static int find(int pid)
{
	int i;

	for (i = 0; i < n; i++)
		if (p[i].pid == pid && !p[i].tgid) return i;
	return -1;
}

/* is i directly below k? */
static int below(int i, int k)
{
	if (i == k || done[i]) return 0;
	if (p[i].tgid) return p[i].tgid == p[k].pid && !p[k].tgid;
	return !p[k].tgid && p[i].have_parent && p[i].ppid == p[k].pid;
}

static int has_any(int k)
{
	int i;

	for (i = 0; i < n; i++)
		if (below(i, k)) return 1;
	return 0;
}

/* the next one like i below k, if both have nothing below them: 3*[name] */
static int another(int i, int k)
{
	int j;

	if (f_each || f_pids || has_any(i)) return -1;
	for (j = i + 1; j < n; j++)
		if (below(j, k) && !p[j].tgid == !p[i].tgid && !strcmp(p[i].name, p[j].name) && !has_any(j))
			return j;
	return -1;
}

static void show(int i, int times)
{
	const char *a = p[i].tgid ? "{" : "", *b = p[i].tgid ? "}" : "";

	if (times > 1) printf("%d*[%s%s%s]", times, a, p[i].name, b);
	else printf("%s%s%s", a, p[i].name, b);
	if (f_pids) printf("(%d)", p[i].pid);
	putchar('\n');
}

static void tree(int k, int deep)
{
	int i, j, next, times;

	for (i = 0; i < n && !below(i, k); i++) ;
	while (i < n) {
		done[i] = 1;
		for (times = 1, j = i; (j = another(j, k)) >= 0; times++) done[j] = 1;
		for (next = 0; next < n && !below(next, k); next++) ;
		printf("%s%s", stem, next < n ? "|-" : "`-");
		show(i, times);
		if (deep < DEEP) {
			strcpy(stem + deep * 3, next < n ? "|  " : "   ");
			tree(i, deep + 1);
			stem[deep * 3] = 0;
		}
		i = next;
	}
}

int main(int argc, char **argv)
{
	int i, root = -1;
	const char *o;

	for (i = 1; i < argc; i++) {
		if (argv[i][0] != '-') {
			if (!argv[i][0] || argv[i][strspn(argv[i], "0123456789")]) usage();
			root = atoi(argv[i]);
			continue;
		}
		for (o = argv[i] + 1; *o; o++)
			switch (*o) {
			case 'c': f_each = 1; break;
			case 'p': f_pids = 1; break;
			case 'T': f_nothreads = 1; break;
			default: usage();
			}
	}
	n = proc_list(&p);
	if (n < 0) {
		fprintf(stderr, "pstree: cannot read the process table (is this MiNT?)\n");
		return 1;
	}
	if (!f_nothreads) n = proc_threads(&p, n, 0);
	qsort(p, n, sizeof *p, cmp);
	if (!(done = calloc(n + 1, 1))) return 1;
	if (root >= 0) {
		i = find(root);
		if (i < 0) {
			fprintf(stderr, "pstree: no process %d\n", root);
			return 1;
		}
		done[i] = 1;
		show(i, 1);
		tree(i, 0);
		return 0;
	}
	for (i = 0; i < n; i++) {               /* those whose parent is gone, or unknown */
		if (done[i] || p[i].tgid) continue;
		if (p[i].have_parent && p[i].ppid != p[i].pid && find(p[i].ppid) >= 0) continue;
		done[i] = 1;
		show(i, 1);
		tree(i, 0);
	}
	return 0;
}
