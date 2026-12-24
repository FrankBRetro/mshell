/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * find - search for files in a directory hierarchy
 *   find [-H|-L] [path...] [expression]
 *
 * Tests:   -name -iname -path -ipath -type -size -empty -newer
 *          -mtime -mmin -atime -perm -user -links -maxdepth -mindepth
 *          -true -false
 * Actions: -print -print0 -ls -exec cmd {} ; -exec cmd {} + -ok -delete
 *          -prune -quit
 * Operators: ( expr )  ! expr  -not  expr -a expr  expr -o expr  ,
 *
 * On case-insensitive (TOS) drives -name compares without regard to case.
 */
#define CMD_STACK 65536L         /* deep folders, big buffers on the stack */
#include "common.h"
#include <ctype.h>
#include <dirent.h>
#include <time.h>
#include <pwd.h>
#include <grp.h>
#include <signal.h>
#include <sys/wait.h>
#ifdef __MINT__
#include <osbind.h>
#include <mintbind.h>
#endif

enum {
	T_TRUE, T_FALSE, T_NAME, T_INAME, T_PATH, T_IPATH, T_TYPE, T_SIZE, T_EMPTY, T_NEWER,
	T_MTIME, T_MMIN, T_ATIME, T_PERM, T_USER, T_LINKS,
	A_PRINT, A_PRINT0, A_LS, A_EXEC, A_EXECPLUS, A_OK, A_DELETE, A_PRUNE, A_QUIT,
	O_NOT, O_AND, O_OR, O_COMMA
};

typedef struct node {
	int type;
	struct node *l, *r;
	const char *s;               /* pattern / argument */
	char cmp;                    /* '+', '-' or '=' for numbers */
	long long num;
	long long unit;
	time_t t;
	char **argv;                 /* -exec */
	int argc, brace;
	/* -exec ... + : collected names */
	char **batch;
	int nbatch, batch_len;
} node;

static char **args;
static int nargs, pos;
static int follow;               /* 0 never (-P), 1 command line (-H), 2 always (-L) */
static int maxdepth = -1, mindepth = 0, depth_first, quit_now;
static int errors, had_action;
static time_t now;
static node *root;
static node **plus_nodes;
static int nplus;

static void die(const char *msg, const char *arg)
{
	fprintf(stderr, "find: %s%s%s\n", msg, arg ? ": " : "", arg ? arg : "");
	exit(1);
}

static node *mk(int type)
{
	node *n = calloc(1, sizeof *n);
	if (!n) die("out of memory", 0);
	n->type = type;
	return n;
}

/* ------------------------------------------------------------------ */
/* parsing                                                             */
/* ------------------------------------------------------------------ */
static const char *peek(void) { return pos < nargs ? args[pos] : 0; }
static const char *next_arg(const char *opt)
{
	if (pos >= nargs) die("missing argument to", opt);
	return args[pos++];
}

static void parse_num(node *n, const char *s, const char *opt)
{
	char *e;
	n->cmp = '=';
	if (*s == '+' || *s == '-') n->cmp = *s++;
	if (!isdigit((unsigned char)*s)) die("invalid number for", opt);
	n->num = strtoll(s, &e, 10);
	n->unit = 512;
	if (n->type == T_SIZE) {
		switch (*e) {
		case 'c': n->unit = 1; e++; break;
		case 'w': n->unit = 2; e++; break;
		case 'b': n->unit = 512; e++; break;
		case 'k': n->unit = 1024; e++; break;
		case 'M': n->unit = 1024L * 1024; e++; break;
		case 'G': n->unit = 1024LL * 1024 * 1024; e++; break;
		}
	}
	if (*e) die("invalid number for", opt);
}

static node *parse_or(void);

