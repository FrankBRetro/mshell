/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * procinfo.c - process information for ps and top
 *
 * MiNT / MultiTOS:
 *   U:\PROC lists every process as NAME.PID; its size is the memory
 *   the process owns.  This exists in every MiNT, including MultiTOS.
 *   FreeMiNT additionally has U:\KERN\<pid>\STAT (Linux /proc style),
 *   which gives parent pid, state, priority and CPU time, and
 *   U:\KERN\LOADAVG, U:\KERN\UPTIME and U:\KERN\MEMINFO.
 *   Without U:\KERN (MultiTOS, MiNT 1.0x), Fcntl(PPROCADDR) on the
 *   U:\PROC entry gives the kernel's process record: its first fields
 *   (pid, ppid, pgrp, pri, wait_q, systime, usrtime) have had the same
 *   layout since MiNT 1.08 (TaskMan reads them the same way).
 *   MagiC has neither: MCPU.PRG gives the CPU times there.
 *
 * Other systems (used to test the code on a development host) read /proc.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include "procinfo.h"
#ifdef HOST_KERNEL
#include "meminfo.h"
#endif /* HOST_KERNEL */

#ifdef __MINT__
#include <osbind.h>
#include <mintbind.h>

static long read_hz200(void) { return *(volatile long *)0x4baL; }

/* MagiC keeps no CPU times; MCPU.PRG (src/cpu) samples them and
 * publishes them in the 'MCPU' cookie */
#include "mcpu.h"
static long mcpu_ptr;
static long mcpu_find(void)
{
	long *jar = *(long **)0x5a0L;
	if (jar) for (; jar[0]; jar += 2) if (jar[0] == MCPU_COOKIE) { mcpu_ptr = jar[1]; return 1; }
	return 0;
}

static struct mcpu *mcpu_get(void)
{
	static int tried;
	if (!tried) { tried = 1; Supexec(mcpu_find); }
	if (mcpu_ptr && ((struct mcpu *)mcpu_ptr)->magic == MCPU_COOKIE) return (struct mcpu *)mcpu_ptr;
	return 0;
}

/* fill in the CPU times MCPU counted, and the idle time as process 0 */
static void mcpu_fill(procinfo **list, int *n)
{
	struct mcpu *m = mcpu_get();
	procinfo *v = *list;
	int i, k, have0 = 0;
	if (!m) return;
	for (i = 0; i < *n; i++) {
		if (v[i].pid == 0) have0 = 1;
		if (v[i].have_ticks) continue;
		for (k = 0; k < m->nslots; k++)
			if (m->slot[k].pd && m->slot[k].pid == v[i].pid) {
				v[i].ticks = m->slot[k].ticks;
				v[i].have_ticks = 1;
				break;
			}
		if (!v[i].have_ticks) v[i].have_ticks = 1;      /* never ran since MCPU started */
	}
	if (!have0) {
		procinfo *nv = realloc(v, (*n + 1) * sizeof(procinfo));
		if (!nv) return;
		v = nv;
		memset(&v[*n], 0, sizeof v[*n]);
		v[*n].pid = 0;
		v[*n].ppid = -1;
		v[*n].pgrp = -1;
		v[*n].state = 'S';
		v[*n].mem = v[*n].cpu = -1;
		strcpy(v[*n].name, "[idle]");
		v[*n].ticks = m->idle;
		v[*n].have_ticks = 1;
		(*n)++;
		*list = v;
	}
}
/* the kernel's process record (Fcntl PPROCADDR on a U:\PROC entry);
 * offsets from its start (p->magic), the same since MiNT 1.08 */
