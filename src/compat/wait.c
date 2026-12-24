/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * wait.c - waiting for children, their times, and priorities (see cmini.h).
 */
#include "real.h"

pid_t wait4(pid_t pid, int *st, int opts, struct rusage *ru)
{
	long u[8], r;
	int s;
	memset(u, 0, sizeof u);
	r = Pwaitpid(pid, opts, u);
	if (r < 0) {
		if ((r == -33 || r == -21) && (opts & WNOHANG)) return 0;
		return cmini_err(r == -33 ? -ECHILD : r);
	}
	if (!r && (opts & WNOHANG)) return 0;
	s = (int)(r & 0xffff);
	/* old kernels (before 1.15) muddle exit codes over 8 bits */
	if (cmini_mint() < 0x10f) {
		if ((s & 0x7f) == 0x7f) {
			int sig = (s >> 8) & 0xff;
			if (sig != SIGSTOP && sig != SIGTSTP && sig != SIGTTIN && sig != SIGTTOU) {
				s &= 0xff;
				if (!s) s = 1;
			}
		} else if (s & 0xff00) {
			int sig = (s >> 8) & 0x7f;
			if (!(sig <= SIGTERM || sig == SIGXCPU || sig == SIGXFSZ || sig == SIGPWR)) {
				s &= 0xff;
				if (!s) s = 1;
			}
		}
	}
	if (st) {
		if ((char)(s & 0xff) == (char)-32) *st = SIGINT;               /* ^C: the kernel's way */
		else if ((s & 0x7f) == 0x7f && (s & 0xff00)) *st = s;         /* stopped */
		else *st = ((s & 0xff00) >> 8) | ((s & 0xff) << 8);           /* the bytes come swapped */
	}
	if (ru) {
		memset(ru, 0, sizeof *ru);
		ru->ru_utime.tv_sec = u[0] / 1000;
		ru->ru_utime.tv_usec = (u[0] % 1000) * 1000;
		ru->ru_stime.tv_sec = u[1] / 1000;
		ru->ru_stime.tv_usec = (u[1] % 1000) * 1000;
	}
	return (pid_t)((r >> 16) & 0xffff);
}
pid_t waitpid(pid_t pid, int *st, int opts) { return wait4(pid, st, opts, 0); }
pid_t wait(int *st) { return wait4(-1, st, 0, 0); }
pid_t wait3(int *st, int opts, struct rusage *ru) { return wait4(-1, st, opts, ru); }

int getrusage(int who, struct rusage *ru)
{
	long u[8];
	memset(u, 0, sizeof u);
	Prusage(u);
	memset(ru, 0, sizeof *ru);
	if (who == RUSAGE_CHILDREN) { u[0] = u[2]; u[1] = u[3]; }
	ru->ru_utime.tv_sec = u[0] / 1000;
	ru->ru_utime.tv_usec = (u[0] % 1000) * 1000;
	ru->ru_stime.tv_sec = u[1] / 1000;
	ru->ru_stime.tv_usec = (u[1] % 1000) * 1000;
	return 0;
}

int getpriority(int which, int who)
{
	long r;
	if (which != PRIO_PROCESS) { errno = ENOSYS; return -1; }
	r = Prenice(who ? who : getpid(), 0);
	if (r < 0 && r > -100) { cmini_err(r); return -1; }
	errno = 0;
	return (int)-(short)r;
}
int setpriority(int which, int who, int prio)
{
	long r = Psetpriority(which, who, prio);
	int cur;
	if (r != -32) return r < 0 ? cmini_err(r) : 0;
	if (which != PRIO_PROCESS) { errno = ENOSYS; return -1; }
	cur = getpriority(which, who);
	Prenice(who ? who : getpid(), prio - cur);
	return 0;
}