static node *parse_primary(void)
{
	const char *a = next_arg("expression");
	node *n;
	if (!strcmp(a, "(")) {
		n = parse_or();
		if (!peek() || strcmp(peek(), ")")) die("missing ')'", 0);
		pos++;
		return n;
	}
	if (!strcmp(a, "!") || !strcmp(a, "-not")) {
		n = mk(O_NOT);
		n->l = parse_primary();
		return n;
	}
	if (!strcmp(a, "-name")) { n = mk(T_NAME); n->s = next_arg(a); return n; }
	if (!strcmp(a, "-iname")) { n = mk(T_INAME); n->s = next_arg(a); return n; }
	if (!strcmp(a, "-path") || !strcmp(a, "-wholename")) { n = mk(T_PATH); n->s = next_arg(a); return n; }
	if (!strcmp(a, "-ipath")) { n = mk(T_IPATH); n->s = next_arg(a); return n; }
	if (!strcmp(a, "-type")) {
		n = mk(T_TYPE);
		n->s = next_arg(a);
		if (!strchr("fdlpcbs", n->s[0]) || n->s[1]) die("unknown -type", n->s);
		return n;
	}
	if (!strcmp(a, "-size")) { n = mk(T_SIZE); parse_num(n, next_arg(a), a); return n; }
	if (!strcmp(a, "-links")) { n = mk(T_LINKS); parse_num(n, next_arg(a), a); return n; }
	if (!strcmp(a, "-mtime")) { n = mk(T_MTIME); parse_num(n, next_arg(a), a); return n; }
	if (!strcmp(a, "-atime")) { n = mk(T_ATIME); parse_num(n, next_arg(a), a); return n; }
	if (!strcmp(a, "-mmin")) { n = mk(T_MMIN); parse_num(n, next_arg(a), a); return n; }
	if (!strcmp(a, "-empty")) return mk(T_EMPTY);
	if (!strcmp(a, "-true")) return mk(T_TRUE);
	if (!strcmp(a, "-false")) return mk(T_FALSE);
	if (!strcmp(a, "-newer")) {
		struct stat st;
		n = mk(T_NEWER);
		n->s = next_arg(a);
		if (stat(n->s, &st) < 0) die(strerror(errno), n->s);
		n->t = st.st_mtime;
		return n;
	}
	if (!strcmp(a, "-perm")) {
		const char *v = next_arg(a);
		n = mk(T_PERM);
		n->cmp = '=';
		if (*v == '-' || *v == '/') n->cmp = *v++;
		n->num = strtol(v, 0, 8);
		return n;
	}
	if (!strcmp(a, "-user")) {
		struct passwd *pw;
		n = mk(T_USER);
		n->s = next_arg(a);
		pw = getpwnam(n->s);
		n->num = pw ? (long long)pw->pw_uid : atoll(n->s);
		return n;
	}
	if (!strcmp(a, "-maxdepth")) { maxdepth = atoi(next_arg(a)); return mk(T_TRUE); }
	if (!strcmp(a, "-mindepth")) { mindepth = atoi(next_arg(a)); return mk(T_TRUE); }
	if (!strcmp(a, "-depth") || !strcmp(a, "-d")) { depth_first = 1; return mk(T_TRUE); }
	if (!strcmp(a, "-follow")) { follow = 2; return mk(T_TRUE); }
	if (!strcmp(a, "-xdev") || !strcmp(a, "-mount") || !strcmp(a, "-noleaf")) return mk(T_TRUE);
	if (!strcmp(a, "-print")) { had_action = 1; return mk(A_PRINT); }
	if (!strcmp(a, "-print0")) { had_action = 1; return mk(A_PRINT0); }
	if (!strcmp(a, "-ls")) { had_action = 1; return mk(A_LS); }
	if (!strcmp(a, "-prune")) return mk(A_PRUNE);
	if (!strcmp(a, "-quit")) { had_action = 1; return mk(A_QUIT); }
	if (!strcmp(a, "-delete")) { had_action = 1; depth_first = 1; return mk(A_DELETE); }
	if (!strcmp(a, "-exec") || !strcmp(a, "-ok")) {
		int start = pos, k;
		n = mk(!strcmp(a, "-ok") ? A_OK : A_EXEC);
		had_action = 1;
		while (pos < nargs && strcmp(args[pos], ";") &&
		       !(strcmp(args[pos], "+") == 0 && pos > start && !strcmp(args[pos - 1], "{}") && n->type == A_EXEC))
			pos++;
		if (pos >= nargs) die("missing ';' or '+' after", a);
		if (!strcmp(args[pos], "+")) n->type = A_EXECPLUS;
		n->argc = pos - start;
		if (n->argc < 1) die("missing command for", a);
		n->argv = calloc(n->argc + 1, sizeof(char *));
		for (k = 0; k < n->argc; k++) n->argv[k] = args[start + k];
		pos++;
		if (n->type == A_EXECPLUS) {
			plus_nodes = realloc(plus_nodes, (nplus + 1) * sizeof(node *));
			plus_nodes[nplus++] = n;
		}
		return n;
	}
	die("unknown predicate", a);
	return 0;
}

