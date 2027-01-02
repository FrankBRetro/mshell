/*
 * MSH tools - Copyright (c) 2027 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vms/system.c - what the system is doing, in the words and columns of VMS: SHOW SYSTEM, PROCESS, CPU, MEMORY,
 * STATUS and DEVICES/FILES, and MONITOR.  The figures are those that SpriNT writes below U:\KERN; where a
 * kernel does not count something there is a 0, as before.  A page is 512 bytes, as on a VAX.
 */

enum { V_CPUS = 32, V_PROCS = 200 };

static long v_pages(long kb) { return kb > 0 ? kb * 2 : 0; }

static void v_cpu_time(unsigned long ticks, long hz, char *out)
{
	unsigned long cs = hz > 0 ? ticks / (unsigned long)hz * 100 + ticks % (unsigned long)hz * 100 / (unsigned long)hz : 0;
	sprintf(out, "%lu %02lu:%02lu:%02lu.%02lu", cs / 8640000UL, cs / 360000UL % 24, cs / 6000UL % 60, cs / 100UL % 60, cs % 100);
}

/* CUR: on a processor (its number follows, with more than one), COM: it wants one, LEF: waits for an event,
 * HIB: sleeps till it is woken, SUSP: stopped, MWAIT: has ended, and nobody has asked for the result */
static const char *v_state(const procinfo *p, char *to, int many)
{
	if (p->state == 'R') {
		if (p->cpu < 0) strcpy(to, "COM");
		else if (many) sprintf(to, "CUR %2d", p->cpu);
		else strcpy(to, "CUR");
	} else strcpy(to, p->state == 'D' ? "LEF" : p->state == 'S' ? "HIB" : p->state == 'T' ? "SUSP" : p->state == 'Z' ? "MWAIT" : "HIB");
	return to;
}

static void v_proc_name(const procinfo *p, char *to, int size)
{
	snprintf(to, size, "%s", p->name);
	v_upcase(to);
}

/* ---- SHOW SYSTEM ---- */

static void v_show_system(v_cmd *q)
{
	procinfo *p;
	sysinfo_t si;
	char t[40], up[40] = "", cpu[40], nm[40], st[12];
	int n = proc_list(&p), i, full = v_qon(q, "FULL"), many;
	long hz = proc_hz();
	procio io;
	cputime c[V_CPUS];

	sys_info(&si);
	many = cpu_times(c, V_CPUS) > 1;
	if (n > 0) n = proc_threads(&p, n, !v_qon(q, "MULTITHREAD"));
	v_timestr(time(0), t, 1);
	if (si.uptime >= 0) sprintf(up, "%ld %02ld:%02ld:%02ld", si.uptime / 86400, si.uptime / 3600 % 24, si.uptime / 60 % 60, si.uptime % 60);
	printf("%s on node %s  %s  Uptime  %s\n", v_sys_version(), v_node_name(), t, up);
	printf("  Pid    Process Name    State  Pri      I/O       CPU       Page flts  Pages\n");
	for (i = 0; i < n; i++) {
		int have = !p[i].tgid && proc_io(p[i].pid, &io);
		long kb = have ? io.mem + io.own : p[i].mem >= 0 ? (p[i].mem + 1023) / 1024 : 0;

		if (!have) memset(&io, 0, sizeof io);
		v_proc_name(&p[i], nm, sizeof nm);
		v_cpu_time(p[i].have_ticks ? p[i].ticks : 0, hz, cpu);
		printf("%08X %-15.15s %-6s%4d %8lu %16s %8d %7ld%s\n", (unsigned)p[i].pid, nm, v_state(&p[i], st, many), p[i].pri,
		       io.reads + io.writes, cpu, 0, v_pages(kb), p[i].nthr || p[i].tgid ? " M" : "");
		if (full && !p[i].tgid) printf("         [%s]  %s%s%s%s\n", v_user_name(), have ? io.cpu : "", have && io.own ? "  64-bit " : "",
			have && *io.waits && strcmp(io.waits, "no") ? "  waits for " : "", have && strcmp(io.waits, "no") ? io.waits : "");
	}
	if (n >= 0) free(p);
}

/* ---- SHOW PROCESS [name] [/IDENTIFICATION=pid] [/ACCOUNTING] [/MEMORY] [/ALL] ---- */

