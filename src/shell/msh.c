/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * MSH.TTP - a small bash-like shell for MiNT / MultiTOS
 *
 *   - line editing (arrows, ^A ^E ^K ^U ^W ^L), history, Tab completion
 *   - pipes  a | b | c
 *   - redirection  <  >  >>  2>  2>>  2>&1  &>
 *   - lists  ;  &&  ||  and background jobs  &
 *   - quoting  '...'  "..."  \x,  variables $VAR ${VAR} $? $$ $# $0-$9 $@,
 *     ~ expansion and * ? [...] globbing
 *   - runs TOS/MiNT programs found on $PATH (tries .ttp .tos .prg .app .gtp)
 *   - builtins: cd pwd echo export unset set exit history alias unalias
 *               type which source . jobs wait clear help true false
 *
 * Backslash is only an escape character in front of a shell-special
 * character, so TOS paths such as C:\BIN\LS.TTP can be typed as they are.
 *
 * Build: m68k-atari-mint-gcc -O2 -o msh.ttp msh.c
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <dirent.h>
#include <termios.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <time.h>
#include <utime.h>
#ifndef __MINT__
#include <sys/statvfs.h>
#endif
#include "../cmds/procinfo.h"
#include "../cmds/tosproc.h"     /* MagiC: Pexec instead of vfork */
#ifdef __MINT__
#include <osbind.h>
#include <mintbind.h>
#include <support.h>              /* _unx2dos */
#include <gem.h>
#endif
#include "../cmds/faststat.h"     /* stat() without MiNTLib's slow fallback */

#include "../version.h"

#ifdef __MINT__
/* the stack MiNTLib keeps (its default is 64K; the heap comes from
 * Malloc() as it is needed).  The MeagREDOS, DCL, CP/M and DOS shells
 * keep argument tables on the stack and nest scripts, so more there. */
#if defined(WITH_MEAGRE) || defined(WITH_VMS) || defined(WITH_CPM) || defined(WITH_DOS)
long _stksize = 49152L;
#else
long _stksize = 32768L;
#endif
#endif
#define VERSION   MSHELL_VERSION
#define LINEMAX   1024
#define MAXARGS   256
#define MAXCMDS   16
#define MAXREDIR  8
#define HISTMAX   200
#define MAXALIAS  64

#ifdef __MINT__
#define FNCMP(a, b, n) strncasecmp(a, b, n)
#define FOLD(c) tolower((unsigned char)(c))
#else
#define FNCMP(a, b, n) strncmp(a, b, n)
#define FOLD(c) (c)
#endif

#define GLOBCHAR '\001'     /* marks a quoted (literal) glob character */

extern char **environ;

static int last_status;
static int interactive;
static int use_editor;
static int tty_fd = 0;
/* terminal state.  On MiNT the old sgttyb calls are used: MiNTLib's
 * tcgetattr() also asks for the line discipline (TIOCGETD), which older
 * MiNT kernels (MultiTOS) do not support, so it fails there. */
#ifdef __MINT__
typedef struct sgttyb ttystate;
#define SG_CBREAK 0x0002
#define SG_ECHO   0x0004
#define SG_RAW    0x0010
#else
typedef struct termios ttystate;
#endif
static ttystate saved_tio;
static volatile int got_int;
static volatile int got_quit;      /* ASH: Ctrl-D (SIGQUIT), stop the script after this command */
static volatile int got_eflag, got_fflag;   /* ASH: Ctrl-E, Ctrl-F (SIGUSR1, SIGUSR2) */
static char **pos_args;              /* $0..$n for scripts */
static int pos_argc;

static char *history[HISTMAX];
static int hist_n;

static struct { char *name, *value; } aliases[MAXALIAS];
static int n_alias;

/* jobs: a pipeline (or background subshell) in its own process group */
enum { P_DEAD, P_RUN, P_STOP };
typedef struct {
	int used, id;
	pid_t pgid;                   /* 0 = no own process group */
	int npids;
	pid_t pids[MAXCMDS];
	char pst[MAXCMDS];            /* P_DEAD / P_RUN / P_STOP per process */
	int status;                   /* exit status of the last process */
	int stopped, background, reported_stop;
	char *cmd;
	int have_tmodes;
	ttystate tmodes;              /* terminal modes when it stopped */
} job;
static job **jobs;                /* as many as were ever needed at once; */
static int njobs;                 /* a job stays where it is, so a job * is good */
static int cur_job, prev_job;     /* job ids for %+ and %- */
static int job_control;           /* own process groups + terminal handover */
static pid_t shell_pgid;
static int cmd_count, exit_warned_at = -10;
static char hist_file[512];
static char *self_path;          /* this shell's file, for "msh -c" */
static int title_ok;

#include "util.h"                   /* xmalloc, str, strlist, path_next (shared with the C: commands) */

/*
 * This file builds two programs:
 *   MSH.TTP  the bash-like MiNT shell
 *   ASH.TTP  the MeagREDOS shell, with -DWITH_MEAGRE (the files in meagre/);
 *   VSH.TTP  the DCL (VMS) shell, with -DWITH_VMS (the files in vms/);
 *   CPM.TTP  the CP/M-style shell, with -DWITH_CPM (the files in cpm/);
 *   DOS.TTP  the DOS-style shell, with -DWITH_DOS (the files in dos/);
 *            it uses the same line editor, job control and program
 *            launching, with MeagREDOS commands, paths and scripts on top
 */
#ifdef WITH_MEAGRE
#define SHELL_NAME "ash"
static const int meagre_mode = 1;
static const char *meagre_prompt(void);
static void meagre_title(void);
static void meagre_complete_cmds(const char *base, strlist *out);
static int meagre_complete_dir(const char *dir, char *host, int max, char *sep);
#elif defined(WITH_VMS)
/* VSH.TTP, the DCL (VMS) shell: the files in vms/ */
#define SHELL_NAME "vsh"
static const int meagre_mode = 1;      /* its own prompt, title, completion; no ! history */
static const char *meagre_prompt(void);
static void meagre_title(void);
static void meagre_complete_cmds(const char *base, strlist *out);
static int meagre_complete_dir(const char *dir, char *host, int max, char *sep);
#elif defined(WITH_CPM)
/* CPM.TTP, the CP/M-style shell: the files in cpm/ */
#define SHELL_NAME "cpm"
static const int meagre_mode = 1;      /* its own prompt, title, completion; no ! history */
static const char *meagre_prompt(void);
static void meagre_title(void);
static void meagre_complete_cmds(const char *base, strlist *out);
static int meagre_complete_dir(const char *dir, char *host, int max, char *sep);
#elif defined(WITH_DOS)
/* DOS.TTP, the DOS-style shell: the files in dos/ */
#define SHELL_NAME "dos"
static const int meagre_mode = 1;      /* its own prompt, title, completion; no ! history */
static const char *meagre_prompt(void);
static void meagre_title(void);
static void meagre_complete_cmds(const char *base, strlist *out);
static int meagre_complete_dir(const char *dir, char *host, int max, char *sep);
#else
#define SHELL_NAME "msh"
static const int meagre_mode = 0;
static const char *meagre_prompt(void) { return ""; }
static void meagre_title(void) { }
static void meagre_complete_cmds(const char *base, strlist *out) { (void)base; (void)out; }
static int meagre_complete_dir(const char *dir, char *host, int max, char *sep) { (void)dir; (void)host; (void)max; (void)sep; return 0; }
#endif

static const char *exe_ext[] = { "", ".ttp", ".tos", ".prg", ".app", ".gtp", 0 };

static int is_runnable(const char *p)
{
	struct stat st;
	if (stat(p, &st) < 0 || !S_ISREG(st.st_mode)) return 0;
#ifdef __MINT__
	return 1;
#else
	return access(p, X_OK) == 0;
#endif
}

static int has_dir(const char *s)
{
	return strchr(s, '/') || strchr(s, '\\') || strchr(s, ':');
}

/* find a program; returns malloc'ed path or NULL */
static int shell_status(void);
#if defined(WITH_MEAGRE) || defined(WITH_VMS) || defined(WITH_CPM) || defined(WITH_DOS)
static char *find_rx(void);
#endif