#ifndef PPROCADDR
#define PPROCADDR  0x5001
#endif
#define OFF_PID     8
#define OFF_PPID    10
#define OFF_PGRP    12
#define OFF_PRI     24
#define OFF_WAITQ   26
#define OFF_SYSTIME 32
#define OFF_USRTIME 36
#define PROCREC     40
static long rec_addr;
static unsigned char rec_raw[PROCREC];
static long read_rec(void) { memcpy(rec_raw, (const void *)rec_addr, PROCREC); return 0; }
static int g16(int off) { return (short)((rec_raw[off] << 8) | rec_raw[off + 1]); }
static unsigned long g32(int off)
{
	return ((unsigned long)rec_raw[off] << 24) | ((unsigned long)rec_raw[off + 1] << 16) |
	       ((unsigned long)rec_raw[off + 2] << 8) | rec_raw[off + 3];
}

/* no U:\KERN: the process record, read in supervisor mode (memory
 * protection); times there are milliseconds */
static void fill_record(procinfo *p, const char *path)
{
	static const char qstate[] = "RRSDZTTS";    /* CURPROC READY WAIT IOWAIT ZOMBIE TSR STOP SELECT */
	long fd = Fopen(path, 0), a = 0;
	int q;
	if (fd < 0) return;
	if (Fcntl((short)fd, (long)&a, PPROCADDR) < 0) a = 0;
	Fclose((short)fd);
	if (!a || (a & 1)) return;
	rec_addr = a;
	Supexec(read_rec);
	if (g16(OFF_PID) != p->pid) return;          /* not the record we expected */
	p->ppid = g16(OFF_PPID);
	p->pgrp = g16(OFF_PGRP);
	p->pri = g16(OFF_PRI);
	p->nice = -p->pri;
	q = g16(OFF_WAITQ);
	p->state = q >= 0 && q < 8 ? qstate[q] : '?';
	p->ticks = (g32(OFF_SYSTIME) + g32(OFF_USRTIME)) / 5;   /* ms to 200 Hz ticks (MINT_HZ) */
	p->have_ticks = 1;
	p->have_parent = 1;
}

#define PROC_DIR   "u:\\proc"
#define KERN_FMT   "u:\\kern\\%d\\%s"
#define KERN_FILE  "u:\\kern\\%s"
/* FreeMiNT keeps process times in milliseconds; kernfs reports them in
 * 200 Hz ticks.  Only the TIME column depends on this value. */
#define MINT_HZ    200
#else
#define PROC_DIR   "/proc"
#define KERN_FMT   "/proc/%d/%s"
#define KERN_FILE  "/proc/%s"
#endif

int read_text(const char *path, char *buf, int max)
{
	FILE *f = fopen(path, "r");
	int n;
	if (!f) return -1;
	n = fread(buf, 1, max - 1, f);
	fclose(f);
	if (n < 0) n = 0;
	buf[n] = 0;
	return n;
}

long proc_hz(void)
{
#ifdef __MINT__
	return MINT_HZ;
#else
	long hz = sysconf(_SC_CLK_TCK);
	return hz > 0 ? hz : 100;
#endif
}

/* parse "pid (comm) S ppid pgrp session tty tpgid flags ... utime stime ..." */
static void parse_stat(procinfo *p, const char *s)
{
	const char *lp = strchr(s, '('), *rp = strrchr(s, ')');
	char *f[48];
	char tmp[1024];
	int n = 0;
	if (!lp || !rp || rp < lp) return;
	if (!p->name[0]) {
		int l = rp - lp - 1;
		if (l > (int)sizeof p->name - 1) l = sizeof p->name - 1;
		memcpy(p->name, lp + 1, l);
		p->name[l] = 0;
	}
	strncpy(tmp, rp + 1, sizeof tmp - 1);
	tmp[sizeof tmp - 1] = 0;
	{
		char *t = strtok(tmp, " \t\n");
		while (t && n < 48) { f[n++] = t; t = strtok(0, " \t\n"); }
	}
	if (n < 17) return;
	p->state = f[0][0];
	p->ppid = atoi(f[1]);
	p->pgrp = atoi(f[2]);
	p->tty = atoi(f[4]);
	p->ticks = strtoul(f[11], 0, 10) + strtoul(f[12], 0, 10);
	p->pri = atoi(f[15]);
	p->nice = atoi(f[16]);
	p->have_ticks = 1;
	p->have_parent = 1;
#ifndef __MINT__
	if (n > 21) p->mem = atol(f[21]) * sysconf(_SC_PAGESIZE);
#endif
}

