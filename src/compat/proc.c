/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * proc.c - processes: vfork, exec and the process ids (see cmini.h).
 */
#include "real.h"

/* Pvfork(): the child runs on the parent's stack until it calls exec or
 * exits, so the return address is kept in a register, not on the stack
 * (as MiNTLib's vfork does) */
__asm__(
"	.text\n"
"	.even\n"
"	.globl	_x_vfork\n"
"_x_vfork:\n"
"	move.l	(sp)+,a1\n"
"	move.w	#0x113,-(sp)\n"
"	trap	#1\n"
"	addq.l	#2,sp\n"
"	tst.l	d0\n"
"	bpl.s	1f\n"
"	neg.l	d0\n"
"	move.l	d0,_errno\n"
"	moveq	#-1,d0\n"
"1:	jmp	(a1)\n");

long x_Pexec(short mode, const char *prog, const char *tail, const char *env)
{
	x_flush_out();
	return Pexec(mode, prog, tail, env);
}

/* environment block with ARGV=: the variables, "ARGV=", one string per
 * argument, then an empty string.  From GEMDOS (Malloc), not the heap:
 * after vfork() it belongs to the child, and the kernel frees it with
 * the child, as MiNTLib does (from the heap, which the child shares with
 * the shell, every command would leave a block behind) */
static char *argv_env(char *const argv[], char *const envp[])
{
	char *const *e;
	long len = 8;
	int i;
	char *blk, *p;
	for (e = envp; e && *e; e++) len += strlen(*e) + 1;
	for (i = 0; argv[i]; i++) len += strlen(argv[i]) + 2;
	blk = (char *)Malloc(len);
	if ((long)blk <= 0) return 0;
	p = blk;
	for (e = envp; e && *e; e++) {
		if (!strncmp(*e, "ARGV=", 5)) continue;
		strcpy(p, *e);
		p += strlen(*e) + 1;
	}
	strcpy(p, "ARGV=");
	p += 6;
	for (i = 0; argv[i]; i++) {
		strcpy(p, argv[i][0] ? argv[i] : " ");    /* an empty one would end the list */
		p += strlen(p) + 1;
	}
	*p = 0;
	return blk;
}

int execve(const char *path, char *const argv[], char *const envp[])
{
	char dos[CMINI_PATHMAX], tail[128], *env;
	int i, n = 0;
	long r;
	XP(path, dos);
	for (i = 1; argv[i]; i++) {               /* the tail too, for programs that don't read ARGV */
		int l = (int)strlen(argv[i]);
		if (n + l + 1 > 124) break;
		if (n) tail[1 + n++] = ' ';
		memcpy(tail + 1 + n, argv[i], l);
		n += l;
	}
	tail[1 + n] = 0;
	tail[0] = 127;
	env = argv_env(argv, envp);
	if (!env) { errno = ENOMEM; return -1; }
	x_flush_out();
	r = Pexec(200, dos, tail, env);           /* replace this process */
	Mfree(env);
	return cmini_err(r);
}
int execv(const char *path, char *const argv[]) { return execve(path, argv, environ); }
int execvp(const char *file, char *const argv[])
{
	const char *path, *p;
	char full[CMINI_PATHMAX];
	if (strchr(file, '/') || strchr(file, '\\') || strchr(file, ':')) return execv(file, argv);
	path = getenv("PATH");
	if (!path) path = ".";
	for (p = path; *p; ) {
		const char *e = p;
		int l;
		while (*e && *e != ',' && *e != ';' && !(*e == ':' && e - p != 1)) e++;
		l = (int)(e - p);
		snprintf(full, sizeof full, "%.*s%s%s", l, p, l && p[l - 1] != '/' && p[l - 1] != '\\' ? "/" : "", file);
		if (x_access(full, 0) == 0) return execv(full, argv);
		p = *e ? e + 1 : e;
	}
	errno = ENOENT;
	return -1;
}

pid_t getpid(void) { return (pid_t)Pgetpid(); }
pid_t getppid(void) { return (pid_t)Pgetppid(); }
pid_t getpgrp(void) { long r = Pgetpgrp(); return r < 0 ? 0 : (pid_t)r; }
int setpgid(pid_t pid, pid_t pgid)
{
	long r = Psetpgrp(pid, pgid);
	return r < 0 ? cmini_err(r) : 0;
}
pid_t setsid(void) { return setpgid(0, 0) < 0 ? -1 : getpid(); }
uid_t getuid(void) { long r = Pgetuid(); return r < 0 ? 0 : (uid_t)r; }
uid_t geteuid(void) { long r = Pgeteuid(); return r < 0 ? getuid() : (uid_t)r; }
gid_t getgid(void) { long r = Pgetgid(); return r < 0 ? 0 : (gid_t)r; }
gid_t getegid(void) { long r = Pgetegid(); return r < 0 ? getgid() : (gid_t)r; }
int nice(int inc) { return (int)Pnice((short)inc); }
unsigned int alarm(unsigned int s) { long r = Talarm((long)s); return r < 0 ? 0 : (unsigned int)r; }
int pause(void) { Pause(); errno = EINTR; return -1; }
/* sleep: Fselect with no handles is a timer (MiNT, MagiC), so other
 * programs run meanwhile; libcmini's own sleep() counts the 200 Hz clock
 * in a busy loop.  A signal (^C) ends it early, as on Unix. */
unsigned int x_sleep(unsigned int s)
{
	long ms = (long)s * 1000L;
	while (ms > 0) {
		long step = ms > 60000L ? 60000L : ms;
		long t0 = clock(), r = Fselect((unsigned short)step, 0L, 0L, 0L);
		if (r == -32) {                       /* plain TOS: count the clock */
			clock_t end = t0 + step * CLOCKS_PER_SEC / 1000;
			while (clock() < end) ;
		} else if (r < 0) return (unsigned int)((ms + 999) / 1000);   /* interrupted */
		ms -= step;
	}
	return 0;
}

int usleep(unsigned long us)
{
	long ms = (long)(us / 1000);
	if (ms < 1) ms = 1;
	if (Fselect((unsigned short)ms, 0L, 0L, 0L) == -32) Syield();
	return 0;
}

/* system(): through this shell (MSH_SELF, set by the shell) */
int system(const char *cmd)
{
	char *argv[4];
	const char *sh = getenv("SHELL");
	pid_t pid;
	int st = 0;
	if (!cmd) return 1;
	if (!sh || !*sh) sh = "msh";
	argv[0] = (char *)sh; argv[1] = "-c"; argv[2] = (char *)cmd; argv[3] = 0;
	pid = vfork();
	if (pid == 0) { execv(sh, argv); _exit(127); }
	if (pid < 0) return -1;
	while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return -1;
	return st;
}

char *ttyname(int fd) { static char t[] = "/dev/tty"; return isatty(fd) ? t : 0; }
int gethostname(char *name, size_t len)
{
	const char *h = getenv("HOSTNAME");
	snprintf(name, len, "%s", h && *h ? h : "atari");
	return 0;
}
char *getlogin(void)
{
	char *u = getenv("USER");
	return u && *u ? u : (char *)"root";
}