static void v_show_process(v_cmd *q)
{
	const char *id = v_qval(q, "IDENTIFICATION");
	procinfo *p;
	procio io;
	char t[40], d[500], nm[40], cpu[40];
	int n = proc_list(&p), i, me = (int)getpid(), want = id ? (int)strtol(id, 0, 16) : me, have, all = v_qon(q, "ALL");

	if (n > 0) n = proc_threads(&p, n, 1);
	for (i = 0; i < n; i++) {
		if (q->np && !id) {
			v_proc_name(&p[i], nm, sizeof nm);
			if (!strcasecmp(nm, v_p(q, 0))) break;
		} else if (p[i].pid == want) break;
	}
	if (i >= n && (id || q->np)) {
		v_msg("SYSTEM", 'W', "NONEXPR", "nonexistent process");
		if (n >= 0) free(p);
		return;
	}
	if (i < n) want = p[i].pid;
	have = proc_io(want, &io);
	if (want == me) snprintf(nm, sizeof nm, "%s", v_procname[0] ? v_procname : v_user_name());
	else v_proc_name(&p[i], nm, sizeof nm);
	v_timestr(time(0), t, 1);
	printf("\n%s   User: %-12s     Process ID:   %08X\n", t, v_user_name(), (unsigned)want);
	printf("%26sNode: %-12s     Process name: \"%s\"\n\n", "", v_node_name(), nm);
	if (!v_qon(q, "ACCOUNTING") && !v_qon(q, "MEMORY")) {
		if (want == me) printf("Terminal:           TTA0:\n");
		printf("User Identifier:    [%s]\n", v_user_name());
		printf("Base priority:      %d\n", i < n && want != me ? p[i].pri : 4);
		if (want == me) {
			v_vms_cwd(d, sizeof d);
			printf("Default file spec:  %s\n", d);
		}
		if (have) printf("Image architecture: %s\n", io.cpu);
		printf("Number of Kthreads: %d\n", have && io.threads > 0 ? io.threads : 1);
		if (want == me) printf("\nDevices allocated:  TTA0:\n");
	}
	if (all || v_qon(q, "ACCOUNTING")) {
		v_cpu_time(i < n && p[i].have_ticks ? p[i].ticks : 0, proc_hz(), cpu);
		printf("\nAccounting information:\n");
		printf(" Buffered I/O count: %10lu  Peak working set size: %10ld\n", io.reads + io.writes, v_pages(io.peak));
		printf(" Direct I/O count:   %10d  Peak virtual size:     %10ld\n", 0, v_pages(io.peak + io.own));
		printf(" Page faults:        %10d  Open files:            %10d\n", 0, io.files);
		printf(" Kbytes read:        %10lu  Kbytes written:        %10lu\n", io.rd, io.wr);
		if (io.net_in || io.net_out) printf(" Kbytes received:    %10lu  Kbytes sent:           %10lu\n", io.net_in, io.net_out);
		printf(" Elapsed CPU time:   %s\n", cpu);
	}
	if (all || v_qon(q, "MEMORY")) {
		printf("\nProcess Dynamic Memory Usage (pages):\n");
		printf("  32-bit memory      %10ld\n", have ? v_pages(io.mem) : i < n ? v_pages((p[i].mem + 1023) / 1024) : 0);
		if (io.own) printf("  64-bit memory      %10ld\n", v_pages(io.own));
	}
	putchar('\n');
	if (n >= 0) free(p);
}

/* ---- SHOW CPU [/FULL] ---- */

static void v_show_processors(v_cmd *q)
{
	cputime c[V_CPUS];
	char name[100];
	long mhz = 0, bits = 0, hz = proc_hz();
	int n = cpu_times(c, V_CPUS), i, k, have = cpu_model(name, sizeof name, &mhz, &bits), m;
	procinfo *p;

	if (!have) strcpy(name, "Atari with a 680x0 processor");
	printf("\nSystem: %s, %s\n\n", v_node_name(), name);
	if (n < 1) { printf("Primary CPU     = 0\nActive CPUs:      0\n"); return; }
	printf("SMP execlet     = %s\n", n > 1 ? "Enabled" : "Disabled");
	if (bits) printf("Word length     = %ld bits\n", bits);
	if (mhz) printf("CPU clock       = %ld MHz\n", mhz);
	printf("Primary CPU     = 0\nPage size       = 512\n\nActive CPUs:    ");
	for (i = 0; i < n; i++) printf(" %d", i);
	printf("\nConfigured CPUs:");
	for (i = 0; i < n; i++) printf(" %d", i);
	printf("\n");
	if (!v_qon(q, "FULL")) return;
	m = proc_list(&p);
	if (m > 0) m = proc_threads(&p, m, 0);
	for (i = 0; i < n; i++) {
		char u[40], s[40], d[40];

		v_cpu_time(c[i].user, hz, u); v_cpu_time(c[i].sys, hz, s); v_cpu_time(c[i].idle, hz, d);
		for (k = 0; k < m && !(p[k].state == 'R' && p[k].cpu == i); k++) ;
		printf("\nCPU %-2d   State: RUN                CPUDB: 00000000\n", i);
		if (k < m) {
			char nm[40];
			v_proc_name(&p[k], nm, sizeof nm);
			printf("         Process: %-16s  PID: %08X\n", nm, (unsigned)p[k].pid);
		} else printf("         Process: *None*\n");
		printf("         User mode:   %16s\n         Kernel mode: %16s\n         Idle:        %16s\n", u, s, d);
	}
	if (m >= 0) free(p);
}