static void read_cmdline(procinfo *p)
{
	char path[64], buf[256];
	int n, i;
	sprintf(path, KERN_FMT, p->pid, "cmdline");
	n = read_text(path, buf, sizeof buf);
	if (n <= 0) return;
	for (i = 0; i < n - 1; i++) if (buf[i] == 0) buf[i] = ' ';
	strncpy(p->cmdline, buf, sizeof p->cmdline - 1);
	p->cmdline[sizeof p->cmdline - 1] = 0;
}

static void fill_kern(procinfo *p)
{
	char path[64], buf[1024];
#ifdef __MINT__
	/* no kernfs (MultiTOS, MiNT 1.0x): two failed opens per process saved */
	static int have_kern = -1;
	if (have_kern < 0) { struct stat st; have_kern = stat("u:\\kern", &st) == 0; }
	if (!have_kern) return;
#endif
	sprintf(path, KERN_FMT, p->pid, "stat");
	if (read_text(path, buf, sizeof buf) > 0) parse_stat(p, buf);
	read_cmdline(p);
}

/* PROCTIME=1 in the environment: where proc_list's time goes, on stderr */
#ifdef __MINT__
static long pt_now(void) { return Supexec(read_hz200) * 5; }
#else
static long pt_now(void) { return 0; }
#endif
static long pt_dir, pt_stat, pt_kern, pt_rec, pt_mcpu;

int proc_list(procinfo **list)
{
	long pt0 = pt_now(), pt1;
	DIR *d = opendir(PROC_DIR);
	struct dirent *e;
	procinfo *v = 0;
	int n = 0, cap = 0;
	pt_dir += pt_now() - pt0;

	if (!d) return -1;
	for (;;) {
		procinfo p;
		pt1 = pt_now();
		e = readdir(d);
		pt_dir += pt_now() - pt1;
		if (!e) break;
		memset(&p, 0, sizeof p);
		p.state = '?';
		p.ppid = p.pgrp = -1;
		p.mem = p.cpu = -1;
#ifdef __MINT__
		{
			/* NAME.PID */
			char *dot = strrchr(e->d_name, '.');
			char full[300];
			struct stat st;
			int l;
			if (!dot || !isdigit((unsigned char)dot[1])) continue;
			p.pid = atoi(dot + 1);
			l = dot - e->d_name;
			if (l > (int)sizeof p.name - 1) l = sizeof p.name - 1;
			memcpy(p.name, e->d_name, l);
			p.name[l] = 0;
			sprintf(full, "%s\\%s", PROC_DIR, e->d_name);
			pt1 = pt_now();
			/* its size is its memory: Fxattr straight from the kernel
			 * (MiNTLib's stat took half a second a process on MultiTOS) */
			{
				struct {                     /* the kernel's XATTR: the size at 18 */
					unsigned short mode; long index;
					unsigned short dev, rdev, nlink, uid, gid;
					long size, blksize, nblocks;
					unsigned short tm[6]; short attr, res2; long res3[2];
				} __attribute__((packed)) x;
				if (Fxattr(0, full, &x) == 0) p.mem = x.size;
				else if (stat(full, &st) == 0) p.mem = st.st_size;
			}
			pt_stat += pt_now() - pt1; pt1 = pt_now();
			fill_kern(&p);
			pt_kern += pt_now() - pt1; pt1 = pt_now();
			if (!p.have_ticks) fill_record(&p, full);
			pt_rec += pt_now() - pt1;
		}
#else
		{
			const char *s = e->d_name;
			while (*s && isdigit((unsigned char)*s)) s++;
			if (*s || !e->d_name[0]) continue;
			p.pid = atoi(e->d_name);
		}
		fill_kern(&p);
#endif
		if (n == cap) {
			procinfo *nv;
			cap = cap ? cap * 2 : 64;
			nv = realloc(v, cap * sizeof(procinfo));
			if (!nv) break;
			v = nv;
		}
		v[n++] = p;
	}
	closedir(d);
	*list = v;
#ifdef __MINT__
	pt1 = pt_now();
	mcpu_fill(list, &n);
	pt_mcpu += pt_now() - pt1;
#endif
	if (getenv("PROCTIME"))
		fprintf(stderr, "proc_list: %d processes, %ld ms: folder %ld, stat %ld, kern %ld, record %ld, mcpu %ld\n",
		        n, pt_now() - pt0, pt_dir, pt_stat, pt_kern, pt_rec, pt_mcpu);
	return n;
}

