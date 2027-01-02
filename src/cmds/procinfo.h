/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/* procinfo.h - process information for ps and top */
#ifndef PROCINFO_H
#define PROCINFO_H

typedef struct {
	int pid, ppid, pgrp, tty;
	char state;                 /* R S Z T ... or '?' if unknown          */
	int pri, nice;
	char name[64];
	char cmdline[128];          /* arguments if the kernel offers them     */
	long mem;                   /* bytes, -1 if unknown                    */
	unsigned long ticks;        /* utime + stime in kernel ticks           */
	int have_ticks;
	int have_parent;
	int tgid;                   /* a thread: the process it is in; else 0  */
	int nthr;                   /* threads besides the first one           */
	int cpu;                    /* the processor it runs on, or -1         */
} procinfo;

/* fill *list (malloc'ed) with all processes; returns count or -1 */
int proc_list(procinfo **list);

/* the threads of the processes too, where the kernel (SpriNT) tells: appended to
 * the list, each with its own time, the process keeping that of its first one.
 * Returns the new count.  With sum they are not appended: their time is added. */
int proc_threads(procinfo **list, int n, int sum);

/* is `have', from the list, the program `want'?  Case, folder and .PRG do not matter */
int proc_named(const char *want, const char *have);

/* kernel ticks per second for the TIME column */
long proc_hz(void);

/* system information (any value may be -1 if unknown) */
typedef struct {
	double load[3];
	long uptime;                /* seconds */
#ifndef HOST_KERNEL
	long mem_total, mem_free;   /* bytes */
	long st_free, alt_free;     /* largest free ST / alternate RAM block */
#else /* HOST_KERNEL */
	long mem_total, mem_free;   /* KB */
	long total64, free64;       /* KB that 64-bit programs may have beside that (SpriNTtoMac) */
	long st_free, alt_free;     /* KB: largest free ST / alternate RAM block */
#endif /* HOST_KERNEL */
} sysinfo_t;

void sys_info(sysinfo_t *si);
#ifdef HOST_KERNEL

/* what SpriNT counts for each process (U:\KERN\<pid>\IO), in KB and calls; 0: this kernel does not */
typedef struct {
	char cpu[12], waits[32];            /* the processor it is made for; what it waits for, or "no" */
	unsigned long rd, reads, wr, writes, net_in, net_out, switches;
	long mem, peak, own;                /* own: of a 64-bit program, beside the machine's */
	int files, threads;
} procio;

int proc_io(int pid, procio *io);

/* the processors: ticks since the start; returns how many, 0 if the kernel does not tell */
typedef struct { unsigned long user, sys, idle; } cputime;
int cpu_times(cputime *v, int max);

/* the processor's name from U:\KERN\CPUINFO, without (R) and (TM); 0: there is none */
int cpu_model(char *name, int size, long *mhz, long *bits);
#endif /* HOST_KERNEL */

/* read a whole small text file into buf; returns bytes or -1 */
int read_text(const char *path, char *buf, int max);

#endif