static char *find_program(const char *name)
{
	char dir[256], cand[512];
	const char *p;
	int i, has_dot = strchr(name, '.') != 0;

	if (has_dir(name)) {
		for (i = 0; exe_ext[i]; i++) {
			if (i > 0 && has_dot) break;
			snprintf(cand, sizeof cand, "%s%s", name, exe_ext[i]);
			if (is_runnable(cand)) return xstrdup(cand);
		}
		return 0;
	}
	p = getenv("PATH");
	if (!p || !*p) p = ".";
	while (path_next(&p, dir, sizeof dir)) {
		size_t dl = strlen(dir);
		const char *sep = (dl && (dir[dl - 1] == '/' || dir[dl - 1] == '\\')) ? "" :
		                  (strchr(dir, '\\') ? "\\" : "/");
		for (i = 0; exe_ext[i]; i++) {
			if (i > 0 && has_dot) break;
			snprintf(cand, sizeof cand, "%s%s%s%s", dir, sep, name, exe_ext[i]);
			if (is_runnable(cand)) return xstrdup(cand);
		}
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* GEM programs                                                        */
/* ------------------------------------------------------------------ */
/* GEM programs are handed to the AES with shel_write(), as the desktop
 * does, rather than run as children of the shell.  A child in the
 * shell's process group could be stopped by job control while it holds
 * the AES screen lock, which would freeze every window. */
static int is_gem_program(const char *path)
{
	const char *dot = strrchr(path, '.');
	if (!dot || strchr(dot, '/') || strchr(dot, '\\')) return 0;
	return !strcasecmp(dot, ".prg") || !strcasecmp(dot, ".app") || !strcasecmp(dot, ".gtp");
}

/* $WORKSPACE says where GEM programs that are started by their name go: the number of a
 * workspace, "new", or a resolution ("low", "medium", "high", a number for the AES with a
 * "mode=" before it), which is a new one, too.  With "stay" we stay where we are.  It is OPEN
 * that does it: the program is started by the desktop there, by itself, and not a job of ours.
 * So a shell that has the whole screen can start them.  1: *prog and args are OPEN's now */
static int gem_elsewhere(char **prog, strlist *args)
{
	const char *w = getenv("WORKSPACE");
	char word[24], *open;
	strlist l;
	int i, n, where = 0;

	if (!w || !*w || tp_pexec_only()) return 0;
	open = find_program("open");
	if (!open) { fprintf(stderr, "%s: WORKSPACE is set, but OPEN.TTP is not on the PATH\n", SHELL_NAME); return 0; }
	linit(&l);
	ladd(&l, xstrdup("open"));
	while (sscanf(w, " %23[^ ,]%n", word, &n) == 1) {
		w += n;
		while (*w == ' ' || *w == ',') w++;
		if (!strcasecmp(word, "stay")) ladd(&l, xstrdup("-b"));
		else if (!where) {
			where = 1;
			if (!strcasecmp(word, "new")) ladd(&l, xstrdup("-n"));
			else if (isdigit((unsigned char)word[0])) { ladd(&l, xstrdup("-w")); ladd(&l, xstrdup(word)); }
			else { ladd(&l, xstrdup("-r")); ladd(&l, xstrdup(strncasecmp(word, "mode=", 5) ? word : word + 5)); }
		}
	}
	if (!where) { lfree(&l); free(open); return 0; }        /* only "stay" */
	ladd(&l, *prog);
	for (i = 1; i < args->n; i++) ladd(&l, xstrdup(args->v[i]));
	lfree(args);
	*args = l;
	*prog = open;
	return 1;
}

#ifdef __MINT__
/* the extended shel_write() parameter block (AES 4.0) */
typedef struct {
	char *newcmd;
	long psetlimit;
	long prenice;
	char *defdir;
	char *env;
} shelw_ext;

#define SW_DEFDIR  0x0400
#define SW_ENVIRON 0x0800

/* returns 0 if the AES started it, -1 if it could not (no AES, ...) */
static int gem_launch(const char *prog, char **argv)
{
	char dosprog[300], tail[128], defdir[300], *env, *e;
	char **ep;
	shelw_ext sw;
	long envlen = 2;
	short ap, ok;
	int i, n = 0;

	if (_unx2dos(prog, dosprog, sizeof dosprog) < 0) strncpy(dosprog, prog, sizeof dosprog - 1);
	dosprog[sizeof dosprog - 1] = 0;
	/* command tail: length byte, then the arguments */
	for (i = 1; argv[i] && n < 124; i++) {
		int l = strlen(argv[i]);
		if (n + l + 1 > 124) break;
		if (n) tail[1 + n++] = ' ';
		memcpy(tail + 1 + n, argv[i], l);
		n += l;
	}
	tail[1 + n] = 0;
	tail[0] = (char)n;
	/* current directory in TOS form: C:\DIR\ */
	defdir[0] = 'A' + Dgetdrv();
	defdir[1] = ':';
	if (Dgetpath(defdir + 2, 0) < 0) defdir[2] = 0;
	if (!defdir[2]) strcpy(defdir + 2, "\\");
	else if (defdir[strlen(defdir) - 1] != '\\') strcat(defdir, "\\");
	/* environment block, so PATH etc. reach the program */
	for (ep = environ; *ep; ep++) envlen += strlen(*ep) + 1;
	env = malloc(envlen);
	if (env) {
		for (e = env, ep = environ; *ep; ep++) { strcpy(e, *ep); e += strlen(*ep) + 1; }
		*e = 0;
	}

	ap = appl_init();
	if (ap < 0) { free(env); return -1; }
	sw.newcmd = dosprog;
	sw.psetlimit = 0;
	sw.prenice = 0;
	sw.defdir = defdir;
	sw.env = env;
	ok = shel_write(1 | SW_DEFDIR | (env ? SW_ENVIRON : 0), 1, 0, (char *)&sw, tail);
	if (!ok) ok = shel_write(1, 1, 0, dosprog, tail);     /* older AES */
	appl_exit();
	free(env);
	return ok ? 0 : -1;
}
#else
static int gem_launch(const char *prog, char **argv) { (void)prog; (void)argv; return -1; }
#endif

/* explain why a command could not be run, as sh/bash do; returns the
 * exit status to use (127 not found, 126 found but not runnable) */
static int report_not_found(const char *name)
{
	struct stat st;
	if (!has_dir(name)) {
		fprintf(stderr, "msh: %s: command not found\n", name);
		return 127;
	}
	if (stat(name, &st) < 0) {
		fprintf(stderr, "msh: %s: No such file or directory\n", name);
		return 127;
	}
	if (S_ISDIR(st.st_mode)) fprintf(stderr, "msh: %s: Is a directory\n", name);
	else fprintf(stderr, "msh: %s: Permission denied\n", name);
	return 126;
}

/* ------------------------------------------------------------------ */
/* glob matching                                                       */
/* ------------------------------------------------------------------ */
static int match(const char *p, const char *s)
{
	for (; *p; p++, s++) {
		if (*p == '*') {
			while (p[1] == '*') p++;
			if (!p[1]) return 1;
			for (; *s; s++) if (match(p + 1, s)) return 1;
			return 0;
		}
		if (!*s) return 0;
		if (*p == '?') continue;
		if (*p == '[') {
			const char *q = p + 1;
			int neg = 0, ok = 0;
			if (*q == '!' || *q == '^') { neg = 1; q++; }
			while (*q && *q != ']') {
				int lo = *q == GLOBCHAR ? *++q : *q, hi = lo;
				if (q[1] == '-' && q[2] && q[2] != ']') { hi = q[2]; q += 2; }
				if (FOLD(*s) >= FOLD(lo) && FOLD(*s) <= FOLD(hi)) ok = 1;
				q++;
			}
			if (!*q) return 0;         /* unterminated: no match */
			if (ok == neg) return 0;
			p = q;
			continue;
		}
		if (*p == GLOBCHAR) p++;
		if (FOLD(*p) != FOLD(*s)) return 0;
	}
	return *s == 0;
}

static void strip_globchars(char *s)
{
	char *d = s;
	for (; *s; s++) if (*s != GLOBCHAR) *d++ = *s;
	*d = 0;
}

/* expand pattern into out; returns number of matches added */
static int glob_expand(const char *pat, strlist *out)
{
	const char *slash = 0, *p;
	char dir[512], prefix[512];
	DIR *d;
	struct dirent *e;
	int start = out->n, n;

	for (p = pat; *p; p++) {
		if (*p == GLOBCHAR && p[1]) { p++; continue; }
		if (*p == '/' || *p == '\\') slash = p;
	}
	if (slash) {
		n = slash - pat + 1;
		if (n >= (int)sizeof prefix) return 0;
		memcpy(prefix, pat, n);
		prefix[n] = 0;
		strcpy(dir, prefix);
		strip_globchars(dir);
		strip_globchars(prefix);
		pat = slash + 1;
		if (strpbrk(dir, "*?[")) return 0;   /* only the last component globs */
	} else {
		prefix[0] = 0;
		strcpy(dir, ".");
	}
	d = opendir(dir);
	if (!d) return 0;
	while ((e = readdir(d)) != 0) {
		if (e->d_name[0] == '.' && pat[0] != '.') continue;
		if (match(pat, e->d_name)) {
			char *r = xmalloc(strlen(prefix) + strlen(e->d_name) + 1);
			strcpy(r, prefix);
			strcat(r, e->d_name);
			ladd(out, r);
		}
	}
	closedir(d);
	n = out->n - start;
	if (n > 1) qsort(out->v + start, n, sizeof(char *), lcmp);
	return n;
}

/* ------------------------------------------------------------------ */
/* tokenizer                                                           */
/* ------------------------------------------------------------------ */
enum { T_WORD, T_PIPE, T_AND, T_OR, T_SEMI, T_BG,
       T_LT, T_GT, T_GTGT, T_ERRGT, T_ERRGTGT, T_ERR2OUT, T_ALLGT, T_OUT2ERR,
       T_EOF, T_ERROR };

typedef struct { int type; char *s; } token;

static const char *SPECIAL = " \t\n'\"\\$*?[|&;<>()#~";

static int tokenize(const char *line, token **out)
{
	int n = 0, cap = 32;
	token *t = xmalloc(cap * sizeof(token));
	const char *p = line;

	for (;;) {
		if (n + 2 > cap) {
			token *nt = xmalloc(cap * 2 * sizeof(token));
			memcpy(nt, t, n * sizeof(token));
			free(t);
			t = nt;
			cap *= 2;
		}
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
		t[n].s = 0;
		if (!*p || *p == '#') { t[n++].type = T_EOF; break; }

		if (*p == '|') { t[n++].type = p[1] == '|' ? (p++, T_OR) : T_PIPE; p++; continue; }
		if (*p == '&') {
			if (p[1] == '&') { t[n++].type = T_AND; p += 2; }
			else if (p[1] == '>') { t[n++].type = T_ALLGT; p += 2; }
			else { t[n++].type = T_BG; p++; }
			continue;
		}
		if (*p == ';') { t[n++].type = T_SEMI; p++; continue; }
		if (*p == '<') { t[n++].type = T_LT; p++; continue; }
		if (p[0] == '1' && p[1] == '>') p++;          /* 1> is the same as > */
		if (*p == '>') {
			if (p[1] == '>') { t[n++].type = T_GTGT; p += 2; }
			else if (p[1] == '&' && p[2] == '2') { t[n++].type = T_OUT2ERR; p += 3; }
			else if (p[1] == '&') { t[n++].type = T_ALLGT; p += 2; }
			else { t[n++].type = T_GT; p++; }
			continue;
		}
		if (p[0] == '2' && p[1] == '>') {
			if (p[2] == '&' && p[3] == '1') { t[n++].type = T_ERR2OUT; p += 4; }
			else if (p[2] == '>') { t[n++].type = T_ERRGTGT; p += 3; }
			else { t[n++].type = T_ERRGT; p += 2; }
			continue;
		}
		/* a word: keep it raw (quotes included) for later expansion */
		{
			str w;
			char q = 0;
			sinit(&w);
			while (*p) {
				if (q) {
					if (*p == q) q = 0;
					else if (q == '"' && *p == '\\' && p[1]) sadd(&w, *p++);
					sadd(&w, *p++);
					continue;
				}
				if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' ||
				    strchr("|&;<>", *p)) break;
				if (*p == '\'' || *p == '"') { q = *p; sadd(&w, *p++); continue; }
				if (*p == '\\' && p[1]) { sadd(&w, *p++); sadd(&w, *p++); continue; }
				sadd(&w, *p++);
			}
			if (q) {
				fprintf(stderr, "msh: unterminated %c quote\n", q);
				free(w.s);
				t[n].type = T_ERROR;
				t[n + 1].type = T_EOF;
				*out = t;
				return n + 2;
			}
			t[n].type = T_WORD;
			t[n++].s = w.s;
		}
	}
	*out = t;
	return n;
}

static void free_tokens(token *t, int n)
{
	int i;
	for (i = 0; i < n; i++) free(t[i].s);
	free(t);
}

/* ------------------------------------------------------------------ */
/* word expansion                                                      */
/* ------------------------------------------------------------------ */
typedef struct { str buf; int active; int globby; strlist *out; } fieldbuilder;

static void fb_start(fieldbuilder *f) { sinit(&f->buf); f->active = 0; f->globby = 0; }

static void fb_end(fieldbuilder *f)
{
	if (f->active || f->buf.len) {
		if (f->globby && glob_expand(f->buf.s, f->out) > 0) {
			free(f->buf.s);
		} else {
			strip_globchars(f->buf.s);
			ladd(f->out, f->buf.s);
		}
		fb_start(f);
	}
}

static void fb_lit(fieldbuilder *f, int c)       /* literal (quoted) char */
{
	if (c == '*' || c == '?' || c == '[') sadd(&f->buf, GLOBCHAR);
	sadd(&f->buf, c);
	f->active = 1;
}

static void fb_raw(fieldbuilder *f, int c)       /* unquoted char */
{
	if (c == '*' || c == '?' || c == '[') f->globby = 1;
	sadd(&f->buf, c);
	f->active = 1;
}

static const char *special_var(const char *name, char *tmp)
{
	if (!strcmp(name, "?")) { sprintf(tmp, "%d", last_status); return tmp; }
	if (!strcmp(name, "$")) { sprintf(tmp, "%d", (int)getpid()); return tmp; }
	if (!strcmp(name, "#")) { sprintf(tmp, "%d", pos_argc > 0 ? pos_argc - 1 : 0); return tmp; }
	if (isdigit((unsigned char)name[0]) && !name[1]) {
		int i = name[0] - '0';
		return i < pos_argc ? pos_args[i] : "";
	}
	return getenv(name);
}

/* parse a $name at s (s points after '$'); returns chars consumed */
static int var_name(const char *s, char *name, int max)
{
	int n = 0;
	if (*s == '{') {
		const char *e = strchr(s, '}');
		if (!e) return 0;
		n = e - s - 1;
		if (n >= max) n = max - 1;
		memcpy(name, s + 1, n);
		name[n] = 0;
		return e - s + 1;
	}
	if (strchr("?$#@*", *s) || isdigit((unsigned char)*s)) { name[0] = *s; name[1] = 0; return 1; }
	while ((isalnum((unsigned char)s[n]) || s[n] == '_') && n < max - 1) { name[n] = s[n]; n++; }
	name[n] = 0;
	return n;
}

static void expand_word(const char *w, strlist *out)
{
	fieldbuilder f;
	int dq = 0;
	const char *p = w;

	f.out = out;
	fb_start(&f);

	/* ~ and ~/... */
	if (p[0] == '~' && (p[1] == 0 || p[1] == '/' || p[1] == '\\')) {
		const char *h = getenv("HOME");
		if (h) { while (*h) fb_lit(&f, *h++); p++; }
	}
	while (*p) {
		char c = *p;
		if (!dq && c == '\'') {
			f.active = 1;
			for (p++; *p && *p != '\''; p++) fb_lit(&f, *p);
			if (*p) p++;
			continue;
		}
		if (c == '"') { dq = !dq; f.active = 1; p++; continue; }
		if (c == '\\' && p[1]) {
			if (dq) {
				if (strchr("$\"\\`", p[1])) { fb_lit(&f, p[1]); p += 2; }
				else { fb_lit(&f, '\\'); p++; }
			} else {
				if (strchr(SPECIAL, p[1])) { fb_lit(&f, p[1]); p += 2; }
				else { fb_raw(&f, '\\'); p++; }
			}
			continue;
		}
		if (c == '$') {
			char name[64], tmp[32];
			int n = var_name(p + 1, name, sizeof name);
			if (n == 0) { fb_raw(&f, '$'); p++; continue; }
			p += 1 + n;
			if (!strcmp(name, "@") || !strcmp(name, "*")) {
				int i;
				for (i = 1; i < pos_argc; i++) {
					const char *a = pos_args[i];
					if (i > 1) { if (dq && name[0] == '*') fb_lit(&f, ' '); else fb_end(&f); }
					while (*a) fb_lit(&f, *a++);
					f.active = 1;
				}
				continue;
			}
			{
				const char *v = special_var(name, tmp);
				if (!v) v = "";
				if (dq) { while (*v) fb_lit(&f, *v++); }
				else {
					for (; *v; v++) {
						if (*v == ' ' || *v == '\t' || *v == '\n') {
							fb_end(&f);
							while (v[1] == ' ' || v[1] == '\t' || v[1] == '\n') v++;
						} else fb_raw(&f, *v);
					}
				}
			}
			continue;
		}
		if (dq) fb_lit(&f, c); else fb_raw(&f, c);
		p++;
	}
	fb_end(&f);
	free(f.buf.s);
}

/* expand a word that must yield exactly one result (redirection target) */
static char *expand_one(const char *w)
{
	strlist l;
	char *r;
	linit(&l);
	expand_word(w, &l);
	if (l.n != 1) {
		fprintf(stderr, "msh: %s: ambiguous redirect\n", w);
		lfree(&l);
		return 0;
	}
	r = l.v[0];
	free(l.v);
	return r;
}

/* ------------------------------------------------------------------ */
/* parse structures                                                    */
/* ------------------------------------------------------------------ */
typedef struct { int type; const char *target; } redir;
typedef struct {
	const char *words[MAXARGS];
	int nwords;
	redir r[MAXREDIR];
	int nr;
} command;
typedef struct { command c[MAXCMDS]; int n; } pipeline;

static int parse_pipeline(token *t, int *ip, pipeline *pl)
{
	int i = *ip;
	command *c;
	pl->n = 0;
	for (;;) {
		if (pl->n >= MAXCMDS) { fprintf(stderr, "msh: pipeline too long\n"); return -1; }
		c = &pl->c[pl->n++];
		c->nwords = c->nr = 0;
		for (;;) {
			int ty = t[i].type;
			if (ty == T_WORD) {
				if (c->nwords < MAXARGS - 1) c->words[c->nwords++] = t[i].s;
				i++;
			} else if (ty == T_LT || ty == T_GT || ty == T_GTGT || ty == T_ERRGT ||
			           ty == T_ERRGTGT || ty == T_ALLGT) {
				if (t[i + 1].type != T_WORD) {
					fprintf(stderr, "msh: syntax error: missing file name after redirection\n");
					return -1;
				}
				if (c->nr < MAXREDIR) {
					c->r[c->nr].type = ty;
					c->r[c->nr++].target = t[i + 1].s;
				}
				i += 2;
			} else if (ty == T_ERR2OUT || ty == T_OUT2ERR) {
				if (c->nr < MAXREDIR) { c->r[c->nr].type = ty; c->r[c->nr++].target = 0; }
				i++;
			} else break;
		}
		if (c->nwords == 0 && c->nr == 0) {
			fprintf(stderr, "msh: syntax error near unexpected token\n");
			return -1;
		}
		if (t[i].type == T_PIPE) { i++; continue; }
		break;
	}
	*ip = i;
	return 0;
}

/* ------------------------------------------------------------------ */
/* redirections                                                        */
/* ------------------------------------------------------------------ */
/* apply redirections to the current process; returns -1 on error */
/* expand redirection targets (in the shell, before any fork) */
static int prepare_redirs(command *c, char **names)
{
	int k;
	for (k = 0; k < c->nr; k++) {
		names[k] = 0;
		if (c->r[k].type == T_ERR2OUT || c->r[k].type == T_OUT2ERR) continue;
		names[k] = expand_one(c->r[k].target);
		if (!names[k]) {
			while (--k >= 0) free(names[k]);
			return -1;
		}
	}
	return 0;
}

static void free_redirs(command *c, char **names)
{
	int k;
	for (k = 0; k < c->nr; k++) free(names[k]);
}

/* apply prepared redirections.  Only system calls here: this also runs
 * in vfork() children, which share the shell's memory on MiNT. */
static int do_redirs(command *c, char **names)
{
	int k;
	for (k = 0; k < c->nr; k++) {
		redir *r = &c->r[k];
		int fd, flags = 0, target = 1;
		if (r->type == T_ERR2OUT) { dup2(1, 2); continue; }
		if (r->type == T_OUT2ERR) { dup2(2, 1); continue; }
		switch (r->type) {
		case T_LT:      flags = O_RDONLY; target = 0; break;
		case T_GT:      flags = O_WRONLY | O_CREAT | O_TRUNC; target = 1; break;
		case T_GTGT:    flags = O_WRONLY | O_CREAT | O_APPEND; target = 1; break;
		case T_ERRGT:   flags = O_WRONLY | O_CREAT | O_TRUNC; target = 2; break;
		case T_ERRGTGT: flags = O_WRONLY | O_CREAT | O_APPEND; target = 2; break;
		case T_ALLGT:   flags = O_WRONLY | O_CREAT | O_TRUNC; target = 1; break;
		}
		fd = open(names[k], flags, 0666);
		if (fd < 0) {
			const char *e = strerror(errno);
			write(2, "msh: ", 5); write(2, names[k], strlen(names[k]));
			write(2, ": ", 2); write(2, e, strlen(e)); write(2, "\n", 1);
			return -1;
		}
		if (fd != target) { dup2(fd, target); close(fd); }
		if (r->type == T_ALLGT) dup2(1, 2);
	}
	return 0;
}

static int apply_redirs(command *c)
{
	char *names[MAXREDIR];
	int r;
	if (prepare_redirs(c, names) < 0) return -1;
	r = do_redirs(c, names);
	free_redirs(c, names);
	return r;
}

/* ------------------------------------------------------------------ */
/* terminal / signals                                                  */
/* ------------------------------------------------------------------ */
static void on_sigint(int sig) { (void)sig; got_int = 1; }
#ifdef WITH_MEAGRE
/* the AmigaDOS attention flags: MShell sends Ctrl-D, -E and -F to the
 * shell as these signals, Break D, E and F too */
static void on_sigflag(int sig)
{
	if (sig == SIGQUIT) got_quit = 1;
	else if (sig == SIGUSR1) got_eflag = 1;
	else got_fflag = 1;
}
#define on_sigquit on_sigflag
#else
#define on_sigquit on_sigint
#endif

/* waitpid() and kill() that also work under MagiC, where the shell
 * talks to the kernel directly (Pwaitpid, Pkill) */
static pid_t sh_waitpid(pid_t pid, int *st, int opts)
{
	if (tp_pexec_only()) return tp_wait(pid, st, (opts & WNOHANG) != 0);
	return waitpid(pid, st, opts);
}

static int sh_kill(pid_t pid, int sig)
{
#ifdef __MINT__
	if (tp_pexec_only()) {
		long r = Pkill(pid, sig);
		if (r < 0) { errno = ESRCH; return -1; }
		return 0;
	}
#endif
	return kill(pid, sig);
}

static void shell_signals(void)
{
	struct sigaction sa;
#ifdef __MINT__
	if (is_magic()) {
		/* straight to the kernel: MiNTLib only registers handlers with
		 * the kernel when it finds MiNT */
		Psignal(SIGINT, (long)on_sigint);
		Psignal(SIGQUIT, (long)on_sigquit);
#ifdef WITH_MEAGRE
		Psignal(SIGUSR1, (long)on_sigflag);
		Psignal(SIGUSR2, (long)on_sigflag);
#endif
		Psignal(SIGTSTP, (long)SIG_IGN);
		Psignal(SIGTTOU, (long)SIG_IGN);
		Psignal(SIGTTIN, (long)SIG_IGN);
		return;
	}
#endif
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_sigint;
	sigaction(SIGINT, &sa, 0);
	sa.sa_handler = on_sigquit;
	sigaction(SIGQUIT, &sa, 0);
#ifdef WITH_MEAGRE
	sa.sa_handler = on_sigflag;
	sigaction(SIGUSR1, &sa, 0);
	sigaction(SIGUSR2, &sa, 0);
#endif
	/* the shell itself must never be stopped by the terminal; children
	 * get the defaults back in child_signals() */
	signal(SIGTSTP, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
	signal(SIGTTIN, SIG_IGN);
}

/* for vfork() children about to exec: handlers are reset by exec anyway,
 * only the signals the shell ignores need resetting.  On MiNT this goes
 * straight to the kernel, because MiNTLib's signal() also updates a table
 * in memory that a vfork child shares with the shell. */
static void exec_signals(void)
{
#ifdef __MINT__
	Psignal(SIGTSTP, 0L);
	Psignal(SIGTTOU, 0L);
	Psignal(SIGTTIN, 0L);
#else
	signal(SIGTSTP, SIG_DFL);
	signal(SIGTTOU, SIG_DFL);
	signal(SIGTTIN, SIG_DFL);
#endif
}


static int tty_get(ttystate *t)
{
#ifdef __MINT__
	return Fcntl(tty_fd, (long)t, TIOCGETP) < 0 ? -1 : 0;
#else
	return tcgetattr(tty_fd, t);
#endif
}

static void tty_set(const ttystate *t)
{
#ifdef __MINT__
	Fcntl(tty_fd, (long)t, TIOCSETN);
#else
	tcsetattr(tty_fd, TCSANOW, t);
#endif
}

/* use_editor: 0 none, 1 on a terminal, 2 on MShell's plain pipes */
static void tty_restore(void)
{
	if (use_editor == 1) tty_set(&saved_tio);
	else if (use_editor == 2) put("\033]777;cooked\007");   /* MShell: edit lines yourself */
}

static void tty_raw(void)
{
	ttystate t = saved_tio;
	if (use_editor == 2) { put("\033]777;raw\007"); return; }  /* MShell: send keys as typed */
#ifdef __MINT__
	t.sg_flags = (t.sg_flags | SG_RAW) & ~(SG_ECHO | SG_CBREAK);
#else
	t.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
	t.c_iflag &= ~(IXON | ICRNL);
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
#endif
	tty_set(&t);
}

static int status_of(int st)
{
	if (WIFEXITED(st)) return WEXITSTATUS(st);
	if (WIFSIGNALED(st)) {
		int s = WTERMSIG(st);
		if (s != SIGINT && s != SIGPIPE) fprintf(stderr, "[killed by signal %d]\n", s);
		else if (s == SIGINT) put("\n");
		return 128 + s;
	}
	return 1;
}

/* ------------------------------------------------------------------ */
/* jobs                                                                */
/* ------------------------------------------------------------------ */
static job *job_new(const char *cmd)
{
	int i, maxid = 0;
	job *j = 0;
	for (i = 0; i < njobs; i++) {
		if (jobs[i]->used) { if (jobs[i]->id > maxid) maxid = jobs[i]->id; }
		else if (!j) j = jobs[i];
	}
	if (!j) {
		job **more = malloc((njobs + 1) * sizeof *more);
		j = malloc(sizeof *j);
		if (!more || !j) { free(more); free(j); return 0; }
		if (njobs) memcpy(more, jobs, njobs * sizeof *more);
		free(jobs);
		jobs = more;
		jobs[njobs++] = j;
	}
	memset(j, 0, sizeof *j);
	j->used = 1;
	j->id = maxid + 1;
	j->cmd = xstrdup(cmd ? cmd : "");
	return j;
}

static void job_free(job *j)
{
	if (cur_job == j->id) { cur_job = prev_job; prev_job = 0; }
	if (prev_job == j->id) prev_job = 0;
	free(j->cmd);
	j->used = 0;
}

static void job_current(job *j)
{
	if (cur_job != j->id) { prev_job = cur_job; cur_job = j->id; }
}

static job *job_by_id(int id)
{
	int i;
	for (i = 0; i < njobs; i++) if (jobs[i]->used && jobs[i]->id == id) return jobs[i];
	return 0;
}

static int job_alive(job *j)
{
	int i;
	for (i = 0; i < j->npids; i++) if (j->pst[i] != P_DEAD) return 1;
	return 0;
}

static void kill_job(job *j, int sig)
{
	int i;
	if (j->pgid > 0 && sh_kill(-j->pgid, sig) == 0) return;
	for (i = 0; i < j->npids; i++) if (j->pst[i] != P_DEAD) sh_kill(j->pids[i], sig);
}

static void print_job(job *j, const char *state)
{
	char mark = j->id == cur_job ? '+' : j->id == prev_job ? '-' : ' ';
	if (meagre_mode) {                /* RUN jobs are known by their process number */
#ifdef WITH_VMS
		fprintf(stderr, "%%DCL-I-SUBPROC, process %08X %s\r\n", j->npids ? (unsigned)j->pids[j->npids - 1] : 0, state);
#elif defined(WITH_CPM) || defined(WITH_DOS)
		fprintf(stderr, "\r\nProgram %s\r\n", state);
#else
		fprintf(stderr, "[CLI %d] %s\r\n", j->npids ? (int)j->pids[j->npids - 1] : 0, state);
#endif
		return;
	}
	fprintf(stderr, "[%d]%c  %-10s %s\r\n", j->id, mark, state, j->cmd);
}

/* note a status change of one process of job j */
static void job_update(job *j, int idx, int st)
{
	if (WIFSTOPPED(st)) {
		j->pst[idx] = P_STOP;
		j->stopped = 1;
		return;
	}
	j->pst[idx] = P_DEAD;
	if (idx == j->npids - 1) j->status = st;
}

/* wait until job j finishes or stops (blocking) */
static void wait_job(job *j)
{
	int i, st;
	for (i = 0; i < j->npids; i++) {
		pid_t r;
		if (j->pst[i] != P_RUN) continue;
		do r = sh_waitpid(j->pids[i], &st, WUNTRACED);
		while (r < 0 && errno == EINTR);
		if (r < 0) { j->pst[i] = P_DEAD; continue; }
		job_update(j, i, st);
		if (j->stopped) return;
	}
}

/* give the terminal to job j (or back to the shell with j == 0) */
static void give_terminal(job *j)
{
	if (!job_control) return;
	if (j) {
		if (j->have_tmodes) tty_set(&j->tmodes);
		tcsetpgrp(tty_fd, j->pgid);
	} else {
		tcsetpgrp(tty_fd, shell_pgid);
		tty_set(&saved_tio);
	}
}

/* wait for a foreground job; returns its exit status */
static int wait_foreground(job *j)
{
	int status;
	wait_job(j);
	if (job_control && j->stopped) {
		j->have_tmodes = tty_get(&j->tmodes) == 0;
	}
	give_terminal(0);
	if (j->stopped) {
		j->background = 1;
		j->reported_stop = 1;
		job_current(j);
		put("\n");
		print_job(j, "Stopped");
		return 128 + SIGTSTP;
	}
	status = status_of(j->status);
	job_free(j);
	return status;
}

/* continue job j in the foreground or background */
static int continue_job(job *j, int fg)
{
	int i;
	for (i = 0; i < j->npids; i++) if (j->pst[i] == P_STOP) j->pst[i] = P_RUN;
	j->stopped = 0;
	j->reported_stop = 0;
	if (fg) {
		j->background = 0;
		fprintf(stderr, "%s\n", j->cmd);
		give_terminal(j);
		kill_job(j, SIGCONT);
		return wait_foreground(j);
	}
	kill_job(j, SIGCONT);
	job_current(j);
	fprintf(stderr, "[%d]%c %s &\n", j->id, '+', j->cmd);
	return 0;
}

/* collect status changes of background jobs without blocking */
static int reap_jobs(int report)
{
	int i, k, st, printed = 0;
	for (i = 0; i < njobs; i++) {
		job *j = jobs[i];
		if (!j->used || !j->background) continue;
		for (k = 0; k < j->npids; k++) {
			if (j->pst[k] == P_DEAD) continue;
			if (sh_waitpid(j->pids[k], &st, WNOHANG | WUNTRACED) == j->pids[k]) job_update(j, k, st);
		}
		if (!job_alive(j)) {
			if (report == 2 && !printed) put("\r\033K");        /* clear the prompt line */
			if (report) {
				int st2 = j->status;
				printed++;
				if (WIFEXITED(st2) && WEXITSTATUS(st2) == 0) print_job(j, "Done");
				else if (WIFEXITED(st2)) {
					char b[24];
					sprintf(b, "Exit %d", WEXITSTATUS(st2));
					print_job(j, b);
				} else if (WIFSIGNALED(st2)) {
					char b[24];
					sprintf(b, "Killed(%d)", WTERMSIG(st2));
					print_job(j, b);
				} else print_job(j, "Done");
			}
			job_free(j);
		} else if (j->stopped && !j->reported_stop) {
			j->reported_stop = 1;
			job_current(j);
			if (report == 2 && !printed) put("\r\033K");
			if (report) { print_job(j, "Stopped"); printed++; }
		}
	}
	return printed;
}

/* MShell: the job list, for its menu on a tab (right-click on the tab):
 * OSC 777;jobs;LIST, LIST being "id state command" for each job (state
 * R running, S stopped), separated by RS (036).  Sent at the prompt when
 * it has changed; only with job control (none under MagiC) and not by
 * the MeagREDOS, DCL, CP/M and DOS personalities. */
static void report_jobs(void)
{
	static char last[240] = "-";
	char list[240], osc[260];
	int i, n = 0;
	if (!title_ok || meagre_mode || !job_control) return;
	list[0] = 0;
	for (i = 0; i < njobs; i++) {
		job *j = jobs[i];
		char cmd[36];
		int k;
		if (!j->used || !j->background) continue;
		for (k = 0; j->cmd && j->cmd[k] && k < (int)sizeof cmd - 1; k++)
			cmd[k] = (unsigned char)j->cmd[k] < ' ' ? ' ' : j->cmd[k];
		cmd[k] = 0;
		if (n + (int)strlen(cmd) + 12 >= (int)sizeof list) break;
		n += sprintf(list + n, "%s%d %c %s", n ? "\036" : "", j->id, j->stopped ? 'S' : 'R', cmd);
	}
	if (!strcmp(list, last)) return;
	strcpy(last, list);
	snprintf(osc, sizeof osc, "\033]777;jobs;%s\007", list);
	put(osc);
}

/* job spec: %n, %%, %+, %-, %prefix, or a plain number (job id) */
static job *find_job(const char *spec)
{
	int i;
	if (!spec || !strcmp(spec, "%") || !strcmp(spec, "%%") || !strcmp(spec, "%+"))
		return job_by_id(cur_job);
	if (!strcmp(spec, "%-")) return job_by_id(prev_job);
	if (spec[0] == '%') spec++;
	if (isdigit((unsigned char)spec[0])) return job_by_id(atoi(spec));
	for (i = 0; i < njobs; i++)
		if (jobs[i]->used && !strncmp(jobs[i]->cmd, spec, strlen(spec))) return jobs[i];
	return 0;
}

static int stopped_jobs(void)
{
	int i, n = 0;
	for (i = 0; i < njobs; i++) if (jobs[i]->used && jobs[i]->stopped) n++;
	return n;
}

/* the shell is leaving: hang up its jobs */
static void hangup_jobs(void)
{
	int i;
	for (i = 0; i < njobs; i++) if (jobs[i]->used) {
		kill_job(jobs[i], SIGHUP);
		if (jobs[i]->stopped) kill_job(jobs[i], SIGCONT);
	}
}

/* xterm-style title for MShell tabs (ESC ] 0 ; text BEL) */
static void set_title(const char *t)
{
	char buf[80];
	if (!title_ok) return;
	snprintf(buf, sizeof buf, "\033]0;%.40s\007", t);
	put(buf);
}

/* ------------------------------------------------------------------ */
/* builtins                                                            */
/* ------------------------------------------------------------------ */
static int run_line(const char *line);
static int run_file(const char *path, int quiet);
static void set_cwd_vars(const char *old);

typedef int (*bfunc)(int argc, char **argv);

static int b_cd(int argc, char **argv)
{
	char old[512];
	const char *d;
	if (!getcwd(old, sizeof old)) old[0] = 0;
	if (argc < 2) { d = getenv("HOME"); if (!d) d = "/"; }
	else if (!strcmp(argv[1], "-")) {
		d = getenv("OLDPWD");
		if (!d) { fprintf(stderr, "cd: OLDPWD not set\n"); return 1; }
		put(d); put("\n");
	} else d = argv[1];
	{
		/* "/dev/c" is the current folder of C: to MiNT (like "C:"); the
		 * user means the root of the drive, "/dev/c/" */
		static char root[16];
		const char *q = d;
		if ((q[0] == 'u' || q[0] == 'U') && q[1] == ':') q += 2;
		if ((q[0] == '/' || q[0] == '\\') && !strncasecmp(q + 1, "dev", 3) && (q[4] == '/' || q[4] == '\\') &&
		    isalpha((unsigned char)q[5]) && !q[6] && strlen(d) < sizeof root - 1) {
			sprintf(root, "%s%c", d, q[4]);
			d = root;
		}
	}
	if (chdir(d) < 0) {
		fprintf(stderr, "cd: %s: %s\n", d, strerror(errno));
		return 1;
	}
	set_cwd_vars(old);
	return 0;
}

static int b_pwd(int argc, char **argv)
{
	char buf[512];
	(void)argc; (void)argv;
	if (!getcwd(buf, sizeof buf)) { perror("pwd"); return 1; }
	put(buf); put("\n");
	return 0;
}

static int b_echo(int argc, char **argv)
{
	int i = 1, nl = 1, esc = 0;
	str o;
	while (i < argc && argv[i][0] == '-' && argv[i][1] && strspn(argv[i] + 1, "neE") == strlen(argv[i] + 1)) {
		const char *f;
		for (f = argv[i] + 1; *f; f++) {
			if (*f == 'n') nl = 0;
			else if (*f == 'e') esc = 1;
			else if (*f == 'E') esc = 0;
		}
		i++;
	}
	sinit(&o);
	for (; i < argc; i++) {
		const char *s = argv[i];
		for (; *s; s++) {
			if (esc && *s == '\\' && s[1]) {
				s++;
				switch (*s) {
				case 'n': sadd(&o, '\n'); break;
				case 't': sadd(&o, '\t'); break;
				case 'r': sadd(&o, '\r'); break;
				case 'a': sadd(&o, 7); break;
				case 'b': sadd(&o, 8); break;
				case 'e': sadd(&o, 27); break;
				case '\\': sadd(&o, '\\'); break;
				case 'c': write(1, o.s, o.len); free(o.s); return 0;
				default: sadd(&o, '\\'); sadd(&o, *s);
				}
			} else sadd(&o, *s);
		}
		if (i + 1 < argc) sadd(&o, ' ');
	}
	if (nl) sadd(&o, '\n');
	write(1, o.s, o.len);
	free(o.s);
	return 0;
}

static int b_export(int argc, char **argv)
{
	int i;
	if (argc < 2) {
		char **e;
		for (e = environ; *e; e++) { put("export "); put(*e); put("\n"); }
		return 0;
	}
	for (i = 1; i < argc; i++) {
		char *eq = strchr(argv[i], '=');
		if (eq) {
			*eq = 0;
			setenv(argv[i], eq + 1, 1);
			*eq = '=';
		} else if (!getenv(argv[i])) setenv(argv[i], "", 1);
	}
	return 0;
}

static int b_unset(int argc, char **argv)
{
	int i;
	for (i = 1; i < argc; i++) unsetenv(argv[i]);
	return 0;
}

static int b_set(int argc, char **argv)
{
	char **e;
	(void)argc; (void)argv;
	for (e = environ; *e; e++) { put(*e); put("\n"); }
	return 0;
}

static void leave(int code);

static int b_exit(int argc, char **argv)
{
	int code = argc > 1 ? atoi(argv[1]) : last_status;
	if (interactive && stopped_jobs() && exit_warned_at != cmd_count - 1) {
		fprintf(stderr, "There are stopped jobs.  Type exit again to leave anyway.\n");
		exit_warned_at = cmd_count;
		return 1;
	}
	leave(code);
	return 0;
}

static void save_history_file(void);

static int b_history(int argc, char **argv)
{
	int i, from = 0;
	char num[16];
	if (argc > 1 && !strcmp(argv[1], "-c")) {
		for (i = 0; i < hist_n; i++) free(history[i]);
		hist_n = 0;
		save_history_file();
		return 0;
	}
	if (argc > 1 && atoi(argv[1]) > 0 && atoi(argv[1]) < hist_n) from = hist_n - atoi(argv[1]);
	for (i = from; i < hist_n; i++) {
		sprintf(num, "%5d  ", i + 1);
		put(num); put(history[i]); put("\n");
	}
	return 0;
}

static const char *find_alias(const char *name)
{
	int i;
	for (i = 0; i < n_alias; i++) if (!strcmp(aliases[i].name, name)) return aliases[i].value;
	return 0;
}

static int b_alias(int argc, char **argv)
{
	int i, j;
	if (argc < 2) {
		for (i = 0; i < n_alias; i++) {
			put("alias "); put(aliases[i].name); put("='"); put(aliases[i].value); put("'\n");
		}
		return 0;
	}
	for (i = 1; i < argc; i++) {
		char *eq = strchr(argv[i], '=');
		if (!eq) {
			const char *v = find_alias(argv[i]);
			if (v) { put("alias "); put(argv[i]); put("='"); put(v); put("'\n"); }
			else { fprintf(stderr, "alias: %s: not found\n", argv[i]); return 1; }
			continue;
		}
		*eq = 0;
		for (j = 0; j < n_alias; j++) if (!strcmp(aliases[j].name, argv[i])) break;
		if (j == n_alias) {
			if (n_alias >= MAXALIAS) { fprintf(stderr, "alias: too many aliases\n"); return 1; }
			aliases[n_alias].name = xstrdup(argv[i]);
			n_alias++;
		} else free(aliases[j].value);
		aliases[j].value = xstrdup(eq + 1);
		*eq = '=';
	}
	return 0;
}

static int b_unalias(int argc, char **argv)
{
	int i, j;
	for (i = 1; i < argc; i++) {
		for (j = 0; j < n_alias; j++) if (!strcmp(aliases[j].name, argv[i])) break;
		if (j == n_alias) continue;
		free(aliases[j].name); free(aliases[j].value);
		aliases[j] = aliases[--n_alias];
	}
	return 0;
}

static int b_source(int argc, char **argv)
{
	if (argc < 2) { fprintf(stderr, "source: file name required\n"); return 2; }
	return run_file(argv[1], 0);
}

static int b_jobs(int argc, char **argv)
{
	int i, longf = argc > 1 && !strcmp(argv[1], "-l");
	reap_jobs(1);
	for (i = 0; i < njobs; i++) {
		job *j = jobs[i];
		char mark;
		if (!j->used || !j->background) continue;
		mark = j->id == cur_job ? '+' : j->id == prev_job ? '-' : ' ';
		if (longf) printf("[%d]%c %5d  %-10s %s\n", j->id, mark, (int)j->pids[0],
		                  j->stopped ? "Stopped" : "Running", j->cmd);
		else printf("[%d]%c  %-10s %s\n", j->id, mark, j->stopped ? "Stopped" : "Running", j->cmd);
	}
	fflush(stdout);
	return 0;
}

static int b_fg(int argc, char **argv)
{
	job *j = find_job(argc > 1 ? argv[1] : 0);
	if (!j) { fprintf(stderr, "fg: %s: no such job\n", argc > 1 ? argv[1] : "current"); return 1; }
	return continue_job(j, 1);
}

static int b_bg(int argc, char **argv)
{
	int i = 1, r = 0;
	do {
		job *j = find_job(i < argc ? argv[i] : 0);
		if (!j) { fprintf(stderr, "bg: %s: no such job\n", i < argc ? argv[i] : "current"); r = 1; }
		else if (!j->stopped) fprintf(stderr, "bg: job %d already in background\n", j->id);
		else continue_job(j, 0);
		i++;
	} while (i < argc);
	return r;
}

static const struct { const char *name; int sig; } signames[] = {
	{ "HUP", SIGHUP }, { "INT", SIGINT }, { "QUIT", SIGQUIT }, { "ILL", SIGILL },
	{ "TRAP", SIGTRAP }, { "ABRT", SIGABRT }, { "FPE", SIGFPE }, { "KILL", SIGKILL },
	{ "BUS", SIGBUS }, { "SEGV", SIGSEGV }, { "PIPE", SIGPIPE }, { "ALRM", SIGALRM },
	{ "TERM", SIGTERM }, { "STOP", SIGSTOP }, { "TSTP", SIGTSTP }, { "CONT", SIGCONT },
	{ "CHLD", SIGCHLD }, { "TTIN", SIGTTIN }, { "TTOU", SIGTTOU }, { "USR1", SIGUSR1 },
	{ "USR2", SIGUSR2 },
#ifdef SIGWINCH
	{ "WINCH", SIGWINCH },
#endif
	{ 0, 0 }
};

static int sig_number(const char *s)
{
	int i;
	if (isdigit((unsigned char)*s)) return atoi(s);
	if (!strncasecmp(s, "SIG", 3)) s += 3;
	for (i = 0; signames[i].name; i++) if (!strcasecmp(signames[i].name, s)) return signames[i].sig;
	return -1;
}

static int b_kill(int argc, char **argv)
{
	int i = 1, sig = SIGTERM, r = 0;
	if (argc > 1 && !strcmp(argv[1], "-l")) {
		for (i = 0; signames[i].name; i++) printf("%2d) SIG%-6s%s", signames[i].sig, signames[i].name,
		                                         (i % 4 == 3) ? "\n" : "  ");
		if (i % 4) printf("\n");
		fflush(stdout);
		return 0;
	}
	if (i < argc && !strcmp(argv[i], "-s") && i + 1 < argc) { sig = sig_number(argv[i + 1]); i += 2; }
	else if (i + 1 < argc && argv[i][0] == '-' && argv[i][1]) {
		sig = sig_number(argv[i] + 1);
		i++;
	}
	if (sig < 0) { fprintf(stderr, "kill: unknown signal\n"); return 2; }
	if (i >= argc) { fprintf(stderr, "usage: kill [-s sig | -sig] pid|%%job ...\n       kill -l\n"); return 2; }
	for (; i < argc; i++) {
		if (argv[i][0] == '%') {
			job *j = find_job(argv[i]);
			int cont;
			if (!j) { fprintf(stderr, "kill: %s: no such job\n", argv[i]); r = 1; continue; }
			kill_job(j, sig);
			/* a stopped job only gets a signal when it runs again (as bash,
			 * send SIGCONT after it), except the ones that act at once */
			cont = sig == SIGCONT;
			if (j->stopped && !cont && sig != SIGKILL && sig != SIGSTOP &&
			    sig != SIGTSTP && sig != SIGTTIN && sig != SIGTTOU) {
				kill_job(j, SIGCONT);
				cont = 1;
			}
			if (cont) {
				int k;
				for (k = 0; k < j->npids; k++) if (j->pst[k] == P_STOP) j->pst[k] = P_RUN;
				j->stopped = 0;
			}
		} else if (sh_kill((pid_t)atoi(argv[i]), sig) < 0) {
			fprintf(stderr, "kill: %s: %s\n", argv[i], strerror(errno));
			r = 1;
		}
	}
	return r;
}

static int b_wait(int argc, char **argv)
{
	int i, r = 0;
	if (argc > 1) {
		for (i = 1; i < argc; i++) {
			job *j = argv[i][0] == '%' ? find_job(argv[i]) : 0;
			if (!j && argv[i][0] != '%') {
				int k;
				pid_t pid = atoi(argv[i]);
				for (k = 0; k < njobs && !j; k++)
					if (jobs[k]->used && jobs[k]->pids[0] == pid) j = jobs[k];
				if (!j) {
					int st;
					if (sh_waitpid(pid, &st, 0) == pid) r = status_of(st);
					else { fprintf(stderr, "wait: %s: not a child\n", argv[i]); r = 127; }
					continue;
				}
			}
			if (!j) { fprintf(stderr, "wait: %s: no such job\n", argv[i]); r = 127; continue; }
			wait_job(j);
			if (!job_alive(j)) { r = status_of(j->status); job_free(j); }
		}
		return r;
	}
	for (i = 0; i < njobs; i++) {
		if (!jobs[i]->used || jobs[i]->stopped) continue;
		wait_job(jobs[i]);
		if (!job_alive(jobs[i])) { r = status_of(jobs[i]->status); job_free(jobs[i]); }
	}
	return r;
}

/* clear [-x]: the screen, and (in MShell, without -x) the scroll-back too */
static int b_clear(int argc, char **argv)
{
	put("\033E");
	if (getenv("MSTERM") && !(argc > 1 && !strcmp(argv[1], "-x"))) put("\033]777;clearsb\007");
	return 0;
}

static int b_true(int argc, char **argv) { (void)argc; (void)argv; return 0; }
static int b_false(int argc, char **argv) { (void)argc; (void)argv; return 1; }

/* test, [: 0 if it is so, 1 if not, 2 if that is no question */
static char **t_arg;
static int t_n, t_bad;

static long t_num(const char *s)
{
	char *e;
	long n = strtol(s, &e, 10);
	if (!*s || *e) { fprintf(stderr, "test: %s: not a number\n", s); t_bad = 1; }
	return n;
}

static int t_or(void);

static int t_one(void)
{
	static const char *const two[] = { "=", "==", "!=", "-eq", "-ne", "-lt", "-le", "-gt", "-ge", "-nt", "-ot", 0 };
	struct stat a, b;
	char *s;
	int i, r;

	if (t_n < 1) { t_bad = 1; return 0; }
	if (t_n >= 3) for (i = 0; two[i]; i++) if (!strcmp(t_arg[1], two[i])) {
		char *l = t_arg[0], *q = t_arg[2];
		t_arg += 3; t_n -= 3;
		switch (i) {
		case 0: case 1: return !strcmp(l, q);
		case 2: return strcmp(l, q) != 0;
		case 3: return t_num(l) == t_num(q);
		case 4: return t_num(l) != t_num(q);
		case 5: return t_num(l) <  t_num(q);
		case 6: return t_num(l) <= t_num(q);
		case 7: return t_num(l) >  t_num(q);
		case 8: return t_num(l) >= t_num(q);
		case 9:  return stat(l, &a) == 0 && (stat(q, &b) < 0 || a.st_mtime > b.st_mtime);
		default: return stat(q, &b) == 0 && (stat(l, &a) < 0 || a.st_mtime < b.st_mtime);
		}
	}
	s = *t_arg++; t_n--;
	if (!strcmp(s, "!") && t_n) return !t_one();
	if (!strcmp(s, "(") && t_n) {
		r = t_or();
		if (t_n < 1 || strcmp(*t_arg, ")")) { t_bad = 1; return 0; }
		t_arg++; t_n--;
		return r;
	}
	if (s[0] == '-' && s[1] && !s[2] && strchr("nzedfrwxsh", s[1]) && t_n) {
		char *q = *t_arg++;
		t_n--;
		if (s[1] == 'n') return *q != 0;
		if (s[1] == 'z') return !*q;
		if (stat(q, &a) < 0) return 0;
		switch (s[1]) {
		case 'd': return S_ISDIR(a.st_mode) != 0;
		case 'f': return S_ISREG(a.st_mode) != 0;
		case 's': return a.st_size > 0;
		case 'h': return 0;
		case 'w': return (a.st_mode & 0222) != 0;
		case 'x': return S_ISDIR(a.st_mode) || (a.st_mode & 0111);
		}
		return 1;
	}
	return *s != 0;
}

static int t_and(void)
{
	int r = t_one();
	while (t_n && !strcmp(*t_arg, "-a")) { t_arg++; t_n--; r = t_one() & r; }
	return r;
}

static int t_or(void)
{
	int r = t_and();
	while (t_n && !strcmp(*t_arg, "-o")) { t_arg++; t_n--; r = t_and() | r; }
	return r;
}

static int b_test(int argc, char **argv)
{
	int r;
	if (!strcmp(argv[0], "[")) {
		if (strcmp(argv[argc - 1], "]")) { fprintf(stderr, "[: ] is missing\n"); return 2; }
		argc--;
	}
	if (argc < 2) return 1;
	t_arg = argv + 1; t_n = argc - 1; t_bad = 0;
	r = t_or();
	if (t_n || t_bad) { if (!t_bad) fprintf(stderr, "test: %s: not understood\n", *t_arg); else if (t_n < 1) fprintf(stderr, "test: something is missing\n"); return 2; }
	return !r;
}
static int b_type(int argc, char **argv);
static int b_help(int argc, char **argv);

static const struct { const char *name; bfunc f; const char *help; } builtins[] = {
	{ "cd",      b_cd,      "cd [dir|-]          change directory" },
	{ "pwd",     b_pwd,     "pwd                 print working directory" },
	{ "echo",    b_echo,    "echo [-n] [-e] ...  print arguments" },
	{ "export",  b_export,  "export [N=V ...]    set environment variables" },
	{ "unset",   b_unset,   "unset NAME ...      remove variables" },
	{ "set",     b_set,     "set                 list variables" },
	{ "exit",    b_exit,    "exit [n]            leave the shell" },
	{ "history", b_history, "history [-c] [n]    list (or clear) the history" },
	{ "alias",   b_alias,   "alias [N=V ...]     define or list aliases" },
	{ "unalias", b_unalias, "unalias NAME ...    remove aliases" },
	{ "type",    b_type,    "type NAME ...       show what a name runs" },
	{ "which",   b_type,    "which NAME ...      same as type" },
	{ "source",  b_source,  "source FILE         run commands from FILE" },
	{ ".",       b_source,  ". FILE              same as source" },
	{ "jobs",    b_jobs,    "jobs [-l]           list jobs" },
	{ "fg",      b_fg,      "fg [%n]             continue a job in the foreground" },
	{ "bg",      b_bg,      "bg [%n]             continue a stopped job in the background" },
	{ "kill",    b_kill,    "kill [-sig] pid|%n  send a signal (kill -l lists them)" },
	{ "wait",    b_wait,    "wait [%n|pid]       wait for background jobs" },
	{ "clear",   b_clear,   "clear [-x]          clear the screen and scroll-back (-x: keep it)" },
	{ "test",    b_test,    "test EXPR | [ EXPR ] compare texts or numbers, or look at a file" },
	{ "[",       b_test,    "[ EXPR ]            the same as test" },
	{ "help",    b_help,    "help                this list" },
	{ "true",    b_true,    "true                return success" },
	{ "false",   b_false,   "false               return failure" },
	{ 0, 0, 0 }
};

static bfunc find_builtin(const char *name)
{
	int i;
	for (i = 0; builtins[i].name; i++) if (!strcmp(builtins[i].name, name)) return builtins[i].f;
	return 0;
}

static int b_type(int argc, char **argv)
{
	int i, r = 0;
	for (i = 1; i < argc; i++) {
		const char *a = find_alias(argv[i]);
		char *p;
		if (a) printf("%s is aliased to '%s'\n", argv[i], a);
		else if (find_builtin(argv[i])) printf("%s is a shell builtin\n", argv[i]);
		else if ((p = find_program(argv[i])) != 0) { printf("%s is %s\n", argv[i], p); free(p); }
		else { printf("%s: not found\n", argv[i]); r = 1; }
	}
	fflush(stdout);
	return r;
}

static int b_help(int argc, char **argv)
{
	int i;
	(void)argc; (void)argv;
	put("msh " VERSION " - builtins:\n");
	for (i = 0; builtins[i].name; i++) { put("  "); put(builtins[i].help); put("\n"); }
	put("Operators: | ; && || & < > >> 2> 2>> 2>&1 &>\n"
	    "Keys: arrows, ^A ^E ^K ^U ^W ^L, ^R searches history, Tab completes,\n"
	    "      ^C cancels, ^Z stops the running program (then fg / bg).\n"
	    "See: man msh\n");
	return 0;
}

static void set_cwd_vars(const char *old)
{
	char buf[512];
	if (old && *old) setenv("OLDPWD", old, 1);
	if (getcwd(buf, sizeof buf)) setenv("PWD", buf, 1);
}

/* ------------------------------------------------------------------ */
/* execution                                                           */
/* ------------------------------------------------------------------ */

/* expand a command's words (with alias substitution) */
static int is_assignment(const char *w)
{
	const char *p = w;
	if (!isalpha((unsigned char)*p) && *p != '_') return 0;
	while (isalnum((unsigned char)*p) || *p == '_') p++;
	return *p == '=';
}

/* expand a command's words (with alias substitution); leading NAME=value
 * words go to assigns as "NAME=value" */
static int expand_command(command *c, strlist *args, strlist *assigns)
{
	int i = 0;
	linit(args);
	linit(assigns);
	for (; i < c->nwords && is_assignment(c->words[i]); i++) {
		const char *eq = strchr(c->words[i], '=');
		strlist v;
		str a;
		int k;
		sinit(&a);
		for (k = 0; c->words[i] + k < eq + 1; k++) sadd(&a, c->words[i][k]);
		linit(&v);
		expand_word(eq + 1, &v);
		for (k = 0; k < v.n; k++) { if (k) sadd(&a, ' '); sadds(&a, v.v[k]); }
		lfree(&v);
		ladd(assigns, a.s);
	}
	if (i < c->nwords) {
		const char *a = find_alias(c->words[i]);
		if (a) {
			token *t;
			int n = tokenize(a, &t), k;
			for (k = 0; k < n && t[k].type == T_WORD; k++) expand_word(t[k].s, args);
			free_tokens(t, n);
			i++;
		}
	}
	for (; i < c->nwords; i++) expand_word(c->words[i], args);
	return args->n;
}

/* set assignments; if saved != 0 remember old values for restore_assigns */
static void set_assigns(strlist *assigns, strlist *saved)
{
	int i;
	if (saved) linit(saved);
	for (i = 0; i < assigns->n; i++) {
		char *eq = strchr(assigns->v[i], '=');
		*eq = 0;
		if (saved) {
			const char *old = getenv(assigns->v[i]);
			str o;
			sinit(&o);
			sadds(&o, assigns->v[i]);
			if (old) { sadd(&o, '='); sadds(&o, old); }
			ladd(saved, o.s);
		}
		setenv(assigns->v[i], eq + 1, 1);
		*eq = '=';
	}
}

static void restore_assigns(strlist *saved)
{
	int i;
	for (i = saved->n - 1; i >= 0; i--) {
		char *eq = strchr(saved->v[i], '=');
		if (eq) { *eq = 0; setenv(saved->v[i], eq + 1, 1); }
		else unsetenv(saved->v[i]);
	}
	lfree(saved);
}

/* the original text of command c (its words), for "msh -c" */
static char *command_text(command *c)
{
	str t;
	int k;
	sinit(&t);
	for (k = 0; k < c->nwords; k++) { if (k) sadd(&t, ' '); sadds(&t, c->words[k]); }
	return t.s;
}

/*
 * Run one pipeline.  In the foreground (bg == 0) wait for it and return
 * its exit status; in the background register it as a job and return 0.
 *
 * MiNT note: everything starts with vfork() + exec.  fork() is never
 * used: on an ST without an MMU, MiNT has to swap copies of the shell's
 * memory in and out for a forked child.  A builtin that has to run in a
 * child (in a pipeline or in the background) runs in a new "msh -c".
 */
/* MagiC: run one program to completion (Pexec mode 0) with its standard
 * handles pointed at in_fd/out_fd and its redirections applied.
 * Returns the exit code (0 for a GEM program handed to the AES),
 * -2 for a redirection error, or another negative error. */
static long magic_start(const char *prog, char **argv, int in_fd, int out_fd, int null_in,
                        command *c, char **rnames, int gem)
{
	int s0 = dup(0), s1 = dup(1), s2 = dup(2);
	long r = -1;
	if (in_fd >= 0) dup2(in_fd, 0);
	else if (null_in) {
		int fd = open("/dev/null", O_RDONLY);
		if (fd >= 0) { dup2(fd, 0); close(fd); }
	}
	if (out_fd >= 0) dup2(out_fd, 1);
	if (c && do_redirs(c, rnames) < 0) r = -2;
	else if (prog) r = gem ? (gem_launch(prog, argv) < 0 ? -1 : 0) : tp_spawn(0, prog, argv);
	if (s0 >= 0) { dup2(s0, 0); close(s0); }
	if (s1 >= 0) { dup2(s1, 1); close(s1); }
	if (s2 >= 0) { dup2(s2, 2); close(s2); }
	return r;
}

#if !defined(WITH_MEAGRE) && !defined(WITH_VMS) && !defined(WITH_CPM) && !defined(WITH_DOS)
/* A file that isn't a program: a script.  "#!/bin/msh" (or sh or bash, or
 * no #! line at all, as sh takes it) runs in a shell of ours;
 * "#!interpreter [arg]" naming anything else runs that.  Gives the program
 * to start and its argument list (static: safe after vfork, no malloc). */
static const char *script_argv(const char *prog, char **v, int n, char ***out)
{
	static char *sv[MAXARGS + 4];
	static char hb[130];
	char *interp = 0, *iarg = 0, *base, *q;
	int k = 0, i, fd = open(prog, O_RDONLY);
	if (fd >= 0) {
		int m = (int)read(fd, hb, sizeof hb - 1);
		close(fd);
		if (m > 2 && hb[0] == '#' && hb[1] == '!') {
			char *e;
			hb[m] = 0;
			for (e = hb + 2; *e == ' ' || *e == '\t'; e++) ;
			interp = e;
			while (*e && *e != ' ' && *e != '\t' && *e != '\r' && *e != '\n') e++;
			if (*e == ' ' || *e == '\t') {
				*e++ = 0;
				while (*e == ' ' || *e == '\t') e++;
				if (*e && *e != '\r' && *e != '\n') {
					iarg = e;
					while (*e && *e != '\r' && *e != '\n') e++;
				}
			}
			*e = 0;
			if (!*interp) interp = 0;
		}
	}
	if (interp) {
		base = interp;
		for (q = interp; *q; q++) if (*q == '/' || *q == '\\') base = q + 1;
		if (!strncasecmp(base, "msh", 3) || !strcasecmp(base, "sh") || !strcasecmp(base, "bash"))
			interp = 0;                          /* ours */
	}
	sv[k++] = interp ? interp : (char *)SHELL_NAME;
	if (interp && iarg) sv[k++] = iarg;
	sv[k++] = (char *)prog;
	for (i = 1; i < n && k < MAXARGS + 2; i++) sv[k++] = v[i];
	sv[k] = 0;
	*out = sv;
	return interp ? interp : self_path;
}
#endif

static int run_pipeline(pipeline *pl, const char *text, int bg)
{
	int last_status = 127;     /* MagiC: the last command has no process */
	int i, prev_rd = -1, status = 0;
	char mtmp[2][300];         /* MagiC: the temporary files between stages */
	job *j;
	pid_t pgid = 0;

	if (bg && tp_pexec_only()) {
		/* MagiC has no parallel Pexec we can rely on: run it now */
		fprintf(stderr, "%s: no background jobs under MagiC or TOS: running in the foreground\n", SHELL_NAME);
		bg = 0;
	}
	mtmp[0][0] = mtmp[1][0] = 0;

	/* single builtin (or bare redirection) in the foreground: in the shell */
	if (pl->n == 1 && !bg) {
		command *c = &pl->c[0];
		strlist args, assigns, saved;
		bfunc bf;
		expand_command(c, &args, &assigns);
		bf = args.n > 0 ? find_builtin(args.v[0]) : 0;
		if (bf || args.n == 0) {
			int s0 = dup(0), s1 = dup(1), s2 = dup(2);
			fflush(stdout);
			if (args.n == 0) set_assigns(&assigns, 0);     /* plain X=y */
			else set_assigns(&assigns, &saved);
			if (apply_redirs(c) < 0) status = 1;
			else if (bf) status = bf(args.n, args.v);
			if (args.n) restore_assigns(&saved);
			fflush(stdout); fflush(stderr);
			dup2(s0, 0); dup2(s1, 1); dup2(s2, 2);
			close(s0); close(s1); close(s2);
			lfree(&args);
			lfree(&assigns);
			return status;
		}
		lfree(&args);
		lfree(&assigns);
	}

	j = job_new(text);
	if (!j) { fprintf(stderr, "msh: no memory for another job\n"); return 1; }

	for (i = 0; i < pl->n; i++) {
		command *c = &pl->c[i];
		int pfd[2] = { -1, -1 }, gem = 0, in_redirected = 0, k;
		strlist args, assigns, saved;
		char *prog = 0, *rnames[MAXREDIR], *subtext = 0, *subargv[4];
		int not_found_status = 127;
		bfunc bf;
		pid_t pid;

		expand_command(c, &args, &assigns);
		set_assigns(&assigns, &saved);
		bf = args.n > 0 ? find_builtin(args.v[0]) : 0;
		if (bf) {
			/* a builtin in a child: a new shell runs it */
			subtext = command_text(c);
			subargv[0] = "msh"; subargv[1] = "-c"; subargv[2] = subtext; subargv[3] = 0;
			prog = self_path ? xstrdup(self_path) : 0;
		} else if (args.n > 0) {
			prog = find_program(args.v[0]);
			if (!prog) not_found_status = report_not_found(args.v[0]);
			else if ((gem = is_gem_program(prog)) != 0 && gem_elsewhere(&prog, &args)) gem = 0;
		}
		for (k = 0; k < c->nr; k++) if (c->r[k].type == T_LT) in_redirected = 1;
		if (i < pl->n - 1 && tp_pexec_only()) {
			/* MagiC: the stages run one after another, through a file */
			tp_tmpname(mtmp[i & 1], sizeof mtmp[0], "MSHP", i & 1);
			pfd[1] = open(mtmp[i & 1], O_WRONLY | O_CREAT | O_TRUNC, 0666);
			if (pfd[1] < 0) {
				fprintf(stderr, "%s: cannot create %s\n", SHELL_NAME, mtmp[i & 1]);
				restore_assigns(&saved);
				lfree(&assigns); lfree(&args); free(prog); free(subtext);
				break;
			}
		} else if (i < pl->n - 1 && pipe(pfd) < 0) {
			perror("msh: pipe");
			restore_assigns(&saved);
			lfree(&assigns); lfree(&args); free(prog); free(subtext);
			break;
		}
		if (prepare_redirs(c, rnames) < 0) {
			if (pfd[0] >= 0) { close(pfd[0]); close(pfd[1]); }
			restore_assigns(&saved);
			lfree(&assigns); lfree(&args); free(prog); free(subtext);
			break;
		}
		fflush(stdout); fflush(stderr);
		if (tp_pexec_only()) {
			long r = magic_start(prog, bf ? subargv : args.v, prev_rd, pfd[1],
			                     gem && !in_redirected && prev_rd < 0, c, rnames, gem);
#if !defined(WITH_MEAGRE) && !defined(WITH_VMS) && !defined(WITH_CPM) && !defined(WITH_DOS)
			if (r == -66 && prog && !bf && self_path) {       /* EPLFMT: a script */
				char **sv;
				const char *ip = script_argv(prog, args.v, args.n, &sv);
				r = magic_start(ip, sv, prev_rd, pfd[1], 0, c, rnames, 0);
			}
#endif
			int st = !prog ? (args.n ? not_found_status : 0)
			       : r == -2 ? 1 : r < 0 ? 126 : (int)(r & 0xff);
			pid = -2;                            /* finished already */
			if (r < 0 && r != -2 && prog)
				fprintf(stderr, "%s: %s: cannot run (error %ld)\n", SHELL_NAME, prog, r);
			if (i == pl->n - 1) last_status = st;
			if (pfd[1] >= 0) {
				/* the next stage reads what this one wrote */
				close(pfd[1]);
				pfd[1] = -1;
				pfd[0] = open(mtmp[i & 1], O_RDONLY);
			}
			if (i > 0 && mtmp[(i - 1) & 1][0]) {
				if (prev_rd >= 0) { close(prev_rd); prev_rd = -1; }
				unlink(mtmp[(i - 1) & 1]);
				mtmp[(i - 1) & 1][0] = 0;
			}
		} else if ((pid = vfork()) == 0) {
			/* only system calls from here on: we share the shell's memory */
			if (job_control || bg) {
				setpgid(0, pgid);
				if (job_control && !bg) tcsetpgrp(tty_fd, pgid ? pgid : getpid());
			}
			if (gem) {
				/* a GEM program must never be stopped by job control:
				 * stopped while it holds the screen, it would freeze GEM */
#ifdef __MINT__
				Psignal(SIGTSTP, (long)SIG_IGN);
				Psignal(SIGTTOU, (long)SIG_IGN);
				Psignal(SIGTTIN, (long)SIG_IGN);
#endif
			} else exec_signals();
			if (prev_rd >= 0) { dup2(prev_rd, 0); close(prev_rd); }
			else if ((bg || gem) && !in_redirected) {
				/* background jobs and GEM programs don't read the keyboard */
				int fd = open("/dev/null", O_RDONLY);
				if (fd >= 0 && fd != 0) { dup2(fd, 0); close(fd); }
			}
			if (pfd[1] >= 0) { dup2(pfd[1], 1); close(pfd[1]); close(pfd[0]); }
			if (do_redirs(c, rnames) < 0) _exit(1);
			if (!prog) _exit(args.n ? not_found_status : 0);
			execv(prog, bf ? subargv : args.v);
#if !defined(WITH_MEAGRE) && !defined(WITH_VMS) && !defined(WITH_CPM) && !defined(WITH_DOS)
			/* not a program: a script (a kernel that runs #! itself gives
			 * ENOENT when the line names an interpreter that isn't there) */
			if ((errno == ENOEXEC || (errno == ENOENT && access(prog, F_OK) == 0)) && !bf && self_path) {
				char **sv;
				const char *ip = script_argv(prog, args.v, args.n, &sv);
				execv(ip, sv);
				errno = ENOEXEC;
			}
#endif
			{
				const char *e = strerror(errno);
				write(2, "msh: ", 5); write(2, prog, strlen(prog));
				write(2, ": ", 2); write(2, e, strlen(e)); write(2, "\n", 1);
			}
			_exit(126);
		}
		if (pid == -2) ;
		else if (pid < 0) perror("msh: vfork");
		else {
			if ((job_control || bg) && !tp_pexec_only()) {
				if (!pgid) pgid = pid;
				setpgid(pid, pgid);
			}
			j->pids[j->npids] = pid;
			j->pst[j->npids++] = P_RUN;
		}
		if (prev_rd >= 0) close(prev_rd);
		if (pfd[1] >= 0) close(pfd[1]);
		prev_rd = pfd[0];
		free_redirs(c, rnames);
		restore_assigns(&saved);
		lfree(&assigns);
		lfree(&args);
		free(prog);
		free(subtext);
	}
	if (prev_rd >= 0) close(prev_rd);
	for (i = 0; i < 2; i++) if (mtmp[i][0]) unlink(mtmp[i]);

	j->pgid = pgid;
	if (j->npids == 0) { job_free(j); return last_status; }
	if (bg) {
		j->background = 1;
		job_current(j);
		if (interactive) {
#ifdef WITH_VMS
			if (meagre_mode) fprintf(stderr, "%%DCL-S-SPAWNED, process %08X spawned\n", (unsigned)j->pids[j->npids - 1]);
#elif defined(WITH_CPM) || defined(WITH_DOS)
			if (meagre_mode) fprintf(stderr, "Program %d started\n", (int)j->pids[j->npids - 1]);
#else
			if (meagre_mode) fprintf(stderr, "[CLI %d]\n", (int)j->pids[j->npids - 1]);
#endif
			else fprintf(stderr, "[%d] %d\n", j->id, (int)j->pids[j->npids - 1]);
		}
		return 0;
	}
	if (job_control) tcsetpgrp(tty_fd, pgid);
	status = wait_foreground(j);
	got_int = 0;
	return status;
}

/* run text in a new "msh -c" as a background job (for lists like a && b &) */
static int spawn_background_shell(const char *text)
{
	char *argv2[4];
	char *t = xstrdup(text);
	job *j;
	pid_t pid;
	if (!self_path) { fprintf(stderr, "msh: cannot find msh to run '%s' in the background\n", text); free(t); return 1; }
	j = job_new(text);
	if (!j) { fprintf(stderr, "msh: no memory for another job\n"); free(t); return 1; }
	argv2[0] = "msh"; argv2[1] = "-c"; argv2[2] = t; argv2[3] = 0;
	fflush(stdout); fflush(stderr);
	if (tp_pexec_only()) {
		/* no background jobs under MagiC: run it now */
		long r;
		fprintf(stderr, "%s: no background jobs under MagiC or TOS: running in the foreground\n", SHELL_NAME);
		job_free(j);
		r = magic_start(self_path, argv2, -1, -1, 0, 0, 0, 0);
		free(t);
		if (r < 0) { fprintf(stderr, "%s: cannot start %s (error %ld)\n", SHELL_NAME, self_path, r); return 1; }
		return (int)(r & 0xff);
	}
	pid = vfork();
	if (pid == 0) {
		int fd;
		setpgid(0, 0);
		exec_signals();
		fd = open("/dev/null", O_RDONLY);
		if (fd >= 0 && fd != 0) { dup2(fd, 0); close(fd); }
		execv(self_path, argv2);
		_exit(126);
	}
	free(t);
	if (pid < 0) { perror("msh: vfork"); job_free(j); return 1; }
	setpgid(pid, pid);
	j->pgid = pid;
	j->pids[0] = pid;
	j->pst[0] = P_RUN;
	j->npids = 1;
	j->background = 1;
	job_current(j);
	if (interactive) fprintf(stderr, "[%d] %d\n", j->id, (int)pid);
	return 0;
}

/* text of tokens [a, b) for job listings */
static char *tokens_text(token *t, int a, int b)
{
	static const char *op[] = { "", "|", "&&", "||", ";", "&", "<", ">", ">>", "2>", "2>>", "2>&1", "&>", "1>&2" };
	str s;
	int i;
	sinit(&s);
	for (i = a; i < b; i++) {
		if (i > a) sadd(&s, ' ');
		if (t[i].type == T_WORD) sadds(&s, t[i].s);
		else if (t[i].type < (int)(sizeof op / sizeof op[0])) sadds(&s, op[t[i].type]);
	}
	return s.s;
}

/* run an and-or list t[a..b) (connected by && / ||) */
static int run_andor(token *t, int a, int b)
{
	int i = a, status = 0, skip = 0;
	pipeline *pl = xmalloc(sizeof(pipeline));
	while (i < b) {
		int start = i;
		if (parse_pipeline(t, &i, pl) < 0) { free(pl); return 2; }
		if (!skip) {
			char *txt = tokens_text(t, start, i);
			status = run_pipeline(pl, txt, 0);
			free(txt);
		}
		if (status == 128 + SIGTSTP && job_control) break;   /* stopped: abandon the list */
		last_status = status;
		if (got_int) break;
		if (i >= b) break;
		if (t[i].type == T_AND) skip = status != 0;
		else if (t[i].type == T_OR) skip = status == 0;
		i++;
	}
	free(pl);
	return status;
}

/* is t[a..b) a single pipeline (no && or ||)? */
static int single_pipeline(token *t, int a, int b)
{
	int k;
	for (k = a; k < b; k++) if (t[k].type == T_AND || t[k].type == T_OR) return 0;
	return 1;
}

static int run_line(const char *line)
{
	token *t;
	int n = tokenize(line, &t), i = 0, status = last_status;

	if (n > 0 && t[n - 1].type == T_EOF && n >= 2 && t[n - 2].type == T_ERROR) {
		free_tokens(t, n);
		return last_status = 2;
	}
	while (t[i].type != T_EOF) {
		int a = i, bg;
		while (t[i].type != T_EOF && t[i].type != T_SEMI && t[i].type != T_BG) i++;
		bg = t[i].type == T_BG;
		if (i > a) {
			if (bg) {
				char *txt = tokens_text(t, a, i);
				if (single_pipeline(t, a, i)) {
					/* start the pipeline's programs directly */
					pipeline *pl = xmalloc(sizeof(pipeline));
					int k = a;
					if (parse_pipeline(t, &k, pl) == 0) status = run_pipeline(pl, txt, 1);
					else status = 2;
					free(pl);
				} else status = spawn_background_shell(txt);
				free(txt);
			} else {
				status = run_andor(t, a, i);
			}
			last_status = status;
		} else if (t[i].type != T_EOF) {
			fprintf(stderr, "msh: syntax error near '%s'\n", bg ? "&" : ";");
			last_status = status = 2;
			break;
		}
		if (got_int) { got_int = 0; break; }
		if (t[i].type != T_EOF) i++;
	}
	free_tokens(t, n);
	return status;
}

/* ------------------------------------------------------------------ */
/* line editor                                                         */
/* ------------------------------------------------------------------ */
static char prompt_buf[512];

static const char *make_prompt(void)
{
	const char *ps1 = getenv("PS1"), *p;
	char cwd[256], *home = getenv("HOME");
	str o;
	if (meagre_mode) return meagre_prompt();
	if (!ps1) ps1 = "msh:\\w\\$ ";
	if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "?");
	sinit(&o);
	for (p = ps1; *p; p++) {
		if (*p != '\\' || !p[1]) { sadd(&o, *p); continue; }
		p++;
		switch (*p) {
		case 'w':
			if (home && *home && strlen(home) > 1 && !strncmp(cwd, home, strlen(home))) {
				sadd(&o, '~'); sadds(&o, cwd + strlen(home));
			} else sadds(&o, cwd);
			break;
		case 'W': {
			char *b = strrchr(cwd, '/');
			char *b2 = strrchr(cwd, '\\');
			if (b2 > b) b = b2;
			sadds(&o, b && b[1] ? b + 1 : cwd);
			break;
		}
		case 'u': { const char *u = getenv("USER"); if (!u) u = getenv("LOGNAME"); sadds(&o, u ? u : "user"); break; }
		case 'h': { const char *h = getenv("HOSTNAME"); sadds(&o, h ? h : "atari"); break; }
		case '$': sadd(&o, getuid() == 0 ? '#' : '$'); break;
		case 'n': sadd(&o, '\n'); break;
		case 'e': sadd(&o, 27); break;
		case '\\': sadd(&o, '\\'); break;
		default: sadd(&o, '\\'); sadd(&o, *p);
		}
	}
	strncpy(prompt_buf, o.s, sizeof prompt_buf - 1);
	prompt_buf[sizeof prompt_buf - 1] = 0;
	free(o.s);
	return prompt_buf;
}

static const char *last_line_of(const char *s)
{
	const char *p = strrchr(s, '\n');
	return p ? p + 1 : s;
}

/* What the terminal shows of the line being edited, so that a key
 * sends only what changed: on a 68000 every character MShell draws
 * costs, and redrawing the prompt and the whole line on every key made
 * typing slow.
 *
 * A line longer than the window wraps onto the next screen lines, so the
 * cursor is moved by row and column: character i of the line is at
 * plen + i from the start of the prompt's last line (lw columns a row).
 * \b and \r only move within a row; rows are crossed with ESC A, or by
 * writing the characters on the way.  A row that is filled exactly
 * leaves the cursor waiting at its end in MShell (and on the next row on
 * other terminals), so after such output one character is written again
 * and backed over: then the cursor is at the start of the next row on
 * both. */
static int term_cols(void);
static char shown[LINEMAX];
static int shown_len, shown_pos;
static int lw = 80;                 /* the terminal's width */
static int plen;                    /* the visible width of the prompt's last line */

/* the visible width of a prompt line (VT52 escapes take no room) */
static int vis_width(const char *t)
{
	int n = 0;
	while (*t) {
		if (*t == 27 && t[1]) {
			if (t[1] == 'Y') { t += t[2] && t[3] ? 4 : 2; continue; }
			if (t[1] == 'b' || t[1] == 'c') { t += t[2] ? 3 : 2; continue; }
			if (t[1] == ']') { t += 2; while (*t && *t != 7) t++; if (*t) t++; continue; }
			t += 2;
			continue;
		}
		if ((unsigned char)*t >= 32) n++;
		t++;
	}
	return n;
}

/* after writing up to character at: a row filled exactly? (see above) */
static void lw_norm(str *o, const char *buf, int len, int at)
{
	if (plen + at > 0 && (plen + at) % lw == 0) {
		sadd(o, at < len ? buf[at] : ' ');
		sadd(o, '\b');
	}
}

/* the cursor from character from to character to of the line */
static void lw_move(str *o, const char *buf, int len, int from, int to)
{
	int a = plen + from, b = plen + to, ra = a / lw, ca = a % lw, rb = b / lw, cb = b % lw, i;
	if (to == from) return;
	if (to > from) {
		/* forwards: write what is there (it crosses rows by itself) */
		for (i = from; i < to; i++) sadd(o, buf[i]);
		lw_norm(o, buf, len, to);
		return;
	}
	while (ra > rb) { sadds(o, "\033A"); ra--; }
	if (cb < ca) {
		if (ca - cb > 2 * cb + 1) { sadd(o, '\r'); for (i = 0; i < cb; i++) sadds(o, "\033C"); }
		else for (i = ca; i > cb; i--) sadd(o, '\b');
	} else for (i = ca; i < cb; i++) sadds(o, "\033C");
}

/* the line on the screen becomes buf: only the part from the first
 * change is written, then the cursor is put at pos */
static void update_line(const char *buf, int len, int pos)
{
	str o;
	int d = 0, cur = shown_pos;
	sinit(&o);
	while (d < len && d < shown_len && buf[d] == shown[d]) d++;
	if (d < len || d < shown_len) {
		lw_move(&o, shown, shown_len, cur, d);       /* (up to d both are the same) */
		for (cur = d; cur < len; cur++) sadd(&o, buf[cur]);
		lw_norm(&o, buf, len, len);
		if (len < shown_len) sadds(&o, "\033J");   /* what is left of the old line, rows too */
		cur = len;
	}
	lw_move(&o, buf, len, cur, pos);
	if (o.len) write(1, o.s, o.len);
	free(o.s);
	memcpy(shown, buf, len);
	shown_len = len;
	shown_pos = pos;
}

/* The prompt and the line drawn again, from the start of a row: the whole
 * prompt (whole: after ^L, a list of completions, a job's report), or
 * only its last line, at the start of the row it was on. */
static void redraw_line(const char *prompt, const char *buf, int len, int pos, int whole)
{
	str o;
	lw = term_cols();
	plen = vis_width(last_line_of(prompt));
	sinit(&o);
	if (!whole) sadd(&o, '\r');
	sadds(&o, whole ? prompt : last_line_of(prompt));
	lw_norm(&o, buf, len, 0);
	sadds(&o, "\033J");                           /* whatever was after it, rows too */
	write(1, o.s, o.len);
	free(o.s);
	shown_len = shown_pos = 0;
	update_line(buf, len, pos);
}

/* the cursor to the start of the prompt's last line (to draw over it) */
static void to_line_start(void)
{
	str o;
	int r = (plen + shown_pos) / lw;
	sinit(&o);
	while (r-- > 0) sadds(&o, "\033A");
	sadd(&o, '\r');
	write(1, o.s, o.len);
	free(o.s);
	shown_pos = 0;
}

/* the cursor after the end of the line, then a new line (Return, ^C) */
static void to_line_end(const char *extra)
{
	str o;
	sinit(&o);
	lw_move(&o, shown, shown_len, shown_pos, shown_len);
	sadds(&o, extra);
	write(1, o.s, o.len);
	free(o.s);
	shown_pos = shown_len;
}

static int add_history_mem(const char *line)
{
	if (!*line) return 0;
	if (hist_n && !strcmp(history[hist_n - 1], line)) return 0;
	if (hist_n == HISTMAX) {
		free(history[0]);
		memmove(history, history + 1, (HISTMAX - 1) * sizeof(char *));
		hist_n--;
	}
	history[hist_n++] = xstrdup(line);
	return 1;
}

/* remember a line, and append it to the history file */
/* is a key waiting? (waits up to ms milliseconds) */
static int key_waiting(int ms)
{
	fd_set fds;
	struct timeval tv;
	int i, any = 0;
	for (i = 0; i < njobs; i++) if (jobs[i]->used && jobs[i]->background) any = 1;
	if (!any) return 1;                         /* nothing to watch: just read */
#ifdef __MINT__
	if (is_magic()) {
		/* MagiC: Fselect straight away (handles 0-31 only, ours is 0) */
		long m = 1L << tty_fd;
		return Fselect(ms, &m, 0L, 0L) != 0;
	}
#endif
	FD_ZERO(&fds);
	FD_SET(tty_fd, &fds);
	tv.tv_sec = ms / 1000;
	tv.tv_usec = (ms % 1000) * 1000L;
	return select(tty_fd + 1, &fds, 0, 0, &tv) != 0;   /* error: don't spin */
}

static void add_history(const char *line)
{
	if (add_history_mem(line) && hist_file[0]) {
		FILE *f = fopen(hist_file, "a");
		if (f) { fprintf(f, "%s\n", line); fclose(f); }
	}
}

static void save_history_file(void)
{
	FILE *f;
	int i;
	if (!hist_file[0] || !(f = fopen(hist_file, "w"))) return;
	for (i = 0; i < hist_n; i++) fprintf(f, "%s\n", history[i]);
	fclose(f);
}

/* load the history file; rewrite it if it has grown long */
static void load_history_file(void)
{
	FILE *f;
	char line[LINEMAX];
	int lines = 0;
	if (!hist_file[0] || !(f = fopen(hist_file, "r"))) return;
	while (fgets(line, sizeof line, f)) {
		char *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		add_history_mem(line);
		lines++;
	}
	fclose(f);
	if (lines > 2 * HISTMAX) save_history_file();
}

static int term_cols(void)
{
	const char *c = getenv("COLUMNS");
	int n = c ? atoi(c) : 0;
#ifdef TIOCGWINSZ
	struct winsize ws;
	if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) n = ws.ws_col;
#endif
	return n > 0 ? n : 80;
}