#ifdef __MINT__
/* SpriNT's gemdos(0x1fe, 1, buf, max): one for each process and each thread.
 * MiNT and MagiC answer with an error */
typedef struct {
	short pid, tgid, ppid;
	char state, cpu;                /* the processor, -1 none */
	unsigned long usr, sys, mem;    /* 200 Hz ticks; bytes */
	char name[16];
	short nice, res[3];
} sprproc;
#ifndef trap_1_wwlw                     /* (MiNTLib and libcmini have it for Fcntl) */
#define trap_1_wwlw(n, a, b, c) __extension__ ({ \
	register long retvalue __asm__("d0"); \
	short _a = (short)(a); long _b = (long)(b); short _c = (short)(c); \
	__asm__ volatile ("movw %4,%%sp@-\n\tmovl %3,%%sp@-\n\tmovw %2,%%sp@-\n\tmovw %1,%%sp@-\n\ttrap #1\n\tlea %%sp@(10),%%sp" \
		: "=r"(retvalue) : "g"(n), "r"(_a), "r"(_b), "r"(_c) \
		: "d1", "d2", "a0", "a1", "a2", "cc", "memory"); \
	retvalue; })
#endif
#define SPR_LIST(buf, max) trap_1_wwlw((short)0x1fe, (short)1, (long)(buf), (short)(max))
#endif

int proc_threads(procinfo **list, int n, int sum)
{
#ifdef __MINT__
	procinfo *v = *list, *t;
	sprproc *l;
	long m = SPR_LIST(0, 0), i;
	int k, all = n;

	if (m <= 0) return n;
	m += 20;                        /* some may start meanwhile */
	if (!(l = malloc(m * sizeof *l))) return n;
	i = SPR_LIST(l, m);
	if (i < m) m = i;
	for (i = 0; i < m; i++) {
		for (k = 0; k < n && v[k].pid != l[i].tgid; k++) ;
		if (k == n) continue;
		if (l[i].pid == l[i].tgid) { v[k].cpu = l[i].cpu; continue; }
		v[k].nthr++;
		if (sum) {
			v[k].ticks += l[i].usr + l[i].sys;
			if (l[i].state == 'R') v[k].state = 'R';
			continue;
		}
		if (!(t = realloc(v, (all + 1) * sizeof *v))) break;
		v = t;
		t = &v[all++];
		*t = v[k];                      /* the same parent and group */
		t->pid = l[i].pid;
		t->tgid = l[i].tgid;
		t->nthr = 0;
		t->state = l[i].state;
		t->cpu = l[i].cpu;
		t->nice = l[i].nice;
		t->pri = -l[i].nice;
		t->mem = -1;
		t->ticks = l[i].usr + l[i].sys;
		t->have_ticks = 1;
		strncpy(t->name, l[i].name, 15);
		t->name[15] = 0;
	}
	free(l);
	*list = v;
	return all;
#else
	(void)list;
	(void)sum;
	return n;
#endif
}