static int is_operand_start(const char *a)
{
	return a && strcmp(a, ")") && strcmp(a, "-o") && strcmp(a, "-or") && strcmp(a, ",");
}

static node *parse_and(void)
{
	node *l = parse_primary();
	while (is_operand_start(peek())) {
		node *n = mk(O_AND);
		if (!strcmp(peek(), "-a") || !strcmp(peek(), "-and")) pos++;
		n->l = l;
		n->r = parse_primary();
		l = n;
	}
	return l;
}

static node *parse_or(void)
{
	node *l = parse_and();
	while (peek() && (!strcmp(peek(), "-o") || !strcmp(peek(), "-or") || !strcmp(peek(), ","))) {
		node *n = mk(!strcmp(peek(), ",") ? O_COMMA : O_OR);
		pos++;
		n->l = l;
		n->r = parse_and();
		l = n;
	}
	return l;
}

/* ------------------------------------------------------------------ */
/* evaluation                                                          */
/* ------------------------------------------------------------------ */
static int fn_match(const char *p, const char *s, int icase)
{
	for (; *p; p++, s++) {
		if (*p == '*') {
			while (p[1] == '*') p++;
			if (!p[1]) return 1;
			for (; *s; s++) if (fn_match(p + 1, s, icase)) return 1;
			return 0;
		}
		if (!*s) return 0;
		if (*p == '?') continue;
		if (*p == '[') {
			const char *q = p + 1;
			int neg = 0, ok = 0;
			int c = icase ? tolower((unsigned char)*s) : (unsigned char)*s;
			if (*q == '!' || *q == '^') { neg = 1; q++; }
			for (; *q && (*q != ']' || q == p + 1 + neg); q++) {
				int lo = icase ? tolower((unsigned char)*q) : (unsigned char)*q, hi = lo;
				if (q[1] == '-' && q[2] && q[2] != ']') {
					hi = icase ? tolower((unsigned char)q[2]) : (unsigned char)q[2];
					q += 2;
				}
				if (c >= lo && c <= hi) ok = 1;
			}
			if (!*q || ok == neg) return 0;
			p = q;
			continue;
		}
		if (*p == '\\' && p[1]) p++;
		if (icase ? tolower((unsigned char)*p) != tolower((unsigned char)*s) : *p != *s) return 0;
	}
	return !*s;
}

static int case_blind(const char *path)
{
#ifdef __MINT__
	char dir[1024];
	const char *b = base_name(path);
	snprintf(dir, sizeof dir, "%.*s", (int)(b - path), path);
	return Dpathconf(dir[0] ? dir : ".", 6) == 1;
#else
	(void)path;
	return 0;
#endif
}

static int num_cmp(node *n, long long v)
{
	if (n->cmp == '+') return v > n->num;
	if (n->cmp == '-') return v < n->num;
	return v == n->num;
}

static void print_ls(const char *path, const struct stat *st)
{
	char mode[11], tbuf[32];
	struct passwd *pw = getpwuid(st->st_uid);
	struct group *gr = getgrgid(st->st_gid);
	struct tm *tm = localtime(&st->st_mtime);
	mode_t m = st->st_mode;
	const char *rwx = "rwxrwxrwx";
	int i;
	mode[0] = S_ISDIR(m) ? 'd' : S_ISLNK(m) ? 'l' : S_ISFIFO(m) ? 'p' : S_ISCHR(m) ? 'c' : S_ISBLK(m) ? 'b' : '-';
	for (i = 0; i < 9; i++) mode[i + 1] = (m & (0400 >> i)) ? rwx[i] : '-';
	mode[10] = 0;
	if (tm) strftime(tbuf, sizeof tbuf, "%b %e %H:%M", tm); else strcpy(tbuf, "?");
	printf("%7lu %4lld %s %3ld %-8s %-8s %8lld %s %s", (unsigned long)st->st_ino,
	       (long long)((st->st_size + 1023) / 1024), mode, (long)st->st_nlink,
	       pw ? pw->pw_name : "?", gr ? gr->gr_name : "?", (long long)st->st_size, tbuf, path);
	if (S_ISLNK(m)) {
		char t[1024];
		int l = readlink(path, t, sizeof t - 1);
		if (l >= 0) { t[l] = 0; printf(" -> %s", t); }
	}
	putchar('\n');
}

