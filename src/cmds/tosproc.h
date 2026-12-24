/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * tosproc.h - starting programs under MagiC.
 *
 * MagiC runs MiNTLib programs, but it is not MiNT: it has no
 * pseudo-terminals, no terminal ioctls, and P(v)fork() only from 6.10
 * (stopping the parent), so MiNTLib's vfork() + execv() is not safe
 * there.  Under MagiC the MSHELL programs start children with Pexec()
 * instead - mode 100 (in parallel, MagiC 5 and later) or mode 0 (wait)
 * - pass the arguments with the ARGV= scheme, and collect them with
 * Pwaitpid() (MagiC 5.04 and later).  Under MiNT nothing changes.
 *
 * (MagiC 6 documentation: MGX_DOS.TXT - Pexec, Pwaitpid, Pfork;
 * PIPES.TXT - no pseudo-TTYs.)
 */
#ifndef MSH_TOSPROC_H
#define MSH_TOSPROC_H

#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __MINT__
#include <stdlib.h>
#include <string.h>
#include <osbind.h>
#include <mintbind.h>
#include <support.h>              /* _unx2dos */

extern char **environ;

static long tp_cookie_id __attribute__((unused)), tp_cookie_val __attribute__((unused));
static __attribute__((unused)) long tp_find_cookie(void)
{
	long *jar = *(long **)0x5a0L;
	if (!jar) return 0;
	for (; jar[0]; jar += 2) if (jar[0] == tp_cookie_id) { tp_cookie_val = jar[1]; return 1; }
	return 0;
}

/* are we running under MagiC (the "MagX" cookie)? */
static __attribute__((unused)) int is_magic(void)
{
	static int m = -1;
	if (m < 0) {
		tp_cookie_id = 0x4D616758L;            /* 'MagX' */
		m = Supexec(tp_find_cookie) ? 1 : 0;
	}
	return m;
}

/* is there no MiNT (plain TOS, or MagiC)?  Then there is no Pvfork
 * either, and programs are started with Pexec as under MagiC */
static __attribute__((unused)) int tp_no_mint(void)
{
	static int m = -1;
	if (m < 0) {
		tp_cookie_id = 0x4D694E54L;            /* 'MiNT' */
		m = Supexec(tp_find_cookie) ? 0 : 1;
	}
	return m;
}
static __attribute__((unused)) int tp_pexec_only(void) { return is_magic() || tp_no_mint(); }

/* environment block with ARGV=: the parent's variables, "ARGV=", then
 * one string per argument, then an empty string */
static __attribute__((unused)) char *tp_argv_env(char *const argv[])
{
	char **e;
	long len = 8;
	int i;
	char *blk, *p;
	for (e = environ; e && *e; e++) len += strlen(*e) + 1;
	for (i = 0; argv[i]; i++) len += strlen(argv[i]) + 2;
	if (!(blk = malloc(len))) return 0;
	p = blk;
	for (e = environ; e && *e; e++) {
		if (!strncmp(*e, "ARGV=", 5)) continue;
		strcpy(p, *e);
		p += strlen(*e) + 1;
	}
	strcpy(p, "ARGV=");
	p += 6;
	for (i = 0; argv[i]; i++) {
		/* an empty argument would end the list: pass a single space */
		strcpy(p, argv[i][0] ? argv[i] : " ");
		p += strlen(p) + 1;
	}
	*p = 0;
	return blk;
}

/* Pexec mode 0: run and wait, returns the exit code; negative = error.
 * (Only mode 0: MagiC does not document MiNT's parallel mode 100, and
 * its own modes 101-108 mean other things, so 100 is never used.) */
static __attribute__((unused)) long tp_spawn(int mode, const char *prog, char *const argv[])
{
	char dos[300], tail[128], *env;
	int i, n = 0;
	long r;
	if (_unx2dos(prog, dos, sizeof dos) < 0) { strncpy(dos, prog, sizeof dos - 1); dos[sizeof dos - 1] = 0; }
	/* the command tail too, for programs that don't read ARGV */
	for (i = 1; argv[i]; i++) {
		int l = strlen(argv[i]);
		if (n + l + 1 > 124) break;
		if (n) tail[1 + n++] = ' ';
		memcpy(tail + 1 + n, argv[i], l);
		n += l;
	}
	tail[1 + n] = 0;
	tail[0] = 127;                       /* the arguments are in ARGV= */
	env = tp_argv_env(argv);
	r = Pexec(mode, dos, tail, env);
	free(env);
	return r;
}

/* wait for child pid (-1: any); status in the usual wait() form.
 * Returns the pid, 0 (nohang, still running) or -1. */
static __attribute__((unused)) int tp_wait(int pid, int *status, int nohang)
{
	long r = Pwaitpid(pid, nohang ? 1 : 0, 0L);
	if (r == 0 && nohang) return 0;
	if (r < 0) {
		/* EFILNF: no such child; EINVFN: no Pwaitpid (MagiC < 5.04);
		 * anything else, e.g. a signal arriving: try again */
		errno = (r == -33 || r == -32) ? ECHILD : EINTR;
		return -1;
	}
	if (status) *status = (int)((r & 0xff) << 8);    /* WIFEXITED, WEXITSTATUS */
	return (int)((r >> 16) & 0xffff);
}