/* collect completion candidates for word (first = command position) */
/* is the file system holding dir case-insensitive (TOS/FAT)? */
static int case_blind(const char *dir)
{
#ifdef __MINT__
	return Dpathconf(dir, 6) == 1;          /* DP_CASE: 1 = not case sensitive */
#else
	(void)dir;
	return 0;
#endif
}

/* TOS drives report 8.3 names in upper case: show them in lower case
 * unless the user typed upper case */
static char *fit_case(const char *name, const char *typed, int blind)
{
	char *r = xstrdup(name);
	const char *p;
	int has_lower = 0, typed_upper = 0;
	if (!blind) return r;
	for (p = name; *p; p++) if (islower((unsigned char)*p)) has_lower = 1;
	for (p = typed; *p; p++) if (isupper((unsigned char)*p)) typed_upper = 1;
	if (!has_lower && !typed_upper) {
		char *q;
		for (q = r; *q; q++) *q = tolower((unsigned char)*q);
	}
	return r;
}

enum { C_FILES, C_COMMANDS, C_DIRS };

static void completions(const char *word, int mode, strlist *out)
{
	const char *slash = 0, *p;
	char dir[512];
	const char *base;
	DIR *d;
	struct dirent *e;
	int i, first = mode == C_COMMANDS;
	char dsep = strchr(word, '\\') ? '\\' : '/';
	char hostdir[512];
	const char *odir;

	/* in ASH, VSH and CPM a device or drive ("RAM:", "SYS$LOGIN:", "[.SUB]",
	 * "B:") ends the folder part too */
	for (p = word; *p; p++)
		if (*p == '/' || *p == '\\' || (meagre_mode && (*p == ':' || *p == ']'))) slash = p;
	if (slash) {
		int n = slash - word + 1;
		memcpy(dir, word, n);
		dir[n] = 0;
		base = slash + 1;
	} else {
		strcpy(dir, ".");
		base = word;
	}

	if (first && !slash) {
		/* builtins and programs on PATH, executable extension dropped */
		char pdir[256];
		const char *path = getenv("PATH");
		if (meagre_mode) meagre_complete_cmds(base, out);
		else for (i = 0; builtins[i].name; i++)
			if (!strncmp(builtins[i].name, base, strlen(base))) ladd(out, xstrdup(builtins[i].name));
		for (i = 0; i < n_alias; i++)
			if (!strncmp(aliases[i].name, base, strlen(base))) ladd(out, xstrdup(aliases[i].name));
		while (path && path_next(&path, pdir, sizeof pdir)) {
			int blind;
			d = opendir(pdir);
			if (!d) continue;
			blind = case_blind(pdir);
			while ((e = readdir(d)) != 0) {
				char name[256], *dot;
				if (e->d_name[0] == '.' || FNCMP(e->d_name, base, strlen(base))) continue;
				strncpy(name, e->d_name, sizeof name - 1);
				name[sizeof name - 1] = 0;
				dot = strrchr(name, '.');
				if (dot) {
					int k, ok = 0;
					for (k = 1; exe_ext[k]; k++) if (!strcasecmp(dot, exe_ext[k])) ok = 1;
					if (!ok) continue;
					*dot = 0;
				}
#ifndef __MINT__
				else {
					char full[512];
					snprintf(full, sizeof full, "%s/%s", pdir, name);
					if (!is_runnable(full)) continue;
				}
#endif
				ladd(out, fit_case(name, base, blind));
			}
			closedir(d);
		}
		/* also sub-directories of the current one, for ./prog and dir/prog */
		d = opendir(".");
		if (d) {
			int blind = case_blind(".");
			while ((e = readdir(d)) != 0) {
				struct stat st;
				if (e->d_name[0] == '.' || FNCMP(e->d_name, base, strlen(base))) continue;
				if (stat(e->d_name, &st) == 0 && S_ISDIR(st.st_mode)) {
					char *r = fit_case(e->d_name, base, blind), *r2 = xmalloc(strlen(r) + 2);
					sprintf(r2, "%s%c", r, dsep);
					free(r);
					ladd(out, r2);
				}
			}
			closedir(d);
		}
	} else {
		int blind;
		/* the personality's own path (RAM:, [.SUB], B:) as a host folder */
		odir = dir;
		if (meagre_mode && slash && meagre_complete_dir(dir, hostdir, sizeof hostdir, &dsep)) odir = hostdir;
		d = opendir(odir);
		if (!d) return;
		blind = case_blind(odir);
		while ((e = readdir(d)) != 0) {
			char full[600], *r;
			struct stat st;
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			if (e->d_name[0] == '.' && base[0] != '.') continue;
			if (FNCMP(e->d_name, base, strlen(base))) continue;
			if (odir == hostdir) {
				size_t hl = strlen(hostdir);
				snprintf(full, sizeof full, "%s%s%s", hostdir, hl && hostdir[hl - 1] != '/' && hostdir[hl - 1] != '\\' ? "/" : "", e->d_name);
			} else snprintf(full, sizeof full, "%s%s", slash ? dir : "", e->d_name);
			{
				int isdir = stat(full, &st) == 0 && S_ISDIR(st.st_mode);
				char *n;
				if (mode == C_DIRS && !isdir) continue;
				n = fit_case(e->d_name, base, blind);
				r = xmalloc(strlen(n) + 2);
				strcpy(r, n);
				free(n);
				if (isdir && dsep) { size_t l = strlen(r); r[l] = dsep; r[l + 1] = 0; }
			}
			ladd(out, r);
		}
		closedir(d);
	}
	if (out->n > 1) {
		qsort(out->v, out->n, sizeof(char *), lcmp);
		/* drop duplicates */
		for (i = 1; i < out->n; ) {
			if (!strcmp(out->v[i], out->v[i - 1])) {
				free(out->v[i]);
				memmove(out->v + i, out->v + i + 1, (out->n - i) * sizeof(char *));
				out->n--;
			} else i++;
		}
	}
}

