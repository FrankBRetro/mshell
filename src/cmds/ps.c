/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * ps - report process status
 *   ps [-fliTw] [-p pid[,pid...]]
 *   -i: what each has read and written, and what it waits for (SpriNTtoMac)
 */
#include "common.h"
#include "procinfo.h"
#ifdef HOST_KERNEL
#include "meminfo.h"
#endif /* HOST_KERNEL */

#ifndef HOST_KERNEL
static int f_long, f_full, f_wide, f_threads, f_io;
#else /* HOST_KERNEL */
static int f_long, f_full, f_wide, f_threads, f_io, f_mem;
#endif /* HOST_KERNEL */
static int *only;
static int n_only;

static int cmp_pid(const void *a, const void *b)
{
	return ((const procinfo *)a)->pid - ((const procinfo *)b)->pid;
}

static void fmt_time(unsigned long ticks, int have, char *out)
{
	unsigned long s;
	if (!have) { strcpy(out, "-"); return; }
	s = ticks / proc_hz();
	if (s >= 3600) sprintf(out, "%lu:%02lu:%02lu", s / 3600, (s / 60) % 60, s % 60);
	else sprintf(out, "%lu:%02lu", s / 60, s % 60);
}

static void fmt_mem(long m, char *out)
{
	if (m < 0) strcpy(out, "-");
	else if (m < 10L * 1024 * 1024) sprintf(out, "%ldK", (m + 1023) / 1024);
	else sprintf(out, "%ldM", (m + 512L * 1024) / (1024L * 1024));
}

/* a process, then its threads */
static int cmp_thread(const void *a, const void *b)
{
	const procinfo *x = a, *y = b;
	int ox = x->tgid ? x->tgid : x->pid, oy = y->tgid ? y->tgid : y->pid;

	if (ox != oy) return ox - oy;
	if (!x->tgid != !y->tgid) return x->tgid ? 1 : -1;
	return x->pid - y->pid;
}

/* -T: every process and its threads, and what each took of the processors
 * while we looked, for a second */
static int threads(int width)
{
	procinfo *p, *q;
	int n, m, i, k;
	double total = 0;

	n = proc_list(&p);
	if (n < 0) return -1;
	n = proc_threads(&p, n, 0);
	sleep(1);
	m = proc_list(&q);
	if (m < 0) return -1;
	m = proc_threads(&q, m, 0);
	qsort(q, m, sizeof *q, cmp_thread);
	for (i = 0; i < m; i++) {               /* .have_ticks: how many in that second */
		for (k = 0; k < n && p[k].pid != q[i].pid; k++) ;
		q[i].have_ticks = k < n && q[i].ticks > p[k].ticks ? (int)(q[i].ticks - p[k].ticks) : 0;
		total += q[i].have_ticks;
	}
	if (total < 1) total = 1;
	printf("  PID   TID S  NI  %%CPU     TIME COMMAND\n");
	for (i = 0; i < m; i++) {
		char line[512], tm[32];
		int pid = q[i].tgid ? q[i].tgid : q[i].pid;

		if (n_only) {
			for (k = 0; k < n_only && only[k] != pid; k++) ;
			if (k == n_only) continue;
		}
		fmt_time(q[i].ticks, 1, tm);
		k = snprintf(line, sizeof line, "%5d %5d %c %3d %5.1f %8s %s%s", pid, q[i].pid, q[i].state,
		             q[i].nice, 100.0 * q[i].have_ticks / total, tm, q[i].tgid ? "  " : "",
		             !q[i].tgid && f_full && q[i].cmdline[0] ? q[i].cmdline : q[i].name);
		if (k > width - 1 && width > 1) line[width - 1] = 0;
		puts(line);
	}
	return 0;
}

/* -i: U:\\KERN\\<pid>\\IO, lines such as "Read:  12 kB". Only a kernel on a fast machine counts that. */
static const char *io_value(const char *b, const char *word, char *to, int size)
{
	const char *s = strstr(b, word);
	int n = 0;

	if (s) {
		for (s += strlen(word); *s == ' ' || *s == '\t'; s++) ;
		while (s[n] && s[n] != '\n' && s[n] != '\r' && n < size - 1) { to[n] = s[n]; n++; }
	}
	to[n] = 0;
	return to;
}

