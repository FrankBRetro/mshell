/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * top - display processes, refreshing every few seconds
 *   top [-bH] [-d secs] [-n count] [-s cpu|mem|pid]
 *
 * Keys: q quit, space refresh now, c/m/p sort by CPU/memory/PID,
 *       H threads, 1 each processor, + / - change the delay.
 */
#include "common.h"
#include "procinfo.h"
#include <time.h>
#include <termios.h>
#include "suspend.h"
#include <sys/time.h>
#include <sys/types.h>

enum { SORT_CPU, SORT_MEM, SORT_PID };

static int sort_by = SORT_CPU;
static int threads;        /* -H: each thread has a row of its own */
#ifdef HOST_KERNEL
static int each_cpu;       /* 1: a line for each processor, as in Linux' top */
#endif /* HOST_KERNEL */
static int vt52;
static struct termios saved;
static int raw_on;
static int pipe_term;      /* MShell without a pseudo-terminal (MagiC, safe mode):
                            * the screen and the keys come through pipes */

typedef struct { int pid; unsigned long ticks; } sample;
static sample *prev;
static int nprev;

typedef struct { procinfo p; double cpu; } row;

static void clear_screen(void)
{
	fputs(vt52 ? "\033H\033J" : "\033[H\033[J", stdout);
}

static void clear_eol(void)
{
	fputs(vt52 ? "\033K" : "\033[K", stdout);
}

static void raw_mode(int on)
{
	if (on && !raw_on && isatty(0) && tcgetattr(0, &saved) == 0) {
		struct termios t = saved;
		t.c_lflag &= ~(ICANON | ECHO);
		t.c_cc[VMIN] = 1;
		t.c_cc[VTIME] = 0;
		tcsetattr(0, TCSANOW, &t);
		if (!pipe_term && can_suspend()) stop_key(0, 1);        /* ^Z comes as a key */
		raw_on = 1;
	} else if (!on && raw_on) {
		stop_key(0, 0);
		tcsetattr(0, TCSANOW, &saved);
		raw_on = 0;
	}
}

static void suspend(void)                       /* ^Z */
{
	fputs(vt52 ? "\033e" : "\033[?25h", stdout);
	raw_mode(0);
	stop_here();
	raw_mode(1);
	fputs(vt52 ? "\033f" : "\033[?25l", stdout);
	clear_screen();
}

static int cmp_rows(const void *a, const void *b)
{
	const row *x = a, *y = b;
	if (sort_by == SORT_CPU && x->cpu != y->cpu) return x->cpu < y->cpu ? 1 : -1;
	if (sort_by == SORT_MEM && x->p.mem != y->p.mem) return x->p.mem < y->p.mem ? 1 : -1;
	return x->p.pid - y->p.pid;
}

static unsigned long prev_ticks(int pid, int *found)
{
	int i;
	for (i = 0; i < nprev; i++) if (prev[i].pid == pid) { *found = 1; return prev[i].ticks; }
	*found = 0;
	return 0;
}

static void fmt_mem(long m, char *out)
{
	if (m < 0) strcpy(out, "-");
	else if (m < 10L * 1024 * 1024) sprintf(out, "%ldK", (m + 1023) / 1024);
	else sprintf(out, "%ldM", (m + 512L * 1024) / (1024L * 1024));
}

#ifdef HOST_KERNEL
static void fmt_kb(long k, char *out)
{
	if (k < 0) strcpy(out, "-");
	else if (k < 10L * 1024) sprintf(out, "%ldK", k);
	else sprintf(out, "%ldM", (k + 512) / 1024);
}