#ifndef HOST_KERNEL
static long meminfo_value(const char *buf, const char *key)
{
	const char *p = strstr(buf, key);
	if (!p) return -1;
	p += strlen(key);
	return atol(p);
}

#endif /* ! HOST_KERNEL */
void sys_info(sysinfo_t *si)
{
	char path[64], buf[2048];
#ifdef HOST_KERNEL
	memkb m;

#endif /* HOST_KERNEL */
	si->load[0] = si->load[1] = si->load[2] = -1;
	si->uptime = -1;
#ifndef HOST_KERNEL
	si->mem_total = si->mem_free = -1;
#else /* HOST_KERNEL */
	si->mem_total = si->mem_free = si->total64 = si->free64 = -1;
#endif /* HOST_KERNEL */
	si->st_free = si->alt_free = -1;

	sprintf(path, KERN_FILE, "loadavg");
	if (read_text(path, buf, sizeof buf) > 0)
		sscanf(buf, "%lf %lf %lf", &si->load[0], &si->load[1], &si->load[2]);
	sprintf(path, KERN_FILE, "uptime");
	if (read_text(path, buf, sizeof buf) > 0) si->uptime = atol(buf);
#ifndef HOST_KERNEL
	sprintf(path, KERN_FILE, "meminfo");
	if (read_text(path, buf, sizeof buf) > 0) {
		long t = meminfo_value(buf, "MemTotal:"), f = meminfo_value(buf, "MemFree:");
		if (t > 0) { si->mem_total = t * 1024; si->mem_free = f >= 0 ? f * 1024 : -1; }
		else {
#else /* HOST_KERNEL */
	if (mem_kb(&m)) {
		si->mem_total = m.all; si->mem_free = m.left;
		si->total64 = m.all64; si->free64 = m.left64;
	} else {
		sprintf(path, KERN_FILE, "meminfo");
		if (read_text(path, buf, sizeof buf) > 0) {
#endif /* HOST_KERNEL */
			/* older layout: "Mem: total used free" in bytes */
			long a, b, c;
#ifndef HOST_KERNEL
			const char *m = strstr(buf, "Mem:");
			if (m && sscanf(m + 4, "%ld %ld %ld", &a, &b, &c) == 3) { si->mem_total = a; si->mem_free = c; }
#else /* HOST_KERNEL */
			const char *s = strstr(buf, "Mem:");
			if (s && sscanf(s + 4, "%ld %ld %ld", &a, &b, &c) == 3) { si->mem_total = a / 1024; si->mem_free = c / 1024; }
#endif /* HOST_KERNEL */
		}
	}
#ifdef __MINT__
#ifndef HOST_KERNEL
	si->st_free = (long)Mxalloc(-1L, 0);
	si->alt_free = (long)Mxalloc(-1L, 1);
#else /* HOST_KERNEL */
	si->st_free = mem_piece((long)Mxalloc(-1L, 0));
	si->alt_free = mem_piece((long)Mxalloc(-1L, 1));
#endif /* HOST_KERNEL */
	/* FreeMiNT 1.15+: Suptime() gives uptime and load (fixed point x2048) */
	if (si->uptime < 0 || si->load[0] < 0) {
		long up = 0, ld[3] = { 0, 0, 0 };
		if (Suptime(&up, ld) == 0) {
			if (si->uptime < 0) si->uptime = up;
			if (si->load[0] < 0) {
				si->load[0] = ld[0] / 2048.0;
				si->load[1] = ld[1] / 2048.0;
				si->load[2] = ld[2] / 2048.0;
			}
		}
	}
	/* any TOS: the 200 Hz system timer counts from the last reset */
	if (si->uptime < 0) si->uptime = Supexec(read_hz200) / 200;
#endif
}

/* a name without its folders */
static const char *leaf(const char *p)
{
	const char *q = p;

	for (; *p; p++)
		if (*p == '/' || *p == '\\' || *p == ':') q = p + 1;
	return q;
}

/* the length of a program's name without .PRG, .TOS, .TTP, .APP ... */
static size_t stem(const char *s)
{
	const char *dot = strrchr(s, '.');

	return dot && dot != s && strlen(dot) <= 4 ? (size_t)(dot - s) : strlen(s);
}

/* is that the name of a process, as killall and renice take it? */
int proc_named(const char *want, const char *have)
{
	size_t w, h;

	want = leaf(want);
	have = leaf(have);
	w = stem(want);
	h = stem(have);
	if (h == 8 && w > 8) w = 8;             /* the kernel has no more of it */
	return w == h && w > 0 && !strncasecmp(want, have, w);
#ifdef HOST_KERNEL
}

/* ---- what only SpriNT tells ---- */

static const char *word_after(const char *b, const char *word, char *to, int size)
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

static unsigned long count_after(const char *b, const char *word)
{
	const char *p = strstr(b, word);

	return p ? strtoul(p + strlen(word), 0, 10) : 0;
}

static int kern_text(const char *name, char *buf, int max)
{
	char path[80];
#ifdef __MINT__
	sprintf(path, "u:\\kern\\%s", name);
#else
	char *s;                                /* to test it elsewhere: KERNDIR is a copy of U:\KERN */
	snprintf(path, sizeof path, "%s/%s", getenv("KERNDIR") ? getenv("KERNDIR") : "/kern", name);
	for (s = path; *s; s++) if (*s == '\\') *s = '/';
#endif
	return read_text(path, buf, max);
}

int proc_io(int pid, procio *io)
{
	char b[700], name[24];

	memset(io, 0, sizeof *io);
	strcpy(io->cpu, "-");
	sprintf(name, "%d\\io", pid);
	if (kern_text(name, b, sizeof b) <= 0) return 0;
	word_after(b, "Cpu:", io->cpu, sizeof io->cpu);
	word_after(b, "Waits:", io->waits, sizeof io->waits);
	io->rd = count_after(b, "Read:"); io->reads = count_after(b, "Reads:");
	io->wr = count_after(b, "Written:"); io->writes = count_after(b, "Writes:");
	io->net_in = count_after(b, "NetIn:"); io->net_out = count_after(b, "NetOut:");
	io->switches = count_after(b, "Switches:");
	io->mem = (long)count_after(b, "Mem:"); io->peak = (long)count_after(b, "Peak:"); io->own = (long)count_after(b, "Native:");
	io->files = (int)count_after(b, "Files:"); io->threads = (int)count_after(b, "Threads:");
	return 1;
}

int cpu_times(cputime *v, int max)
{
	char b[2048], *p;
	int n = 0, k;

	if (kern_text("cpus", b, sizeof b) <= 0) return 0;
	for (p = b; n < max && !strncmp(p, "cpu", 3); n++) {
		if (sscanf(p, "cpu%d %lu %lu %lu", &k, &v[n].user, &v[n].sys, &v[n].idle) != 4) break;
		p += strcspn(p, "\n");
		p += *p == '\n';
	}
	return n;
}

int cpu_model(char *name, int size, long *mhz, long *bits)
{
	char b[1536], *d, *p;

	if (kern_text("cpuinfo", b, sizeof b) <= 0) return 0;
	word_after(b, "model:", name, size);
	*mhz = (long)count_after(b, "mhz:");
	*bits = (long)count_after(b, "bits:");
	for (p = d = name; *p; )
		if (!strncmp(p, "(R)", 3)) p += 3;
		else if (!strncmp(p, "(TM)", 4)) p += 4;
		else if (!strncmp(p, " @ ", 3)) break;
		else *d++ = *p++;
	*d = 0;
	return *name != 0;
#endif /* HOST_KERNEL */
}