static int files_used(procinfo *p, int n, int width)
{
	int i, k, any = 0;

	for (i = 0; i < n; i++) {
		char path[48], b[600], line[700], cpu[12], wait[32], f[8];
		long v[4];
		static const char *const word[4] = { "Read:", "Written:", "NetIn:", "NetOut:" };

		if (n_only) {
			for (k = 0; k < n_only && only[k] != p[i].pid; k++) ;
			if (k == n_only) continue;
		}
#ifdef __MINT__
		sprintf(path, "U:\\KERN\\%d\\IO", p[i].pid);
#else
		sprintf(path, "/kern/%d/io", p[i].pid);
#endif
		if (read_text(path, b, sizeof b) <= 0) continue;
		if (!any++) printf("  PID CPU       READ  WRITTEN   NET IN  NET OUT FILES WAITS FOR            COMMAND\n");
		for (k = 0; k < 4; k++) v[k] = atol(io_value(b, word[k], wait, sizeof wait));
		io_value(b, "Cpu:", cpu, sizeof cpu);
		io_value(b, "Files:", f, sizeof f);
		io_value(b, "Waits:", wait, sizeof wait);
		if (!strcmp(wait, "no")) strcpy(wait, "- (runs)");
		k = snprintf(line, sizeof line, "%5d %-6s %7ldK %7ldK %7ldK %7ldK %5s %-20s %s", p[i].pid, cpu,
		             v[0], v[1], v[2], v[3], f, wait, f_full && p[i].cmdline[0] ? p[i].cmdline : p[i].name);
		if (k > width - 1 && width > 1) line[width - 1] = 0;
		puts(line);
	}
	if (!any) {
		fprintf(stderr, "ps: this system does not count what its programs read and write\n");
		return 1;
	}
	return 0;
}

#ifdef HOST_KERNEL
/* -m: the memory of each, and what a 64-bit program has beside the machine's.  Where the kernel does not say: one figure */
static int memory_used(procinfo *p, int n, int width)
{
	int i, k, two;
	memkb m;

	two = mem_kb(&m) && m.all64 > 0;
	printf(two ? "  PID CPU      32-BIT    64-BIT COMMAND\n" : "  PID CPU      MEMORY COMMAND\n");
	for (i = 0; i < n; i++) {
		char path[48], b[600], line[700], cpu[12] = "-";
		long own = 0, kb = p[i].mem < 0 ? -1 : (p[i].mem + 1023) / 1024;

		if (n_only) {
			for (k = 0; k < n_only && only[k] != p[i].pid; k++) ;
			if (k == n_only) continue;
		}
#ifdef __MINT__
		sprintf(path, "U:\\KERN\\%d\\IO", p[i].pid);
#else
		sprintf(path, "/kern/%d/io", p[i].pid);
#endif
		if (read_text(path, b, sizeof b) > 0) {
			io_value(b, "Cpu:", cpu, sizeof cpu);
			own = mem_word(b, "Native:");
			if (mem_word(b, "Mem:") >= 0) kb = mem_word(b, "Mem:");
		}
		k = snprintf(line, sizeof line, "%5d %-6s ", p[i].pid, *cpu ? cpu : "-");
		k += kb < 0 ? sprintf(line + k, "%8s ", "-") : sprintf(line + k, "%7ldK ", kb);
		if (two) k += own > 0 ? sprintf(line + k, " %7ldK ", own) : sprintf(line + k, " %8s ", "-");
		k += snprintf(line + k, sizeof line - k, "%s", f_full && p[i].cmdline[0] ? p[i].cmdline : p[i].name);
		if (k > width - 1 && width > 1) line[width - 1] = 0;
		puts(line);
	}
	return 0;
}