/* "%Cpu(s):  0.5 us,  1.5 sy, 98.0 id", since the last time; with key 1 for each of them.  How many lines */
static int show_cpus(int cols)
{
	static cputime was[32];
	static int nwas;
	cputime now[32];
	int n = cpu_times(now, 32), i, k, lines = 0;
	char s[120];

	if (n <= 0) return 0;
	for (i = 0; i < (each_cpu ? n : 1); i++) {
		double u = 0, y = 0, d = 0, all;

		for (k = each_cpu ? i : 0; k < (each_cpu ? i + 1 : n); k++) {
			int old = k < nwas;

			u += now[k].user - (old ? was[k].user : 0);
			y += now[k].sys - (old ? was[k].sys : 0);
			d += now[k].idle - (old ? was[k].idle : 0);
		}
		all = u + y + d;
		if (all <= 0) all = 1;
		if (each_cpu) sprintf(s, "%%Cpu%-2d :", i);
		else strcpy(s, "%Cpu(s):");
		sprintf(s + 8, " %5.1f us, %5.1f sy, %5.1f id", u * 100 / all, y * 100 / all, d * 100 / all);
		if (!each_cpu && n > 1) sprintf(s + strlen(s), ", %d processors", n);
		s[cols - 1 < (int)sizeof s ? cols - 1 : (int)sizeof s - 1] = 0;
		fputs(s, stdout); clear_eol(); putchar('\n');
		lines++;
	}
	memcpy(was, now, sizeof now);
	nwas = n;
	return lines;
}

#endif /* HOST_KERNEL */
static double now_secs(void)
{
	struct timeval tv;
	gettimeofday(&tv, 0);
	return tv.tv_sec + tv.tv_usec / 1e6;
}

