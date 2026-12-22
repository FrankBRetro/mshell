/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * time - run a command and report the time it took
 *   time [-p] command [args...]
 *
 * Prints the elapsed (real) time and the processor time used by the
 * command (user and system), on the error output, after it finishes.
 * The exit status is the command's.
 *
 * A command that isn't a program (a built-in of ASH, VSH or CPM, such
 * as Dir) is run by the shell time was started from: $SHELL -c.
 */
#include "common.h"
#include <signal.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/resource.h>

static double tv_sec(const struct timeval *t) { return t->tv_sec + t->tv_usec / 1e6; }

static void show(const char *label, double s, int posix)
{
	if (posix) fprintf(stderr, "%s %.2f\n", label, s);
	else fprintf(stderr, "%s\t%dm%.3fs\n", label, (int)(s / 60), s - 60 * (int)(s / 60));
}

int main(int argc, char **argv)
{
	struct timeval t0, t1;
	struct rusage ru;
	const char *prog;
	char **cmd;
	pid_t pid;
	int st = 0, posix = 0, code;
	volatile int i = 1;

	if (i < argc && !strcmp(argv[i], "-p")) { posix = 1; i++; }
	if (i < argc && !strcmp(argv[i], "--")) i++;
	if (i >= argc) {
		fprintf(stderr, "usage: time [-p] command [args...]\n");
		return 2;
	}
	cmd = argv + i;
	prog = find_exe(argv[i]);
	if (!prog) {
		/* not a program: maybe a command of the shell we came from
		 * ("UNIX:time Dir" in ASH): $SHELL -c "command args" */
		const char *sh = getenv("SHELL");
		static char shell[600], *sav[4];
		const char *sp = sh && *sh ? find_exe(sh) : 0;
		size_t len = 1;
		int k;
		char *line;
		if (!sp) {
			fprintf(stderr, "time: %s: command not found\n", argv[i]);
			return 127;
		}
		snprintf(shell, sizeof shell, "%s", sp);
		for (k = i; k < argc; k++) len += strlen(argv[k]) + 3;
		if (!(line = malloc(len))) return 1;
		line[0] = 0;
		for (k = i; k < argc; k++) {
			int q = !argv[k][0] || strpbrk(argv[k], " \t") != 0;
			if (k > i) strcat(line, " ");
			if (q) strcat(line, "\"");
			strcat(line, argv[k]);
			if (q) strcat(line, "\"");
		}
		sav[0] = shell;
		sav[1] = "-c";
		sav[2] = line;
		sav[3] = 0;
		prog = shell;
		cmd = sav;
	}
	gettimeofday(&t0, 0);
	if (is_magic()) {
		/* MagiC: Pexec and wait (no vfork) */
		long r;
		signal(SIGINT, SIG_IGN);
		signal(SIGQUIT, SIG_IGN);
		r = tp_spawn(0, prog, cmd);
		if (r < 0) { fprintf(stderr, "time: %s: cannot run (error %ld)\n", argv[i], r); return 126; }
		st = (int)((r & 0xff) << 8);
		pid = 0;
	} else {
		pid = vfork();
		if (pid == 0) {
			execv(prog, cmd);
			_exit(126);
		}
		if (pid < 0) { perror("time: fork"); return 1; }
		/* ^C belongs to the command, not to us */
		signal(SIGINT, SIG_IGN);
		signal(SIGQUIT, SIG_IGN);
		while (waitpid(pid, &st, 0) < 0) {
			if (errno != EINTR) { perror("time: wait"); return 1; }
		}
	}
	gettimeofday(&t1, 0);
	memset(&ru, 0, sizeof ru);
	getrusage(RUSAGE_CHILDREN, &ru);

	fputc('\n', stderr);
	show(posix ? "real" : "real", tv_sec(&t1) - tv_sec(&t0), posix);
	show("user", tv_sec(&ru.ru_utime), posix);
	show("sys", tv_sec(&ru.ru_stime), posix);

	if (WIFEXITED(st)) code = WEXITSTATUS(st);
	else if (WIFSIGNALED(st)) {
		code = 128 + WTERMSIG(st);
		fprintf(stderr, "time: command terminated by signal %d\n", WTERMSIG(st));
	} else code = 1;
	return code;
}
