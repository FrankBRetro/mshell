/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * xargs - build and run command lines from standard input
 *   xargs [-0prt] [-n max] [-L lines] [-I repl] [-s size] [-d c] [command [args...]]
 *
 * Words are read from standard input, separated by blanks and new lines
 * (quotes and backslashes protect them), and appended to the command,
 * which is run as often as needed.  The default command is echo.
 */
#include "common.h"
#include <ctype.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

static int f_null, f_prompt, f_noempty, f_trace;
static int max_args = 0, max_lines = 0, max_size = 4096;
static int delim = -1;
static const char *repl;
static int worst;                  /* exit status so far */

static char **base_argv;
static int base_argc;

/* ------------------------------------------------------------------ */
/* reading words                                                       */
/* ------------------------------------------------------------------ */
static int eol_seen;              /* the last word ended a line (for -L) */

/* read one word into a malloc'ed string; NULL at end of input */
static char *next_word(void)
{
	size_t cap = 64, n = 0;
	char *w = malloc(cap);
	int c, q = 0, got = 0;

	if (!w) exit(1);
	eol_seen = 0;
	/* skip separators */
	if (!f_null && delim < 0) {
		while ((c = getchar()) != EOF && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) ;
		if (c == EOF) { free(w); return 0; }
		ungetc(c, stdin);
	}
	for (;;) {
		c = getchar();
		if (c == EOF) break;
		if (f_null) { if (c == 0) { got = 1; break; } }
		else if (delim >= 0) { if (c == delim) { got = 1; break; } }
		else if (repl) {
			/* -I: one whole line per command */
			if (c == '\n') { eol_seen = 1; got = 1; break; }
			if (c == '\r') continue;
		} else if (q) {
			if (c == q) { q = 0; got = 1; continue; }
		} else if (c == '"' || c == '\'') { q = c; got = 1; continue; }
		else if (c == '\\') { c = getchar(); if (c == EOF) break; }
		else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
			if (c == '\n') eol_seen = 1;
			else {
				/* a blank: is the rest of the line empty? (for -L) */
				int d;
				while ((d = getchar()) == ' ' || d == '\t' || d == '\r') ;
				if (d == '\n') eol_seen = 1;
				else if (d != EOF) ungetc(d, stdin);
			}
			break;
		}
		if (n + 2 > cap) {
			char *nw = realloc(w, cap *= 2);
			if (!nw) exit(1);
			w = nw;
		}
		w[n++] = (char)c;
		got = 1;
	}
	if (q) { fprintf(stderr, "xargs: unmatched %s quote\n", q == '"' ? "double" : "single"); exit(1); }
	if (!got && n == 0) { free(w); return 0; }
	w[n] = 0;
	if (repl && n && w[n - 1] == '\r') w[n - 1] = 0;
	return w;
}

/* ------------------------------------------------------------------ */
/* running                                                             */
/* ------------------------------------------------------------------ */
static int ask_ok(char **argv)
{
	FILE *tty = fopen("/dev/tty", "r");
	char buf[16];
	int i, ok = 0;
	for (i = 0; argv[i]; i++) fprintf(stderr, "%s%s", i ? " " : "", argv[i]);
	fprintf(stderr, " ?...");
	fflush(stderr);
	if (tty && fgets(buf, sizeof buf, tty)) ok = buf[0] == 'y' || buf[0] == 'Y';
	if (tty) fclose(tty);
	return ok;
}

static void run(char **argv)
{
	const char *prog;
	pid_t pid;
	int st, i;

	if (f_trace || f_prompt) {
		if (f_prompt) { if (!ask_ok(argv)) return; }
		else {
			for (i = 0; argv[i]; i++) fprintf(stderr, "%s%s", i ? " " : "", argv[i]);
			fputc('\n', stderr);
		}
	}
	prog = find_exe(argv[0]);
	if (!prog) {
		/* no echo on the PATH: do it ourselves */
		if (!strcmp(argv[0], "echo")) {
			for (i = 1; argv[i]; i++) printf("%s%s", i > 1 ? " " : "", argv[i]);
			putchar('\n');
			fflush(stdout);
			return;
		}
		fprintf(stderr, "xargs: %s: command not found\n", argv[0]);
		exit(127);
	}
	fflush(stdout);
	if (is_magic()) {
		/* MagiC: Pexec and wait, with our input pointed at the null device */
		int s0 = dup(0), fd = open("/dev/null", O_RDONLY);
		long r;
		if (fd >= 0) { dup2(fd, 0); close(fd); }
		r = tp_spawn(0, prog, argv);
		if (s0 >= 0) { dup2(s0, 0); close(s0); }
		if (r < 0) { fprintf(stderr, "xargs: %s: cannot run\n", argv[0]); exit(126); }
		st = (int)((r & 0xff) << 8);
		pid = 0;
	} else {
		pid = vfork();
		if (pid == 0) {
			int fd = open("/dev/null", O_RDONLY);     /* commands don't read our input */
			if (fd >= 0) { dup2(fd, 0); close(fd); }
			execv(prog, argv);
			_exit(126);
		}
		if (pid < 0) { perror("xargs: fork"); exit(1); }
		while (waitpid(pid, &st, 0) < 0) {
			if (errno != EINTR) { perror("xargs: wait"); exit(1); }
		}
	}
	if (WIFEXITED(st)) {
		int r = WEXITSTATUS(st);
		if (r == 255) { fprintf(stderr, "xargs: %s exited with status 255; stopping\n", argv[0]); exit(124); }
		if (r == 126 || r == 127) { fprintf(stderr, "xargs: %s: cannot run\n", argv[0]); exit(r); }
		if (r) worst = 123;
	} else if (WIFSIGNALED(st)) {
		fprintf(stderr, "xargs: %s killed by signal %d\n", argv[0], WTERMSIG(st));
		exit(125);
	}
}