static void complete(char *buf, int *len, int *pos, int max, const char *prompt)
{
	int ws = *pos, first = 1, i, common, blen, mode, cmd_start, listed = 0;
	char word[512], cmd[32];
	strlist l;
	const char *base, *p;

	while (ws > 0 && buf[ws - 1] != ' ' && buf[ws - 1] != '\t' && !strchr("|;&<>", buf[ws - 1])) ws--;
	for (i = ws - 1; i >= 0; i--) {
		if (strchr("|;&", buf[i])) break;
		if (buf[i] != ' ' && buf[i] != '\t') { first = 0; break; }
	}
	/* the command word of this part of the line */
	for (cmd_start = ws; cmd_start > 0 && !strchr("|;&", buf[cmd_start - 1]); cmd_start--) ;
	while (buf[cmd_start] == ' ' || buf[cmd_start] == '\t') cmd_start++;
	for (i = 0; i < (int)sizeof cmd - 1 && cmd_start + i < *pos &&
	            buf[cmd_start + i] != ' ' && buf[cmd_start + i] != '\t'; i++) cmd[i] = buf[cmd_start + i];
	cmd[i] = 0;
	mode = first ? C_COMMANDS : (!strcmp(cmd, "cd") || !strcmp(cmd, "rmdir")) ? C_DIRS : C_FILES;

	if (*pos - ws >= (int)sizeof word) return;
	memcpy(word, buf + ws, *pos - ws);
	word[*pos - ws] = 0;
	linit(&l);
	if (word[0] == '$') {
		/* variable names */
		char **e;
		const char *v = word[1] == '{' ? word + 2 : word + 1;
		for (e = environ; *e; e++) {
			const char *eq = strchr(*e, '=');
			if (eq && !strncmp(*e, v, strlen(v)) && (size_t)(eq - *e) >= strlen(v)) {
				char *n = xmalloc(eq - *e + 4);
				sprintf(n, "%s%.*s%s", word[1] == '{' ? "${" : "$", (int)(eq - *e), *e, word[1] == '{' ? "}" : "");
				ladd(&l, n);
			}
		}
		if (l.n > 1) qsort(l.v, l.n, sizeof(char *), lcmp);
		base = word;
	} else if (word[0] == '~' && (word[1] == '/' || word[1] == '\\' || !word[1])) {
		/* leave ~ alone for display; complete against $HOME */
		const char *h = getenv("HOME");
		char tmp[512];
		if (h) { snprintf(tmp, sizeof tmp, "%s%s", h, word + 1); }
		else strcpy(tmp, word);
		completions(tmp, mode == C_COMMANDS ? C_FILES : mode, &l);
		base = word;
		for (p = word; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
	} else {
		completions(word, mode, &l);
		base = word;
		for (p = word; *p; p++)
			if (*p == '/' || *p == '\\' || (meagre_mode && (*p == ':' || *p == ']'))) base = p + 1;
	}
	blen = strlen(base);

	if (l.n == 0) { write(1, "\a", 1); lfree(&l); return; }

	common = strlen(l.v[0]);
	for (i = 1; i < l.n; i++) {
		int k = 0;
		while (k < common && FOLD(l.v[i][k]) == FOLD(l.v[0][k])) k++;
		common = k;
	}
	{
		/* insert l.v[0][blen..common) (+ space when unique and not a dir) */
		char ins[512];
		int n = common - blen, k;
		if (n < 0) n = 0;
		memcpy(ins, l.v[0] + blen, n);
		ins[n] = 0;
		if (l.n == 1 && (n == 0 || (ins[n - 1] != '/' && ins[n - 1] != '\\'))) { ins[n++] = ' '; ins[n] = 0; }
		if (*len + n < max - 1 && n > 0) {
			memmove(buf + *pos + n, buf + *pos, *len - *pos);
			memcpy(buf + *pos, ins, n);
			*len += n;
			*pos += n;
			buf[*len] = 0;
		} else if (l.n > 1) {
			/* nothing more to add: list the candidates */
			int w = 0, cols, per;
			for (k = 0; k < l.n; k++) if ((int)strlen(l.v[k]) > w) w = strlen(l.v[k]);
			w += 2;
			cols = term_cols();
			per = cols / w;
			if (per < 1) per = 1;
			to_line_end("\r\n");
			listed = 1;
			for (k = 0; k < l.n; k++) {
				int pad = w - strlen(l.v[k]);
				put(l.v[k]);
				if ((k + 1) % per == 0 || k == l.n - 1) put("\r\n");
				else while (pad-- > 0) put(" ");
			}
		}
	}
	lfree(&l);
	buf[*len] = 0;
	if (listed) redraw_line(prompt, buf, *len, *pos, 1);
	else update_line(buf, *len, *pos);
}

/* returns length, or -1 on EOF */
static int read_line(char *buf, int max)
{
	const char *prompt = interactive ? make_prompt() : "";
	int len = 0, pos = 0, hpos = hist_n;
	char saved[LINEMAX];
	unsigned char c;

	saved[0] = 0;
	if (!use_editor) {
		int n = 0;
		if (interactive) put(prompt);
		while (n < max - 1) {
			int r = read(0, &c, 1);
			if (r <= 0) { if (n == 0) return -1; break; }
			if (c == '\n') break;
			if (c != '\r') buf[n++] = c;
		}
		buf[n] = 0;
		return n;
	}

	if (title_ok && meagre_mode) meagre_title();
	else if (title_ok) {
		char cwd[256], *home = getenv("HOME");
		if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "msh");
		if (home && strlen(home) > 1 && !strncmp(cwd, home, strlen(home))) {
			char t[260];
			snprintf(t, sizeof t, "~%s", cwd + strlen(home));
			set_title(t);
		} else set_title(strlen(cwd) > 40 ? cwd + strlen(cwd) - 40 : cwd);
	}
	if (title_ok) {
		/* tell MShell our folder, so a saved session reopens here */
		char cwd[256], osc[300];
		if (getcwd(cwd, sizeof cwd)) {
			snprintf(osc, sizeof osc, "\033]777;cwd;%s\007", cwd);
			put(osc);
		}
		report_jobs();                       /* the jobs, for MShell's tab menu */
		/* and the last command's status: at the prompt (STREX's RUN) */
		snprintf(osc, sizeof osc, "\033]777;status;%d\007", shell_status());
		put(osc);
	}
	redraw_line(prompt, "", 0, 0, 1);
	tty_raw();
	buf[0] = 0;
	for (;;) {
		int r, full = 0;
		/* while waiting for a key, report background jobs that finish */
		while (interactive && !key_waiting(500)) {
			if (reap_jobs(2)) {
				buf[len] = 0;
				redraw_line(prompt, buf, len, pos, 1);
				report_jobs();
			}
		}
		r = read(tty_fd, &c, 1);
		if (r <= 0) {
			if (r < 0 && errno == EINTR) continue;
			tty_restore();
			return -1;
		}
		if (c == '\r' || c == '\n') { to_line_end("\r\n"); break; }
		if (c == 4) {                                  /* ^D */
			if (len == 0) { to_line_end("\r\n"); tty_restore(); return -1; }
			if (pos < len) { memmove(buf + pos, buf + pos + 1, len - pos); len--; }
		} else if (c == 3) {                           /* ^C */
			to_line_end("^C\r\n");
			len = pos = 0;
			buf[0] = 0;
			redraw_line(prompt, buf, 0, 0, 1);
			continue;
		} else if (c == 8 || c == 127) {
			if (pos > 0) { memmove(buf + pos - 1, buf + pos, len - pos + 1); pos--; len--; }
		} else if (c == 1) pos = 0;                    /* ^A */
		else if (c == 5) pos = len;                    /* ^E */
		else if (c == 2) { if (pos > 0) pos--; }       /* ^B */
		else if (c == 6) { if (pos < len) pos++; }     /* ^F */
		else if (c == 11) len = pos;                   /* ^K */
		else if (c == 21) {                            /* ^U */
			memmove(buf, buf + pos, len - pos);
			len -= pos; pos = 0;
		} else if (c == 23) {                          /* ^W */
			int s = pos;
			while (s > 0 && buf[s - 1] == ' ') s--;
			while (s > 0 && buf[s - 1] != ' ') s--;
			memmove(buf + s, buf + pos, len - pos);
			len -= pos - s; pos = s;
		} else if (c == 12) {                          /* ^L */
			put("\033E");
			full = 1;                                  /* the whole prompt, at the top */
		} else if (c == 18) {                          /* ^R: search history */
			char q[64];
			int ql = 0, idx = hist_n, found = -1, run_now = 0;
			q[0] = 0;
			to_line_start();                           /* the search shows on the prompt's row */
			put("\033J");
			for (;;) {
				char shown[LINEMAX + 100];
				unsigned char k;
				snprintf(shown, sizeof shown, "\r(search)'%s': %s", q, found >= 0 ? history[found] : "");
				if ((int)strlen(shown) > lw) shown[lw] = 0;   /* one row: no wrapping here */
				strcat(shown, "\033K");
				put(shown);
				if (read(tty_fd, &k, 1) <= 0) break;
				if (k == 18 || (k >= 32 && k != 127)) {
					int from;
					if (k == 18) from = (found >= 0 ? found : idx) - 1;
					else {
						if (ql < (int)sizeof q - 1) { q[ql++] = k; q[ql] = 0; }
						from = found >= 0 ? found : hist_n - 1;
					}
					for (; from >= 0; from--) if (strstr(history[from], q)) break;
					if (from >= 0) found = from;
					else put("\a");
				} else if (k == 8 || k == 127) {
					if (ql > 0) q[--ql] = 0;
					for (found = hist_n - 1; found >= 0 && !strstr(history[found], q); found--) ;
				} else if (k == 3 || k == 7) {        /* ^C ^G: give up */
					found = -2;
					break;
				} else {                              /* Enter runs; Esc etc. edit */
					run_now = (k == '\r' || k == '\n');
					break;
				}
			}
			if (found >= 0) {
				strncpy(buf, history[found], max - 1);
				buf[max - 1] = 0;
				len = pos = strlen(buf);
			}
			full = 2;                                  /* the prompt's last line again, here */
			if (run_now && found >= 0) {
				redraw_line(prompt, buf, len, pos, 0);
				to_line_end("\r\n");
				break;
			}
		} else if (c == '\t') {
			buf[len] = 0;
			complete(buf, &len, &pos, max, prompt);
			continue;
		} else if (c == 27) {
			unsigned char k = 0;
			if (read(tty_fd, &k, 1) <= 0) continue;
			if (k == '[' || k == 'O') {
				if (read(tty_fd, &k, 1) <= 0) continue;
				if (k >= '0' && k <= '9') {            /* ESC [ 3 ~ etc. */
					unsigned char t2;
					read(tty_fd, &t2, 1);
					if (k == '3' && pos < len) { memmove(buf + pos, buf + pos + 1, len - pos); len--; }
					if (k == '1' || k == '7') pos = 0;
					if (k == '4' || k == '8') pos = len;
					k = 0;
				}
			}
			switch (k) {
			case 'A': case 'B':
				if (k == 'A' && hpos > 0) {
					if (hpos == hist_n) { buf[len] = 0; strcpy(saved, buf); }
					hpos--;
				} else if (k == 'B' && hpos < hist_n) hpos++;
				else break;
				strncpy(buf, hpos == hist_n ? saved : history[hpos], max - 1);
				buf[max - 1] = 0;
				len = pos = strlen(buf);
				break;
			case 'C': if (pos < len) pos++; break;
			case 'D': if (pos > 0) pos--; break;
			case 'H': pos = 0; break;
			case 'F': pos = len; break;
			}
		} else if (c >= 32 && len < max - 1) {
			memmove(buf + pos + 1, buf + pos, len - pos);
			buf[pos++] = c;
			len++;
		}
		buf[len] = 0;
		if (full) redraw_line(prompt, buf, len, pos, full == 1);
		else update_line(buf, len, pos);
	}
	tty_restore();
	buf[len] = 0;
	return len;
}