/* ---- SHOW MEMORY ---- */

static void v_memory_line(const char *what, long all, long left)
{
	char s[48];

	if (all >= 1048576L) sprintf(s, "%s (%ld.%02ldGB)", what, all / 1048576L, all % 1048576L * 100 / 1048576L);
	else sprintf(s, "%s (%ld.%02ldMB)", what, all / 1024, all % 1024 * 100 / 1024);
	printf("  %-28s%10ld  %10ld  %10ld\n", s, v_pages(all), v_pages(left), v_pages(left >= 0 ? all - left : 0));
}

static void v_show_memory(void)
{
	sysinfo_t si;
	char t[40];

	sys_info(&si);
	v_timestr(time(0), t, 1);
	printf("              System Memory Resources on %s\n\n", t);
	printf("Physical Memory Usage (pages):     Total        Free      In Use\n");
	if (si.mem_total > 0) v_memory_line(si.total64 > 0 ? "32-bit Programs" : "Main Memory", si.mem_total, si.mem_free);
	if (si.total64 > 0) v_memory_line("64-bit Programs", si.total64, si.free64);
	printf("\nLargest Free Block (pages):\n");
	if (si.st_free >= 0) printf("  ST RAM                      %10s  %10ld\n", "", v_pages(si.st_free));
	if (si.alt_free > 0) printf("  Alternate RAM               %10s  %10ld\n", "", v_pages(si.alt_free));
}

/* ---- SHOW STATUS: this process ---- */

static void v_show_status(void)
{
	char t[40], cpu[40];
	procinfo *p;
	procio io;
	int n = proc_list(&p), i, me = (int)getpid();

	proc_io(me, &io);
	for (i = 0; i < n && p[i].pid != me; i++) ;
	v_cpu_time(i < n && p[i].have_ticks ? p[i].ticks : 0, proc_hz(), cpu);
	v_timestr(time(0), t, 1);
	printf("Status on %s   Elapsed CPU :  %s\n", t, cpu);
	printf("Buff. I/O : %8lu    Cur. ws. : %8ld    Open files : %8d\n", io.reads + io.writes, v_pages(io.mem), io.files);
	printf("Dir. I/O :  %8d    Phys. Mem. : %6ld    Page Faults : %7d\n", 0, v_pages(io.mem + io.own), 0);
	if (n >= 0) free(p);
}

/* ---- SHOW DEVICES/FILES [device]: which files are open, and in which process ---- */

static void v_show_files(v_cmd *q)
{
	static char b[8192];
	procinfo *p;
	char t[40], path[80], nm[40], vms[600];
	const char *dev = q->np ? v_p(q, 0) : "";
	int n = proc_list(&p), i, any = 0;

	v_timestr(time(0), t, 1);
	printf("Files accessed on device %s on %s\n\n", *dev ? dev : "*:", t);
	for (i = 0; i < n; i++) {
		char *s, *e;
#ifdef __MINT__
		sprintf(path, "u:\\kern\\%d\\fd", p[i].pid);
#else
		snprintf(path, sizeof path, "%.50s/%d/fd", getenv("KERNDIR") ? getenv("KERNDIR") : "/kern", p[i].pid);
#endif
		if (read_text(path, b, sizeof b) <= 0) continue;
		v_proc_name(&p[i], nm, sizeof nm);
		for (s = b; *s; s = e) {                /* "6 u file C:\LETTERS\TAM.RTF" */
			char *w = s;
			int k;
			for (e = s; *e && *e != '\n'; e++) ;
			if (*e) *e++ = 0;
			for (k = 0; k < 3 && w; k++) { w = strchr(w, ' '); if (w) w++; }
			if (!w || !strstr(s, " file ") || w[0] == 0 || w[1] != ':') continue;
			if (w[strlen(w) - 1] == '\r') w[strlen(w) - 1] = 0;
			if (*dev && toupper((unsigned char)*dev) != toupper((unsigned char)*w)) continue;
			if (!any++) printf("Process name      PID     File name\n");
			v_vms_spec(w, vms, sizeof vms);
			printf("%-15.15s %08X  %s\n", nm, (unsigned)p[i].pid, vms);
		}
	}
	if (!any) printf("%%SHOW-I-NOFILES, no open files, or this system does not tell which\n");
	if (n >= 0) free(p);
}