static int run_cmd(char **argv)
{
	const char *prog = find_exe(argv[0]);
	pid_t pid;
	int st;
	if (!prog) { fprintf(stderr, "find: %s: command not found\n", argv[0]); errors = 1; return 0; }
	fflush(stdout);
	(void)pid;
	st = tp_run_wait(prog, argv);           /* vfork + exec, or Pexec under MagiC */
	if (st < 0) { perror("find: exec"); errors = 1; return 0; }
	return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

/* substitute {} in the command */
static char **build_cmd(node *n, const char *path)
{
	char **av = calloc(n->argc + 1, sizeof(char *));
	int i;
	for (i = 0; i < n->argc; i++) {
		const char *a = n->argv[i], *b = strstr(a, "{}");
		if (!b) { av[i] = (char *)a; continue; }
		av[i] = malloc(strlen(a) + strlen(path) + 1);
		sprintf(av[i], "%.*s%s%s", (int)(b - a), a, path, b + 2);
	}
	return av;
}

static void free_cmd(node *n, char **av)
{
	int i;
	for (i = 0; i < n->argc; i++) if (av[i] != n->argv[i]) free(av[i]);
	free(av);
}

static void flush_plus(node *n)
{
	char **av;
	int i, k = 0;
	if (!n->nbatch) return;
	av = calloc(n->argc + n->nbatch + 1, sizeof(char *));
	for (i = 0; i < n->argc - 1; i++) av[k++] = n->argv[i];   /* without the final {} */
	for (i = 0; i < n->nbatch; i++) av[k++] = n->batch[i];
	av[k] = 0;
	if (!run_cmd(av)) errors = 1;
	for (i = 0; i < n->nbatch; i++) free(n->batch[i]);
	n->nbatch = 0;
	n->batch_len = 0;
	free(av);
}

static int prune_flag;

static int eval(node *n, const char *path, const struct stat *st, int depth)
{
	switch (n->type) {
	case T_TRUE: return 1;
	case T_FALSE: return 0;
	case T_NAME: case T_INAME: {
		const char *b = base_name(path);
		char tmp[1024];
		/* the name of "dir/" is "dir" */
		size_t l = strlen(b);
		if (l > 1 && (b[l - 1] == '/' || b[l - 1] == '\\')) { snprintf(tmp, sizeof tmp, "%.*s", (int)l - 1, b); b = tmp; }
		if (!*b) b = path;
		return fn_match(n->s, b, n->type == T_INAME || case_blind(path));
	}
	case T_PATH: case T_IPATH: return fn_match(n->s, path, n->type == T_IPATH);
	case T_TYPE: {
		mode_t m = st->st_mode;
		switch (n->s[0]) {
		case 'f': return S_ISREG(m);
		case 'd': return S_ISDIR(m);
		case 'l': return S_ISLNK(m);
		case 'p': return S_ISFIFO(m);
		case 'c': return S_ISCHR(m);
		case 'b': return S_ISBLK(m);
		}
		return 0;
	}
	case T_SIZE: return num_cmp(n, ((long long)st->st_size + n->unit - 1) / n->unit);
	case T_LINKS: return num_cmp(n, (long long)st->st_nlink);
	case T_EMPTY:
		if (S_ISREG(st->st_mode)) return st->st_size == 0;
		if (S_ISDIR(st->st_mode)) {
			DIR *d = opendir(path);
			struct dirent *e;
			int empty = 1;
			if (!d) return 0;
			while ((e = readdir(d)) != 0)
				if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { empty = 0; break; }
			closedir(d);
			return empty;
		}
		return 0;
	case T_NEWER: return st->st_mtime > n->t;
	case T_MTIME: return num_cmp(n, (long long)(now - st->st_mtime) / 86400);
	case T_ATIME: return num_cmp(n, (long long)(now - st->st_atime) / 86400);
	case T_MMIN: return num_cmp(n, (long long)(now - st->st_mtime + 59) / 60);
	case T_PERM: {
		long m = st->st_mode & 07777;
		if (n->cmp == '-') return (m & n->num) == n->num;
		if (n->cmp == '/') return n->num == 0 || (m & n->num) != 0;
		return m == n->num;
	}
	case T_USER: return (long long)st->st_uid == n->num;
	case A_PRINT: puts(path); return 1;
	case A_PRINT0: fputs(path, stdout); putchar(0); return 1;
	case A_LS: print_ls(path, st); return 1;
	case A_PRUNE: if (!depth_first) prune_flag = 1; return 1;
	case A_QUIT: quit_now = 1; return 1;
	case A_DELETE:
		if (depth == 0 && (!strcmp(path, ".") || !strcmp(path, "./"))) return 1;
		if ((S_ISDIR(st->st_mode) ? rmdir(path) : unlink(path)) < 0) {
			fprintf(stderr, "find: cannot delete %s: %s\n", path, strerror(errno));
			errors = 1;
			return 0;
		}
		return 1;
	case A_EXEC: case A_OK: {
		char **av = build_cmd(n, path);
		int r;
		if (n->type == A_OK) {
			int i;
			FILE *tty = fopen("/dev/tty", "r");
			char buf[16];
			fprintf(stderr, "< ");
			for (i = 0; av[i]; i++) fprintf(stderr, "%s ", av[i]);
			fprintf(stderr, "> ? ");
			fflush(stderr);
			r = tty && fgets(buf, sizeof buf, tty) && (buf[0] == 'y' || buf[0] == 'Y');
			if (tty) fclose(tty);
			if (!r) { free_cmd(n, av); return 0; }
		}
		r = run_cmd(av);
		free_cmd(n, av);
		return r;
	}
	case A_EXECPLUS: {
		size_t l = strlen(path) + 1;
		if (n->batch_len + l > 3000 || n->nbatch >= 200) flush_plus(n);
		n->batch = realloc(n->batch, (n->nbatch + 1) * sizeof(char *));
		n->batch[n->nbatch++] = strdup(path);
		n->batch_len += (int)l;
		return 1;
	}
	case O_NOT: return !eval(n->l, path, st, depth);
	case O_AND: return eval(n->l, path, st, depth) && eval(n->r, path, st, depth);
	case O_OR: return eval(n->l, path, st, depth) || eval(n->r, path, st, depth);
	case O_COMMA: eval(n->l, path, st, depth); return eval(n->r, path, st, depth);
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* walking                                                             */
/* ------------------------------------------------------------------ */
static void visit(const char *path, int depth)
{
	struct stat st;
	int r = (follow == 2 || (follow == 1 && depth == 0)) ? stat(path, &st) : lstat(path, &st);
	int isdir;
	if (r < 0 && lstat(path, &st) < 0) {
		fprintf(stderr, "find: %s: %s\n", path, strerror(errno));
		errors = 1;
		return;
	}
	isdir = S_ISDIR(st.st_mode);
	prune_flag = 0;
	if (!depth_first && depth >= mindepth) eval(root, path, &st, depth);
	if (quit_now) return;
	if (isdir && !prune_flag && (maxdepth < 0 || depth < maxdepth)) {
		DIR *d = opendir(path);
		struct dirent *e;
		if (!d) {
			fprintf(stderr, "find: %s: %s\n", path, strerror(errno));
			errors = 1;
		} else {
			while ((e = readdir(d)) != 0 && !quit_now) {
				char sub[1024];
				if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
				path_join(sub, sizeof sub, path, e->d_name);
				visit(sub, depth + 1);
			}
			closedir(d);
		}
	}
	if (depth_first && depth >= mindepth && !quit_now) eval(root, path, &st, depth);
}

int main(int argc, char **argv)
{
	int i, first_expr;
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	now = time(0);
	i = 1;
	while (i < argc && (!strcmp(argv[i], "-H") || !strcmp(argv[i], "-L") || !strcmp(argv[i], "-P"))) {
		follow = argv[i][1] == 'L' ? 2 : argv[i][1] == 'H' ? 1 : 0;
		i++;
	}
	if (i < argc && !strcmp(argv[i], "--help")) {
		fprintf(stderr, "usage: find [-H|-L] [path...] [expression]\n");
		return 1;
	}
	first_expr = i;
	while (first_expr < argc && argv[first_expr][0] != '-' &&
	       strcmp(argv[first_expr], "(") && strcmp(argv[first_expr], "!")) first_expr++;
	args = argv + first_expr;
	nargs = argc - first_expr;
	pos = 0;
	root = nargs ? parse_or() : mk(T_TRUE);
	if (pos < nargs) die("unexpected argument", args[pos]);
	if (!had_action) {
		node *a = mk(O_AND);
		a->l = root;
		a->r = mk(A_PRINT);
		root = a;
	}
	if (first_expr == i) visit(".", 0);
	for (; i < first_expr && !quit_now; i++) visit(argv[i], 0);
	for (i = 0; i < nplus; i++) flush_plus(plus_nodes[i]);
	fflush(stdout);
	return errors;
}