/* ------------------------------------------------------------------ */
/* history expansion: !! and !n and !prefix at word start              */
/* ------------------------------------------------------------------ */
static int hist_expand(const char *in, char *out, int max)
{
	const char *p = in;
	int sq = 0, changed = 0, n = 0;
	while (*p && n < max - 1) {
		if (*p == '\'') sq = !sq;
		if (!sq && *p == '!' && p[1] && p[1] != ' ' && p[1] != '=' && p[1] != '(' &&
		    (p == in || p[-1] == ' ' || p[-1] == ';' || p[-1] == '|')) {
			const char *h = 0, *e = p + 1;
			if (p[1] == '!') { if (hist_n) h = history[hist_n - 1]; e = p + 2; }
			else if (isdigit((unsigned char)p[1])) {
				int k = atoi(p + 1);
				while (isdigit((unsigned char)*e)) e++;
				if (k >= 1 && k <= hist_n) h = history[k - 1];
			} else {
				int i, l;
				while (*e && *e != ' ' && *e != ';' && *e != '|') e++;
				l = e - p - 1;
				for (i = hist_n - 1; i >= 0; i--) if (!strncmp(history[i], p + 1, l)) { h = history[i]; break; }
			}
			if (!h) {
				fprintf(stderr, "msh: %.*s: event not found\n", (int)(e - p), p);
				return -1;
			}
			while (*h && n < max - 1) out[n++] = *h++;
			p = e;
			changed = 1;
			continue;
		}
		out[n++] = *p++;
	}
	out[n] = 0;
	return changed;
}