/* ---- MONITOR [PROCESSES/TOPCPU | MODES | IO | STATES | SYSTEM] [/INTERVAL=seconds] ---- */

typedef struct { double cur, sum, min, max; } v_rate;

static void v_mon_head(const char *what)
{
	char t[40];
	int w;

	v_timestr(time(0), t, 1);
	if (isatty(1)) fputs("\033H\033J", stdout);
	else putchar('\n');
	printf("%*s\n", 47, "VSH Monitor Utility");
	w = 38 + (int)strlen(what) / 2;
	printf("%*s\n", w, what);
	printf("%*s%s\n", 30, "on node ", v_node_name());
	printf("%*s\n\n", 49, t);
}

static void v_mon_rate(const char *name, v_rate *r, double v, int shots)
{
	r->cur = v;
	r->sum += v;
	if (shots == 1 || v < r->min) r->min = v;
	if (shots == 1 || v > r->max) r->max = v;
	printf(r->max < 100000 ? "    %-32s%10.2f %10.2f %10.2f %10.2f\n" : "    %-32s%10.0f %10.0f %10.0f %10.0f\n", name, r->cur, r->sum / shots, r->min, r->max);
}

static void v_mon_columns(void) { printf("%36s%10s %10s %10s %10s\n\n", "", "CUR", "AVE", "MIN", "MAX"); }

typedef struct { int pid; unsigned long ticks; } v_was;