static void show(int batch, double elapsed, int first)
{
	procinfo *p;
	row *r;
	sysinfo_t si;
	int n, i, k, nthr, rows, cols, kernel_idle = 0, nrun = 0, shown;
	unsigned long total_delta = 0;
	char line[512];
	time_t t = time(0);

	n = proc_list(&p);
	if (n < 0) { fprintf(stderr, "top: cannot read the process table\n"); exit(1); }
	n = proc_threads(&p, n, !threads);
	r = malloc((n + 1) * sizeof(row));

	/* CPU usage.  On MiNT the kernel (pid 0) owns the idle time, so each
	 * process' share of all ticks used is its share of the CPU.  Without a
	 * pid 0 we fall back to ticks per second of wall-clock time. */
	for (i = 0; i < n; i++) {
		int found;
		unsigned long pt = prev_ticks(p[i].pid, &found);
		r[i].p = p[i];
		r[i].cpu = (found && p[i].have_ticks && p[i].ticks >= pt) ? (double)(p[i].ticks - pt) : 0;
		total_delta += (unsigned long)r[i].cpu;
		if (p[i].pid == 0) kernel_idle = 1;
		if (p[i].state == 'R') nrun++;
	}
#ifdef HOST_KERNEL
	if (kernel_idle) {                      /* SpriNT counts idle time by itself: 100 % is one processor, as on Linux */
		cputime c;
		if (cpu_times(&c, 1) > 0) kernel_idle = 0;
	}
#endif /* HOST_KERNEL */
	for (i = 0; i < n; i++) {
		if (first) r[i].cpu = 0;
		else if (kernel_idle) r[i].cpu = total_delta ? 100.0 * r[i].cpu / total_delta : 0;
		else r[i].cpu = elapsed > 0 ? 100.0 * r[i].cpu / (proc_hz() * elapsed) : 0;
	}

	/* remember this sample */
	free(prev);
	prev = malloc((n + 1) * sizeof(sample));
	for (i = 0; i < n; i++) { prev[i].pid = p[i].pid; prev[i].ticks = p[i].ticks; }
	nprev = n;

	qsort(r, n, sizeof(row), cmp_rows);
	sys_info(&si);
	cols = term_size(1, &rows);
#ifndef HOST_KERNEL
	if (batch) rows = n + 6;
#else /* HOST_KERNEL */
	if (batch) rows = n + 6 + 32;
#endif /* HOST_KERNEL */

	if (!batch) clear_screen();
	{
		struct tm *tm = localtime(&t);
		char up[48] = "", ld[48] = "";
		if (si.uptime >= 0)
			sprintf(up, ", up %ldd %02ld:%02ld", si.uptime / 86400, (si.uptime / 3600) % 24, (si.uptime / 60) % 60);
		if (si.load[0] >= 0) sprintf(ld, ", load %.2f %.2f %.2f", si.load[0], si.load[1], si.load[2]);
		snprintf(line, sizeof line, "top - %02d:%02d:%02d%s%s", tm->tm_hour, tm->tm_min, tm->tm_sec, up, ld);
		line[cols - 1 < (int)sizeof line ? cols - 1 : (int)sizeof line - 1] = 0;
		fputs(line, stdout); clear_eol(); putchar('\n');
	}
	for (i = k = 0; i < n; i++) k += !p[i].tgid;
	for (i = nthr = 0; i < n; i++) if (!p[i].tgid) nthr += p[i].nthr;
	if (nthr) snprintf(line, sizeof line, "Tasks: %d total, %d more threads, %d running", k, nthr, nrun);
	else snprintf(line, sizeof line, "Tasks: %d total, %d running", k, nrun);
	fputs(line, stdout); clear_eol(); putchar('\n');
#ifdef HOST_KERNEL
	rows -= show_cpus(cols);
#endif /* HOST_KERNEL */
	{
		char a[16], b[16], c[16], d[16];
		line[0] = 0;
#ifndef HOST_KERNEL
		if (si.mem_total > 0) {
			fmt_mem(si.mem_total, a); fmt_mem(si.mem_free, b);
#else /* HOST_KERNEL */
		if (si.mem_total > 0 && si.total64 > 0) {       /* two kinds, as on SpriNTtoMac */
			fmt_kb(si.mem_total, a); fmt_kb(si.mem_free, b);
			fmt_kb(si.total64, c); fmt_kb(si.free64, d);
			snprintf(line, sizeof line, "Mem: 32-bit %s, %s free   64-bit %s, %s free", a, b, c, d);
		} else if (si.mem_total > 0) {
			fmt_kb(si.mem_total, a); fmt_kb(si.mem_free, b);
#endif /* HOST_KERNEL */
			snprintf(line, sizeof line, "Mem: %s total, %s free", a, b);
		}
#ifndef HOST_KERNEL
		if (si.st_free >= 0) {
#else /* HOST_KERNEL */
		if (si.st_free >= 0 && si.total64 <= 0) {
#endif /* HOST_KERNEL */
			size_t l = strlen(line);
#ifndef HOST_KERNEL
			fmt_mem(si.st_free, c); fmt_mem(si.alt_free, d);
#else /* HOST_KERNEL */
			fmt_kb(si.st_free, c); fmt_kb(si.alt_free, d);
#endif /* HOST_KERNEL */
			snprintf(line + l, sizeof line - l, "%sLargest free block: ST %s, Alt %s",
			         l ? "   " : "", c, d);
		}
		fputs(line, stdout); clear_eol(); putchar('\n');
	}
	clear_eol(); putchar('\n');
	if (!batch) fputs(vt52 ? "\033p" : "\033[7m", stdout);
	snprintf(line, sizeof line, threads ? "  TID   PID S  %%CPU    MEM     TIME COMMAND" : "  PID  PPID S  %%CPU    MEM     TIME COMMAND");
	{
		int l = strlen(line);
		while (l < cols - 1 && l < (int)sizeof line - 1) line[l++] = ' ';
		line[l] = 0;
	}
	fputs(line, stdout);
	if (!batch) fputs(vt52 ? "\033q" : "\033[0m", stdout);
	putchar('\n');

	shown = 0;
	for (i = 0; i < n && shown < rows - 6; i++, shown++) {
		char mem[16], tm[32], pp[12];
		unsigned long s = r[i].p.ticks / proc_hz();
		fmt_mem(r[i].p.mem, mem);
		if (r[i].p.have_ticks) sprintf(tm, "%lu:%02lu", s / 60, s % 60);
		else strcpy(tm, "-");
		if (threads) sprintf(pp, "%d", r[i].p.tgid ? r[i].p.tgid : r[i].p.pid);
		else if (r[i].p.have_parent) sprintf(pp, "%d", r[i].p.ppid); else strcpy(pp, "-");
		snprintf(line, sizeof line, "%5d %5s %c %5.1f %6s %8s %s", r[i].p.pid, pp, r[i].p.state,
		         r[i].cpu, mem, tm, r[i].p.name);
		if ((int)strlen(line) > cols - 1) line[cols - 1] = 0;
		fputs(line, stdout); clear_eol(); putchar('\n');
	}
	if (!batch) fputs(vt52 ? "\033J" : "\033[J", stdout);
	fflush(stdout);
	free(r);
	free(p);
}

/* wait up to secs for a key; returns the key or 0 */
static int wait_key(double secs)
{
#ifdef __MINT__
	if (pipe_term) {
		/* the keys come down a pipe: poll it (MagiC's Fselect only sleeps
		 * safely without handles) */
		long waited = 0, ms = (long)(secs * 1000);
		for (;;) {
			unsigned char c;
			if (Finstat(0) > 0 && read(0, &c, 1) == 1) return c;
			if (waited >= ms) return 0;
			Fselect(50, 0L, 0L, 0L);
			waited += 50;
		}
	}
#endif
{
	fd_set fds;
	struct timeval tv;
	unsigned char c;
	FD_ZERO(&fds);
	FD_SET(0, &fds);
	tv.tv_sec = (long)secs;
	tv.tv_usec = (long)((secs - (long)secs) * 1e6);
	if (select(1, &fds, 0, 0, &tv) > 0 && read(0, &c, 1) == 1) return c;
	return 0;
}
}

static void usage(void)
{
	fprintf(stderr, "usage: top [-bH] [-d secs] [-n count] [-s cpu|mem|pid]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	double delay = 2.0, last;
	int i, count = -1, batch = 0, iter = 0;
	const char *term = getenv("TERM");

#ifdef __MINT__
	vt52 = 1;
#endif
	if (term && !strncmp(term, "vt52", 4)) vt52 = 1;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-b")) batch = 1;
		else if (!strcmp(argv[i], "-H")) threads = 1;
		else if (!strcmp(argv[i], "-bH") || !strcmp(argv[i], "-Hb")) batch = threads = 1;
		else if (!strcmp(argv[i], "-d") && i + 1 < argc) delay = atof(argv[++i]);
		else if (!strcmp(argv[i], "-n") && i + 1 < argc) count = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-s") && i + 1 < argc) {
			i++;
			sort_by = argv[i][0] == 'm' ? SORT_MEM : argv[i][0] == 'p' ? SORT_PID : SORT_CPU;
		} else usage();
	}
	if (delay < 0.2) delay = 0.2;
	if (!isatty(1)) {
		/* not a terminal - unless it is MShell's pipe, which is one too */
		struct stat st;
		if (getenv("MSTERM") && fstat(1, &st) == 0 && S_ISFIFO(st.st_mode)
		    && fstat(0, &st) == 0 && S_ISFIFO(st.st_mode)) pipe_term = 1;
		else batch = 1;
	}
	if (!batch) {
		raw_mode(1);
		if (pipe_term) fputs("\033]777;raw\007", stdout);   /* MShell: send keys as typed */
		fputs(vt52 ? "\033f" : "\033[?25l", stdout);
	}

	/* first sample to have a baseline for %CPU */
	last = now_secs();
	show(batch, 0, 1);
	iter = 1;
	while (count < 0 || iter < count) {
		double el;
		int k = batch ? 0 : wait_key(delay);
		if (batch) {
			struct timeval tv;
			tv.tv_sec = (long)delay;
			tv.tv_usec = (long)((delay - (long)delay) * 1e6);
			select(0, 0, 0, 0, &tv);
		}
		if (k == 'q' || k == 'Q' || k == 3 || k == 4) break;
		if (k == 26 && !pipe_term && can_suspend()) suspend();
		if (k == 'c') sort_by = SORT_CPU;
		if (k == 'm') sort_by = SORT_MEM;
		if (k == 'p') sort_by = SORT_PID;
		if (k == 'H' || k == 'h') { threads = !threads; nprev = 0; }   /* other sums now */
#ifdef HOST_KERNEL
		if (k == '1') each_cpu = !each_cpu;
#endif /* HOST_KERNEL */
		if (k == '+') delay += 1;
		if (k == '-' && delay > 1) delay -= 1;
		el = now_secs() - last;
		last = now_secs();
		if (batch) putchar('\n');
		show(batch, el, 0);
		iter++;
	}
	if (!batch) {
		fputs(vt52 ? "\033e" : "\033[?25h", stdout);
		if (pipe_term) fputs("\033]777;cooked\007", stdout);
		fflush(stdout);
		raw_mode(0);
	}
	return 0;
}