/* ------------------------------------------------------------------ */
/* the MeagREDOS personality                                            */
/* ------------------------------------------------------------------ */
#ifdef WITH_MEAGRE
#include "meagre/core.c"
#include "meagre/shell.c"
#include "meagre/strcmds.c"           /* Cut, Eval, PathPart, Wait (the file commands are in SYS:C) */
#include "meagre/archive.c"
#include "meagre/system.c"
#endif

/* ------------------------------------------------------------------ */
/* the DCL (VMS) personality                                            */
/* ------------------------------------------------------------------ */
#ifdef WITH_VMS
#include <stdarg.h>
static void save_history_file(void);
#include "vms/dcl.c"
#include "vms/expr.c"
#include "vms/parse.c"
#include "vms/fbase.c"
#ifdef HOST_KERNEL
#include "vms/system.c"
#endif /* HOST_KERNEL */
#include "vms/cmds.c"
#include "vms/proc.c"
#endif

/* ------------------------------------------------------------------ */
/* the CP/M personality                                                 */
/* ------------------------------------------------------------------ */
#ifdef WITH_CPM
static void save_history_file(void);
#include "cpm/ccp.c"
#include "cpm/cmds.c"
#endif

/* ------------------------------------------------------------------ */
/* the DOS personality                                                  */
/* ------------------------------------------------------------------ */
#ifdef WITH_DOS
static void save_history_file(void);
#include "dos/base.c"
#include "dos/core.c"
#include "dos/cmds.c"
#endif