/*
 * MagiC pipes and MiNTLib's stdio.  A program whose standard output is a
 * MagiC pipe lost everything it printed after the first byte: MiNTLib's
 * stdio asks for the stream position (lseek) when it flushes, MagiC
 * answers EACCDN for a pipe where MiNT answers ESPIPE, and stdio takes
 * that as a write error.  MagiC also reports a block size of 1 for a
 * pipe, so the text-mode writer would make one Fwrite per character.
 * So, before main(), standard streams that are pipes are marked as not
 * seekable (as stdio itself does after an ESPIPE) and their text-mode
 * writes go out in blocks, still with CR LF line ends.
 */
#ifndef LIBCMINI          /* (libcmini: its stdio has none of this; see compat/cmini.h) */
#include <sys/stat.h>
extern __io_write_fn __stdio_text_write;

static ssize_t tp_text_write(void *cookie, const char *buf, size_t n)
{
	int fd = (int)(long)cookie;
	char out[512];
	size_t i = 0;
	while (i < n) {
		size_t k = 0, done = 0;
		while (i < n && k < sizeof out - 2) {
			if (buf[i] == '\n') out[k++] = '\r';
			out[k++] = buf[i++];
		}
		while (done < k) {
			ssize_t w = write(fd, out + done, k - done);
			if (w < 0) {
				if (errno == EINTR) continue;
				return -1;
			}
			done += w;
		}
	}
	return (ssize_t)n;
}

/* MiNTLib sizes a stream's buffer from st_blksize, which a MagiC pipe
   (and an old MiNT one) gives as 1: every character of stdout became its
   own Fwrite. Give stdout a real buffer instead: line buffered under
   MagiC, where MShell itself reads through a pipe, else a full one. */
static char tp_outbuf[1024];

static void tp_fix_stream(FILE *f, int fd)
{
	struct stat st;
	void **fn = (void **)&f->__io_funcs;  /* read, write, seek, close, fileno */
	if (fstat(fd, &st) < 0) return;
	if (S_ISFIFO(st.st_mode)) {
		fn[2] = 0;                        /* no seeking: a pipe */
		if (fn[1] == (void *)__stdio_text_write) fn[1] = (void *)tp_text_write;
		if (f == stdout && (is_magic() || st.st_blksize < 512))
			setvbuf(f, tp_outbuf, is_magic() ? _IOLBF : _IOFBF, sizeof tp_outbuf);
		return;
	}
	/* A terminal or other device that reports a tiny block size (MiNT
	 * 1.08 does) would otherwise get a buffer that small, and every
	 * character printed became a system call of its own: ls, less and
	 * the rest drew their output a character at a time. */
	if (f == stdout && st.st_blksize < 512)
		setvbuf(f, tp_outbuf, isatty(fd) ? _IOLBF : _IOFBF, sizeof tp_outbuf);
	if (fn[1] == (void *)__stdio_text_write) fn[1] = (void *)tp_text_write;   /* no fstat() per write */
}

/* MagiC, and MiNT kernels as old as MultiTOS's 1.08, answer a seek on a
 * pipe with an error that MiNTLib's stdio doesn't expect, and a program
 * writing into a pipe stopped after its first character ("sort: write
 * error").  Pipes are made unseekable for every program. */
static void tp_stdio_init(void) __attribute__((constructor, unused));
static void tp_stdio_init(void)
{
	tp_fix_stream(stdin, 0);
	tp_fix_stream(stdout, 1);
	tp_fix_stream(stderr, 2);
}
#endif /* LIBCMINI */

#else  /* host builds: never MagiC */
static __attribute__((unused)) int is_magic(void) { return 0; }
static __attribute__((unused)) int tp_pexec_only(void) { return 0; }
static __attribute__((unused)) long tp_spawn(int mode, const char *prog, char *const argv[]) { (void)mode; (void)prog; (void)argv; return -1; }
static __attribute__((unused)) int tp_wait(int pid, int *status, int nohang) { (void)pid; (void)status; (void)nohang; return -1; }
#endif

/* run a program and wait for it, whatever the system: the exit status
 * in wait() form, or -1 if it couldn't be started */
static __attribute__((unused)) int tp_run_wait(const char *prog, char *const argv[])
{
	if (tp_pexec_only()) {
		long r = tp_spawn(0, prog, argv);
		if (r < 0) return -1;
		return (int)((r & 0xff) << 8);
	}
	{
		int st = 0;
		pid_t pid = vfork();
		if (pid == 0) { execv(prog, argv); _exit(127); }
		if (pid < 0) return -1;
		while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return -1;
		return st;
	}
}

/* a temporary file name for MagiC, which has no pipes between programs
 * started one after another: $TMPDIR, $TMP or $TEMP, else the current
 * directory */
static __attribute__((unused)) void tp_tmpname(char *buf, int size, const char *tag, int n)
{
	const char *d = getenv("TMPDIR");
	if (!d || !*d) d = getenv("TMP");
	if (!d || !*d) d = getenv("TEMP");
	if (!d || !*d) d = ".";
	snprintf(buf, size, "%s%s%.4s%d.TMP", d,
	         (d[strlen(d) - 1] == '/' || d[strlen(d) - 1] == '\\') ? "" : "/", tag, n);
}

#endif