/* -I: replace every occurrence of repl in the base arguments by word */
static void run_replaced(const char *word)
{
	char **av = calloc(base_argc + 1, sizeof(char *));
	int i;
	size_t rl = strlen(repl);
	if (!av) exit(1);
	for (i = 0; i < base_argc; i++) {
		const char *a = base_argv[i], *hit;
		size_t len = 1;
		char *o;
		for (hit = a; (hit = strstr(hit, repl)) != 0; hit += rl) len += strlen(word);
		len += strlen(a);
		o = malloc(len);
		if (!o) exit(1);
		o[0] = 0;
		while ((hit = strstr(a, repl)) != 0) {
			strncat(o, a, hit - a);
			strcat(o, word);
			a = hit + rl;
		}
		strcat(o, a);
		av[i] = o;
	}
	run(av);
	for (i = 0; i < base_argc; i++) free(av[i]);
	free(av);
}

static void usage(void)
{
	fprintf(stderr, "usage: xargs [-0prt] [-n max] [-L lines] [-I repl] [-s size] [-d char] [command [args...]]\n");
	exit(1);
}

int main(int argc, char **argv)
{
	static char *echo_argv[] = { "echo", 0 };
	char **av = 0;
	int i, cap = 0, n, nbase, size, lines, ran = 0;
	char *w;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o = argv[i] + 1, *val;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (; *o; o++) {
			switch (*o) {
			case '0': f_null = 1; continue;
			case 'p': f_prompt = 1; continue;
			case 'r': f_noempty = 1; continue;
			case 't': f_trace = 1; continue;
			case 'n': case 'L': case 'I': case 's': case 'd':
				val = o[1] ? o + 1 : (i + 1 < argc ? argv[++i] : 0);
				if (!val) usage();
				if (*o == 'n') max_args = atoi(val);
				else if (*o == 'L') max_lines = atoi(val);
				else if (*o == 's') max_size = atoi(val);
				else if (*o == 'I') repl = val;
				else delim = val[0] == '\\' && val[1] == 'n' ? '\n' : val[0] == '\\' && val[1] == 't' ? '\t' : (unsigned char)val[0];
				o += strlen(o) - 1;
				continue;
			default:
				fprintf(stderr, "xargs: unknown option -%c\n", *o);
				usage();
			}
		}
	}
	if (i < argc) { base_argv = argv + i; base_argc = argc - i; }
	else { base_argv = echo_argv; base_argc = 1; }

	if (repl) {
		while ((w = next_word()) != 0) {
			if (*w || !f_noempty) { run_replaced(w); ran = 1; }
			free(w);
		}
		return worst;
	}

	nbase = base_argc;
	cap = nbase + 64;
	av = malloc(cap * sizeof(char *));
	if (!av) return 1;
	for (;;) {
		/* collect one command line */
		for (n = 0; n < nbase; n++) av[n] = base_argv[n];
		size = 0;
		for (i = 0; i < nbase; i++) size += strlen(av[i]) + 1;
		lines = 0;
		while ((w = next_word()) != 0) {
			if (n + 2 > cap) {
				char **na = realloc(av, (cap *= 2) * sizeof(char *));
				if (!na) return 1;
				av = na;
			}
			av[n++] = w;
			size += strlen(w) + 1;
			if (eol_seen) lines++;
			if (max_args && n - nbase >= max_args) break;
			if (max_lines && lines >= max_lines) break;
			if (size >= max_size) break;
		}
		av[n] = 0;
		if (n == nbase) {
			/* no input: GNU xargs still runs the command once, unless -r */
			if (!ran && !f_noempty) run(av);
			break;
		}
		run(av);
		ran = 1;
		for (i = nbase; i < n; i++) free(av[i]);
		if (!w && feof(stdin)) break;
	}
	free(av);
	return worst;
}
