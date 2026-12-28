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
	long mem_total, mem_free;   /* bytes */
	long st_free, alt_free;     /* largest free ST / alternate RAM block */
} sysinfo_t;

void sys_info(sysinfo_t *si);

/* read a whole small text file into buf; returns bytes or -1 */
int read_text(const char *path, char *buf, int max);

#endif