static int c_monitor(v_cmd *c)
{
	static const char classes[] = "PROCESSES,MODES,IO,STATES,SYSTEM";
	const char *iv = v_qval(c, "INTERVAL");
	char kw[40] = "SYSTEM";
	int secs = iv ? atoi(iv) : 3, shots, i, k, live = isatty(1);
	static v_was was[V_PROCS];
	static v_rate rate[12];
	cputime c0[V_CPUS], c1[V_CPUS];
	int nwas = 0, n0, n1;
	unsigned long io0[4] = { 0, 0, 0, 0 };

	if (c->np && v_kw(classes, v_p(c, 0), kw, 0) <= 0) {
		v_msg("MONITOR", 'E', "IVCLASS", "unrecognized class - PROCESSES, MODES, IO, STATES or SYSTEM");
		return 0;
	}
	secs = secs < 1 ? 1 : secs;
	memset(rate, 0, sizeof rate);
	n0 = cpu_times(c0, V_CPUS);
	got_int = 0;
	for (shots = 0; !got_int; shots++) {            /* the first one is only to compare with; Control-C ends it, as on VMS */
		procinfo *p;
		sysinfo_t si;
		unsigned long io1[4] = { 0, 0, 0, 0 };
		double u = 0, s = 0, d = 0, sum, el;
		int n = proc_list(&p), st[6] = { 0, 0, 0, 0, 0, 0 };
		static v_was now[V_PROCS];
		static double share[V_PROCS];
		procio io;

		if (n < 0) { v_msg("MONITOR", 'E', "NOPROC", "the system does not tell which processes there are"); return 0; }
		n = proc_threads(&p, n, 1);
		n = n > V_PROCS ? V_PROCS : n;
		sys_info(&si);
		n1 = cpu_times(c1, V_CPUS);
		el = shots ? secs : 1;
		for (i = 0; i < n1 && i < n0; i++) {
			u += c1[i].user - c0[i].user; s += c1[i].sys - c0[i].sys; d += c1[i].idle - c0[i].idle;
		}
		sum = u + s + d > 0 ? u + s + d : 1;
		u = u * 100 * n1 / sum; s = s * 100 * n1 / sum; d = d * 100 * n1 / sum;         /* each processor has 100, as on VMS */
		for (i = 0; i < n; i++) {
			int w = p[i].state == 'R' ? p[i].cpu >= 0 ? 0 : 1 : p[i].state == 'D' ? 2 : p[i].state == 'T' ? 4 : p[i].state == 'Z' ? 5 : 3;

			st[w]++;
			now[i].pid = p[i].pid;
			now[i].ticks = p[i].have_ticks ? p[i].ticks : 0;
			for (k = 0; k < nwas && was[k].pid != p[i].pid; k++) ;
			share[i] = k < nwas && now[i].ticks >= was[k].ticks ? now[i].ticks - was[k].ticks : 0;
			share[i] = share[i] * 100 / (el * proc_hz());
			if ((*kw == 'I' || kw[1] == 'Y') && proc_io(p[i].pid, &io)) {
				io1[0] += io.reads; io1[1] += io.writes; io1[2] += io.rd + io.wr; io1[3] += io.net_in + io.net_out;
			}
		}
		if (shots) {
			if (*kw == 'P') {
				v_mon_head("TOP CPU TIME PROCESSES");
				printf("%30s0         25        50        75       100\n%30s+ - - - - + - - - - + - - - - + - - - - +\n", "", "");
				for (k = 0; k < 12 && k < n; k++) {
					int best = -1, bar;
					char nm[40];
					for (i = 0; i < n; i++) if (share[i] >= 0 && (best < 0 || share[i] > share[best])) best = i;
					if (best < 0) break;
					bar = share[best] > 100 ? 40 : (int)(share[best] * 40 / 100 + 0.5);
					v_proc_name(&p[best], nm, sizeof nm);
					printf("%08X %-15.15s %4.0f ", (unsigned)p[best].pid, nm, share[best]);
					while (bar-- > 0) putchar('*');
					putchar('\n');
					share[best] = -1;
				}
			} else if (*kw == 'M') {
				v_mon_head("TIME IN PROCESSOR MODES");
				if (n1 > 1) printf("%30s%d processors: %d %% in all\n", "", n1, n1 * 100);
				v_mon_columns();
				v_mon_rate("Kernel Mode", &rate[0], s, shots);
				v_mon_rate("User Mode", &rate[1], u, shots);
				v_mon_rate("Idle Time", &rate[2], d, shots);
			} else if (*kw == 'I') {
				v_mon_head("I/O SYSTEM STATISTICS");
				v_mon_columns();
				v_mon_rate("Read Rate (calls/s)", &rate[0], io1[0] >= io0[0] ? (io1[0] - io0[0]) / el : 0, shots);
				v_mon_rate("Write Rate (calls/s)", &rate[1], io1[1] >= io0[1] ? (io1[1] - io0[1]) / el : 0, shots);
				v_mon_rate("File Transfer Rate (Kbytes/s)", &rate[2], io1[2] >= io0[2] ? (io1[2] - io0[2]) / el : 0, shots);
				v_mon_rate("Network Rate (Kbytes/s)", &rate[3], io1[3] >= io0[3] ? (io1[3] - io0[3]) / el : 0, shots);
			} else if (!strcmp(kw, "STATES")) {
				static const char *const name[6] = { "Current Process", "Computable", "Local Event Flag Wait", "Hibernate", "Suspended", "Misc Resource Wait" };
				v_mon_head("PROCESS STATES");
				v_mon_columns();
				for (i = 0; i < 6; i++) v_mon_rate(name[i], &rate[i], st[i], shots);
			} else {
				v_mon_head("SYSTEM STATISTICS");
				v_mon_columns();
				v_mon_rate("CPU Busy", &rate[0], u + s, shots);
				v_mon_rate("Process Count", &rate[1], n, shots);
				v_mon_rate("Buffered I/O Rate (calls/s)", &rate[2], io1[0] + io1[1] >= io0[0] + io0[1] ? (io1[0] + io1[1] - io0[0] - io0[1]) / el : 0, shots);
				v_mon_rate(si.total64 > 0 ? "32-bit Free Pages" : "Free List Size (pages)", &rate[3], v_pages(si.mem_free), shots);
				if (si.total64 > 0) v_mon_rate("64-bit Free Pages", &rate[4], v_pages(si.free64), shots);
			}
			fflush(stdout);
		}
		memcpy(was, now, sizeof was); nwas = n;
		memcpy(c0, c1, sizeof c0); n0 = n1;
		memcpy(io0, io1, sizeof io0);
		free(p);
		if (!live && shots) break;              /* into a file: one picture */
		for (i = 0; i < secs && !got_int; i++) sleep(1);
	}
	got_int = 0;
	v_status = V_SUCCESS;
	return 0;
}