#endif /* HOST_KERNEL */
static void usage(void)
{
#ifndef HOST_KERNEL
	fprintf(stderr, "usage: ps [-filTw] [-p pid[,pid...]]\n");
#else /* HOST_KERNEL */
	fprintf(stderr, "usage: ps [-filmTw] [-p pid[,pid...]]\n");
#endif /* HOST_KERNEL */
	exit(2);
}

static void add_pids(const char *s)
{
	char *copy = strdup(s), *t;
	for (t = strtok(copy, ", "); t; t = strtok(0, ", ")) {
		only = realloc(only, (n_only + 1) * sizeof(int));
		only[n_only++] = atoi(t);
	}
	free(copy);
}

int main(int argc, char **argv)
{
	procinfo *p;
	int n, i, k, width;

	for (i = 1; i < argc; i++) {
		const char *o;
		if (argv[i][0] != '-') {
			/* "ps 12" is accepted as "ps -p 12" */
			add_pids(argv[i]);
			continue;
		}
		if (!strcmp(argv[i], "--help")) usage();
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'l': f_long = 1; break;
			case 'f': f_full = 1; break;
			case 'w': f_wide = 1; break;
			case 'T': f_threads = 1; break;
			case 'i': f_io = 1; break;
#ifdef HOST_KERNEL
			case 'm': f_mem = 1; break;
#endif /* HOST_KERNEL */
			case 'e': case 'A': case 'a': case 'x': break;   /* always all */
			case 'p':
				if (o[1]) { add_pids(o + 1); o += strlen(o) - 1; }
				else if (i + 1 < argc) add_pids(argv[++i]);
				else usage();
				break;
			default: fprintf(stderr, "ps: unknown option -%c\n", *o); usage();
			}
		}
	}

	width = (f_wide || !isatty(1)) ? 10000 : term_size(1, 0);
	n = f_threads ? threads(width) : proc_list(&p);
	if (n < 0) {
		fprintf(stderr, "ps: cannot read the process table (is this MiNT?)\n");
		return 1;
	}
	if (f_threads) return 0;
	n = proc_threads(&p, n, 1);             /* the time of all its threads */
	qsort(p, n, sizeof *p, cmp_pid);

	if (f_io) return files_used(p, n, width);
#ifdef HOST_KERNEL
	if (f_mem) return memory_used(p, n, width);
#endif /* HOST_KERNEL */
	if (f_long) printf("  PID  PPID  PGRP S PRI  NI     TIME    MEM COMMAND\n");
	else printf("  PID  PPID S     TIME    MEM COMMAND\n");

	for (i = 0; i < n; i++) {
		char line[512], tm[32], mem[16], pp[12], pg[12];
		const char *cmd;
		int len;
		if (n_only) {
			for (k = 0; k < n_only && only[k] != p[i].pid; k++) ;
			if (k == n_only) continue;
		}
		fmt_time(p[i].ticks, p[i].have_ticks, tm);
		fmt_mem(p[i].mem, mem);
		if (p[i].have_parent) { sprintf(pp, "%d", p[i].ppid); sprintf(pg, "%d", p[i].pgrp); }
		else { strcpy(pp, "-"); strcpy(pg, "-"); }
		cmd = (f_full && p[i].cmdline[0]) ? p[i].cmdline : p[i].name;
		if (f_long) {
			char pri[12], ni[12];
			if (p[i].have_parent) { sprintf(pri, "%d", p[i].pri); sprintf(ni, "%d", p[i].nice); }
			else { strcpy(pri, "-"); strcpy(ni, "-"); }
			len = snprintf(line, sizeof line, "%5d %5s %5s %c %3s %3s %8s %6s %s",
			               p[i].pid, pp, pg, p[i].state, pri, ni, tm, mem, cmd);
		} else {
			len = snprintf(line, sizeof line, "%5d %5s %c %8s %6s %s",
			               p[i].pid, pp, p[i].state, tm, mem, cmd);
		}
		if (len > width - 1 && width > 1) line[width - 1] = 0;
		puts(line);
	}
	free(p);
	return 0;
}
