/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * signal.c - signals, with Psignal (see cmini.h).
 */
#include "real.h"

sighandler_t signal(int sig, sighandler_t fn)
{
	long r = Psignal((short)sig, (long)fn);
	if (r < 0 && r > -100) { cmini_err(r); return SIG_ERR; }
	return (sighandler_t)r;
}
int sigaction(int sig, const struct sigaction *sa, struct sigaction *old)
{
	long r;
	if (sa) r = Psignal((short)sig, (long)sa->sa_handler);
	else {                                   /* only asking: set it back */
		r = Psignal((short)sig, 0L);
		if (r >= 0 || r <= -100) Psignal((short)sig, r);
	}
	if (r < 0 && r > -100) return cmini_err(r);
	if (old) { old->sa_handler = (sighandler_t)r; old->sa_mask = 0; old->sa_flags = 0; }
	return 0;
}
int kill(pid_t pid, int sig)
{
	long r = Pkill((short)pid, (short)sig);
	return r < 0 ? cmini_err(r) : 0;
}
int killpg(pid_t pg, int sig) { return kill(-pg, sig); }
int raise(int sig) { return kill(getpid(), sig); }
int sigprocmask(int how, const sigset_t *set, sigset_t *old)
{
	long r;
	if (!set) r = Psigblock(0L);
	else if (how == SIG_BLOCK) r = Psigblock(*set);
	else if (how == SIG_UNBLOCK) { r = Psigblock(0L); Psigsetmask(r & ~*set); }
	else r = Psigsetmask(*set);
	if (old) *old = r;
	return 0;
}
const char *strsignal(int sig)
{
	static const char *const n[NSIG] = {
		"Signal 0", "Hangup", "Interrupt", "Quit", "Illegal instruction", "Trace trap",
		"Aborted", "Privilege violation", "Floating point exception", "Killed", "Bus error",
		"Segmentation fault", "Bad system call", "Broken pipe", "Alarm clock", "Terminated",
		"Urgent I/O condition", "Stopped (signal)", "Stopped", "Continued", "Child exited",
		"Stopped (tty input)", "Stopped (tty output)", "I/O possible", "CPU time limit exceeded",
		"File size limit exceeded", "Virtual timer expired", "Profiling timer expired",
		"Window changed", "User signal 1", "User signal 2", "Power failure"
	};
	return sig >= 0 && sig < NSIG ? n[sig] : "Unknown signal";
}