/* the last command's status, as the shell sees it (MShell's STREX RUN) */
static int shell_status(void)
{
#if defined(WITH_MEAGRE)
	return a_rc;
#elif defined(WITH_VMS)
	/* DCL: odd is success; else warning 5, error 10, severe 20 */
	return (v_status & 1) ? 0 : (v_status & 7) == 0 ? 5 : (v_status & 7) == 2 ? 10 : 20;
#elif defined(WITH_CPM)
	return c_rc;
#elif defined(WITH_DOS)
	return d_errorlevel;
#else
	return last_status;
#endif
}

/* RX: run a STREX script (RX.TTP or RX.PRG on the PATH, or in $STREX) */
#if defined(WITH_MEAGRE) || defined(WITH_VMS) || defined(WITH_CPM) || defined(WITH_DOS)
static char *find_rx(void)
{
	char *p = find_program("rx");
	const char *d = getenv("STREX");
	if (!p && d && *d) {
		char c[400];
		snprintf(c, sizeof c, "%s/rx", d);
		p = find_program(c);
	}
	return p;
}
#endif

/* ------------------------------------------------------------------ */
/* scripts and main                                                    */
/* ------------------------------------------------------------------ */
static int run_file(const char *path, int quiet)
{
	FILE *f = fopen(path, "r");
	char line[LINEMAX];
	int status = 0;
	if (!f) {
		if (!quiet) fprintf(stderr, "msh: %s: %s\n", path, strerror(errno));
		return 1;
	}
	while (fgets(line, sizeof line, f)) {
		char *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		status = run_line(line);
	}
	fclose(f);
	return status;
}

/* a folder as "c:/apps/mshell" (lower case, no trailing slash) to compare */
static void path_norm(const char *in, char *out, int max)
{
	int i, n;
	char t[512];
	snprintf(t, sizeof t, "%s", in);
	for (i = 0; t[i]; i++) t[i] = t[i] == '\\' ? '/' : (char)tolower((unsigned char)t[i]);
	if (!strncmp(t, "/dev/", 5) && isalpha((unsigned char)t[5]) && (t[6] == '/' || !t[6]))
		snprintf(out, max, "%c:%s", t[5], t + 6);
	else if (!strncmp(t, "u:/", 3) && isalpha((unsigned char)t[3]) && (t[4] == '/' || !t[4]))
		snprintf(out, max, "%c:%s", t[3], t + 4);
	else snprintf(out, max, "%s", t);
	n = (int)strlen(out);
	while (n > 3 && out[n - 1] == '/') out[--n] = 0;
}

/* The shells live in the MSHELL folder, above BIN, which is the folder
 * on the PATH: put our own folder at the end of the PATH, so that msh,
 * ash and vsh can start each other ("msh -c ...", "vsh" from MSH). */
static void path_add_self(void)
{
	const char *path = getenv("PATH"), *p, *b;
	char dir[512], nd[512], d[512], e[512];
	str o;
	int semi;
	if (!self_path) return;
	for (b = p = self_path; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
	if (b == self_path) return;
	snprintf(dir, sizeof dir, "%.*s", (int)(b - self_path - 1), self_path);
	if (!dir[0]) return;
	path_norm(dir, nd, sizeof nd);
	for (p = path; p && *p && path_next(&p, d, sizeof d); ) {
		path_norm(d, e, sizeof e);
		if (!strcmp(e, nd)) return;                  /* there already */
	}
	semi = path && (strchr(path, ';') || strchr(path, ','));
	sinit(&o);
	if (path && *path) { sadds(&o, path); sadd(&o, semi || !path ? ';' : ':'); }
	if (!semi && isalpha((unsigned char)dir[0]) && dir[1] == ':') {
		/* a ':' separated PATH: the folder as /dev/c/... */
		int i;
		char u[520];
		snprintf(u, sizeof u, "/dev/%c%s", tolower((unsigned char)dir[0]), dir + 2);
		for (i = 0; u[i]; i++) if (u[i] == '\\') u[i] = '/';
		sadds(&o, u);
	} else sadds(&o, dir);
	setenv("PATH", o.s, 1);
	free(o.s);
}

static void usage(void)
{
	fprintf(stderr, "usage: " SHELL_NAME " [-i] [-c command] [script [args...]]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	char line[LINEMAX], expanded[LINEMAX];
	const char *cmd = 0;
	int i, force_i = 0;

	for (i = 1; i < argc && argv[i][0] == '-'; i++) {
		if (!strcmp(argv[i], "-i")) force_i = 1;
		else if (!strcmp(argv[i], "-A") && meagre_mode) ;     /* accepted from older versions */
		else if (!strcmp(argv[i], "-c") && i + 1 < argc) cmd = argv[++i];
		else if (!strcmp(argv[i], "--")) { i++; break; }
		else if (!strcmp(argv[i], "--version")) { puts(SHELL_NAME " " VERSION); return 0; }
		else usage();
	}
	pos_args = argv + i - 1;
	pos_argc = argc - i + 1;
	pos_args[0] = argv[0];

	/* our own file, to run builtins and lists in a child ("msh -c") */
	if (argv[0] && *argv[0]) {
		self_path = find_program(argv[0]);
		if (!self_path && getenv("SHELL")) {
			/* only if $SHELL is this shell (it may be a parent's bash) */
			const char *sh = getenv("SHELL"), *b = sh, *p;
			for (p = sh; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
			if (!strncasecmp(b, SHELL_NAME, 3)) self_path = find_program(sh);
		}
		if (!self_path) self_path = find_program(SHELL_NAME);
	}
	shell_signals();
	signal(SIGPIPE, SIG_DFL);
#if !defined(WITH_MEAGRE) && !defined(WITH_VMS) && !defined(WITH_CPM) && !defined(WITH_DOS)
	{
		/* started in C:\APPS (say): over to u:\c\apps, as MiNTLib's chdir
		 * would put us, so that programs given "/c/..." find the drive */
		char d[512];
		if (getcwd(d, sizeof d) && d[0] == '/') chdir(d);
	}
#endif
	if (!getenv("PWD")) set_cwd_vars(0);
	path_add_self();

#ifdef WITH_MEAGRE
	{
		/* man looks at MeagREDOS pages (section a) first */
		setenv("MSH_PERSONALITY", "meagre", 1);
		meagre_init(argv[0] ? argv[0] : SHELL_NAME);
		if (cmd) return a_run_line(cmd);
		if (i < argc) {
			str a;
			int k;
			sinit(&a);
			for (k = i + 1; k < argc; k++) { if (a.len) sadd(&a, ' '); sadds(&a, argv[k]); }
			return a_execute_file(argv[i], a.s);
		}
	}
#elif defined(WITH_VMS)
	setenv("MSH_PERSONALITY", "vms", 1);
	vms_init(argv[0] ? argv[0] : SHELL_NAME);
	if (cmd) return vms_run_args(cmd, 0, 0);
	if (i < argc) return vms_run_args(0, argc - i, argv + i);
#elif defined(WITH_CPM)
	setenv("MSH_PERSONALITY", "cpm", 1);
	cpm_init(argv[0] ? argv[0] : SHELL_NAME);
	if (cmd) return cpm_run_args(cmd, 0, 0);
	if (i < argc) return cpm_run_args(0, argc - i, argv + i);
#elif defined(WITH_DOS)
	setenv("MSH_PERSONALITY", "dos", 1);
	dos_init(argv[0] ? argv[0] : SHELL_NAME);
	if (cmd) return dos_run_args(cmd, 0, 0);
	if (i < argc) return dos_run_args(0, argc - i, argv + i);
#else
	setenv("MSH_PERSONALITY", "mint", 1);
#endif

	if (cmd) return run_line(cmd);
	if (i < argc) {
		pos_args = argv + i;
		pos_argc = argc - i;
		return run_file(argv[i], 0);
	}

#ifdef __MINT__
	/* Started by MShell: keep error messages in its window.  (MiNTLib
	 * moves stderr to the console when it isn't started with ARGV=.) */
	if (getenv("MSTERM") && isatty(1) && isatty(2)) dup2(1, 2);
#endif
	interactive = force_i || isatty(0);
	title_ok = interactive && getenv("MSTERM") != 0;
	if (interactive && isatty(0) && tty_get(&saved_tio) == 0) {
		use_editor = 1;
		/* background jobs may write to the terminal, as on Linux (MiNT
		 * terminals start with TOSTOP set: background output would stop) */
#ifdef __MINT__
		saved_tio.sg_flags &= ~0x0100;          /* T_TOSTOP */
#else
		saved_tio.c_lflag &= ~TOSTOP;
#endif
		tty_set(&saved_tio);
#ifdef __MINT__
		/* make the terminal we were given our controlling terminal
		 * (MShell deliberately does not take it itself) */
		Fforce(-1, tty_fd);
#endif
		/* job control: our own process group, owning the terminal */
		setpgid(0, 0);
		shell_pgid = getpgrp();
		job_control = tcsetpgrp(tty_fd, shell_pgid) == 0 && tcgetpgrp(tty_fd) == shell_pgid;
	} else if (interactive && (getenv("MSTERM_PIPE") || (is_magic() && getenv("MSTERM")))) {
		/* (MagiC has no pseudo-terminals: an older MShell's "terminal"
		 * there is a plain pipe too) */
		use_editor = 2;            /* MShell safe mode: we edit, it forwards keys */
	}
#ifdef __MINT__
	else if (interactive) setpgid(0, 0);  /* plain pipes: the terminal signals our group */
#endif

	if (interactive) {
		const char *home = getenv("HOME");
		char rc[512];
		char lvl[16];
		const char *sl = getenv("SHLVL");
		sprintf(lvl, "%d", sl ? atoi(sl) + 1 : 1);
		setenv("SHLVL", lvl, 1);
		setenv("SHELL", argv[0] && *argv[0] ? argv[0] : SHELL_NAME, 1);
#ifdef WITH_MEAGRE
		{
			/* history: $HOME\ASH.HIS, else in SYS: */
			if (home && *home) snprintf(hist_file, sizeof hist_file, "%s%sASH.HIS", home,
			                            (home[strlen(home) - 1] == '/' || home[strlen(home) - 1] == '\\') ? "" : "/");
			else snprintf(hist_file, sizeof hist_file, "%sASH.HIS", a_base);
			load_history_file();
			meagre_startup();
			goto main_loop;
		}
#elif defined(WITH_VMS)
		{
			/* history: $HOME\VSH.HIS, else in SYS$SYSTEM */
			if (home && *home) snprintf(hist_file, sizeof hist_file, "%s%sVSH.HIS", home,
			                            (home[strlen(home) - 1] == '/' || home[strlen(home) - 1] == '\\') ? "" : "/");
			else snprintf(hist_file, sizeof hist_file, "%sVSH.HIS", v_base);
			load_history_file();
			if (!sl) {
				char t[40];
				v_timestr(time(0), t, 1);
				printf("\n  VSH %s - a DCL shell for MiNT and MagiC on node %s\n", VERSION, v_node_name());
				printf("  Logged in at %s.  Type HELP or TUTORIAL.\n\n", t);
			}
			vms_startup();
			goto main_loop;
		}
#elif defined(WITH_CPM)
		{
			/* history: $HOME\CPM.HIS, else next to CPM.TTP */
			if (home && *home) snprintf(hist_file, sizeof hist_file, "%s%sCPM.HIS", home,
			                            (home[strlen(home) - 1] == '/' || home[strlen(home) - 1] == '\\') ? "" : "/");
			else snprintf(hist_file, sizeof hist_file, "%sCPM.HIS", c_base);
			load_history_file();
			if (!sl) {
				printf("\n%ldK TPA - CPM %s, a CP/M-style shell for MiNT and MagiC\n", c_tpa_k(), VERSION);
				printf("Drives A: to P: are folders.  Type HELP or TUTORIAL.\n\n");
			}
			cpm_startup();
			goto main_loop;
		}
#elif defined(WITH_DOS)
		{
			/* history: $HOME\DOS.HIS, else next to DOS.TTP */
			if (home && *home) snprintf(hist_file, sizeof hist_file, "%s%sDOS.HIS", home,
			                            (home[strlen(home) - 1] == '/' || home[strlen(home) - 1] == '\\') ? "" : "/");
			else snprintf(hist_file, sizeof hist_file, "%sDOS.HIS", d_base);
			load_history_file();
			if (!sl) {
				printf("\nMShell DOS %s - a DOS-style shell for MiNT and MagiC\n", D_VERSION);
				printf("Type HELP or TUTORIAL.\n\n");
				dos_startup();
			}
			goto main_loop;
		}
#endif
		/* start-up file (8.3 safe): first of $HOME\MSH.RC, $HOME/.mshrc
		 * (for MiNT file systems with long names), MSH.RC next to MSH.TTP */
		{
			struct stat st;
			int found = 0;
			if (home && *home) {
				const char *sep = (home[strlen(home) - 1] == '/' || home[strlen(home) - 1] == '\\') ? "" : "/";
				snprintf(rc, sizeof rc, "%s%sMSH.RC", home, sep);
				found = stat(rc, &st) == 0;
				if (!found) {
					snprintf(rc, sizeof rc, "%s%s.mshrc", home, sep);
					found = stat(rc, &st) == 0;
				}
			}
			if (!found && argv[0]) {
				const char *b = argv[0], *p;
				for (p = argv[0]; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
				snprintf(rc, sizeof rc, "%.*sMSH.RC", (int)(b - argv[0]), argv[0]);
				found = b != argv[0] && stat(rc, &st) == 0;
			}
			if (found) run_file(rc, 1);
		}
		if (!sl) put("msh " VERSION " - 'help' lists builtins, 'tutorial' gives a tour.\n");

		/* history file: $HOME\MSH.HIS, else next to MSH.TTP */
		if (home && *home) {
			const char *sep = (home[strlen(home) - 1] == '/' || home[strlen(home) - 1] == '\\') ? "" : "/";
			snprintf(hist_file, sizeof hist_file, "%s%sMSH.HIS", home, sep);
		} else if (argv[0]) {
			const char *b = argv[0], *p;
			for (p = argv[0]; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
			if (b != argv[0]) snprintf(hist_file, sizeof hist_file, "%.*sMSH.HIS", (int)(b - argv[0]), argv[0]);
		}
		if (getenv("HISTFILE")) snprintf(hist_file, sizeof hist_file, "%s", getenv("HISTFILE"));
		load_history_file();
	}

#if defined(WITH_MEAGRE) || defined(WITH_VMS) || defined(WITH_CPM) || defined(WITH_DOS)
main_loop:
#endif
	for (;;) {
		int n, h;
		reap_jobs(interactive);
		got_int = got_quit = got_eflag = got_fflag = 0;
		n = read_line(line, sizeof line);
		cmd_count++;
		if (n < 0) {
			if (interactive && stopped_jobs() && exit_warned_at != cmd_count - 1) {
				fprintf(stderr, "There are stopped jobs.  Press ^D again to leave anyway.\n");
				exit_warned_at = cmd_count;
				continue;
			}
			break;
		}
		if (meagre_mode) { strcpy(expanded, line); h = 0; }
		else h = hist_expand(line, expanded, sizeof expanded);
		if (h < 0) continue;
		if (h > 0) { put(expanded); put("\n"); }
		if (interactive) {
			const char *s = expanded;
			while (*s == ' ' || *s == '\t') s++;
			if (*s) add_history(expanded);
		}
		if (title_ok) {
			char t[48];
			const char *s = expanded;
			while (*s == ' ') s++;
			snprintf(t, sizeof t, "%.40s", s);
			if (*t) set_title(t);
		}
#ifdef WITH_MEAGRE
		{
			const char *s = expanded;
			while (*s == ' ' || *s == '\t') s++;
			if (*s) a_run_line(expanded);
		}
	}
	if (interactive) printf("Process %d ending\n", a_cli_num);
	leave(a_rc);
#elif defined(WITH_VMS)
		v_main_line(expanded);
	}
	v_logout(0);
#elif defined(WITH_CPM)
		c_exec_line(expanded);
		got_int = 0;
	}
	if (interactive) save_history_file();
	leave(c_rc);
#elif defined(WITH_DOS)
		d_main_line(expanded);
		got_int = 0;
		if (d_quit) break;
	}
	if (interactive) save_history_file();
	leave(d_errorlevel);
#else
		run_line(expanded);
	}
	leave(last_status);
#endif
	return last_status;
}

static void leave(int code)
{
	if (interactive) hangup_jobs();
	tty_restore();
	exit(code);
}
