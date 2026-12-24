/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * dos/core.c - DOS, the DOS-style shell: redirection and pipes, and
 * running programs, batch files and the commands kept in MSHELL\DOS.
 * Included by msh.c after dos/base.c.
 */

static int d_echo = 1;                 /* ECHO ON/OFF (batch files) */
static int d_errorlevel;               /* ERRORLEVEL: the last program's exit code */
static int d_depth;                    /* batch files nested */
static int d_quit;                     /* EXIT */

static int d_exec_line(const char *line);
static int d_exec_simple(char *cmd);

static char *d_unix_prog(const char *name)
{
	char u[500], *p;
	snprintf(u, sizeof u, "%sBIN/%s", d_base, name);
	if ((p = find_program(u)) != 0) return p;
	snprintf(u, sizeof u, "%s%s", d_base, name);
	if ((p = find_program(u)) != 0) return p;
	return find_program(name);
}

static const char *d_exts[] = { ".BAT", ".PRG", ".TTP", ".TOS", ".APP", ".GTP", "", 0 };

/* a command in one folder: NAME.BAT or an Atari program (any case) */
static char *d_find_in(const char *dir, const char *name, int *is_bat, int *is_dos)
{
	char h[420], want[128];
	DIR *dp;
	struct dirent *e;
	char *best = 0;
	int bestk = 99, has_ext = strchr(name, '.') != 0;
	d_host(dir, h, sizeof h);
	if (!(dp = opendir(h))) return 0;
	while ((e = readdir(dp)) != 0) {
		int k;
		char full[600];
		struct stat st;
		if (e->d_name[0] == '.') continue;
		if (has_ext) {
			if (strcasecmp(e->d_name, name)) continue;
			k = 0;
		} else {
			const char *dot = strrchr(e->d_name, '.');
			size_t nl = dot ? (size_t)(dot - e->d_name) : strlen(e->d_name);
			if (nl != strlen(name) || strncasecmp(e->d_name, name, nl)) continue;
			for (k = 0; d_exts[k] && strcasecmp(dot ? dot : "", d_exts[k]); k++) ;
			if (!d_exts[k]) {
				if (dot && (!strcasecmp(dot, ".COM") || !strcasecmp(dot, ".EXE"))) k = 50;   /* a PC program */
				else continue;
			}
		}
		if (k >= bestk) continue;
		snprintf(full, sizeof full, "%s/%s", h, e->d_name);
		if (stat(full, &st) < 0 || !S_ISREG(st.st_mode)) continue;
#ifndef __MINT__
		if (k == 6 && !is_runnable(full)) continue;
#endif
		free(best);
		best = xstrdup(full);
		bestk = k;
	}
	closedir(dp);
	(void)want;
	if (best) {
		const char *dot = strrchr(best, '.');
		*is_bat = dot && !strcasecmp(dot, ".BAT");
		*is_dos = dot && (!strcasecmp(dot, ".COM") || !strcasecmp(dot, ".EXE"));
	}
	return best;
}

/* a command: a path given, else the current folder, else the PATH */
static char *d_find_cmd(const char *name, int *is_bat, int *is_dos)
{
	char dir[400], last[128], *r;
	const char *p;
	char pd[300];
	*is_bat = *is_dos = 0;
	if (strpbrk(name, "\\/:")) {
		d_split(name, dir, sizeof dir, last, sizeof last);
		return d_find_in(dir[0] ? dir : ".", last, is_bat, is_dos);
	}
	if ((r = d_find_in(".", name, is_bat, is_dos)) != 0) return r;
	p = getenv("PATH");
	while (p && *p && path_next(&p, pd, sizeof pd))
		if ((r = d_find_in(pd, name, is_bat, is_dos)) != 0) return r;
	return 0;
}

static int d_run_batch(const char *host, int argc, char **argv);

/* run an Atari program with a DOS command tail */
static int d_run_prog(const char *prog, const char *tail)
{
	str o;
	strlist w;
	int i, rc;
	sinit(&o);
	d_shq(&o, prog);
	linit(&w);
	{
		/* the words of the tail as they are, "quotes" keeping blanks */
		const char *p = tail;
		while (*p) {
			str a;
			while (*p == ' ' || *p == '\t') p++;
			if (!*p) break;
			sinit(&a);
			while (*p && *p != ' ' && *p != '\t') {
				if (*p == '"') { for (p++; *p && *p != '"'; p++) sadd(&a, *p); if (*p) p++; }
				else sadd(&a, *p++);
			}
			ladd(&w, a.s);
		}
	}
	for (i = 0; i < w.n; i++) { sadd(&o, ' '); d_shq(&o, w.v[i]); }
	lfree(&w);
	fflush(stdout);
	rc = run_line(o.s);
	free(o.s);
	d_errorlevel = rc;
	return rc;
}

/* ---------------------------------------------------------------- */
/* batch files                                                         */
/* ---------------------------------------------------------------- */
static const char *meagre_prompt(void);

static int d_run_batch(const char *host, int argc, char **argv)
{
	FILE *f;
	char buf[LINEMAX];
	d_batch b, *outer = d_bat;
	int i;
	if (d_depth >= 16) { printf("Batch files nested too deeply\n"); return 1; }
	if (!(f = fopen(host, "r"))) { printf("Batch file missing\n"); return 1; }
	memset(&b, 0, sizeof b);
	snprintf(b.path, sizeof b.path, "%s", host);
	linit(&b.lines);
	while (fgets(buf, sizeof buf, f)) {
		char *e = buf + strlen(buf);
		while (e > buf && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == 26)) *--e = 0;
		ladd(&b.lines, xstrdup(buf));
	}
	fclose(f);
	b.argv = xmalloc((argc + 1) * sizeof(char *));
	for (i = 0; i < argc; i++) b.argv[i] = xstrdup(argv[i]);
	b.argv[argc] = 0;
	b.argc = argc;
	d_bat = &b;
	d_depth++;
	while (b.pc < b.lines.n && !b.stop && !d_quit) {
		char *line = b.lines.v[b.pc++], *s = line, *x;
		int quiet = 0;
		if (got_int) {
			got_int = 0;
			if (d_yes("\nTerminate batch job (Y/N)?")) break;
		}
		while (*s == ' ' || *s == '\t') s++;
		if (!*s || *s == ':') continue;                /* a label */
		if (*s == '@') { quiet = 1; s++; }
		x = d_subst(s);
		if (d_echo && !quiet) {
			printf("\n%s%s\n", meagre_prompt(), x);
			fflush(stdout);
		}
		d_exec_line(x);
		free(x);
	}
	d_depth--;
	d_bat = outer;
	for (i = 0; i < argc; i++) free(b.argv[i]);
	free(b.argv);
	lfree(&b.lines);
	return d_errorlevel;
}

/* GOTO label: the line after ":LABEL" (":EOF" ends the file) */
static int d_goto(const char *label)
{
	int i;
	const char *l = label[0] == ':' ? label + 1 : label;
	if (!d_bat) return 0;
	if (!strcasecmp(l, "EOF")) { d_bat->stop = 1; return 0; }
	for (i = 0; i < d_bat->lines.n; i++) {
		const char *s = d_bat->lines.v[i];
		while (*s == ' ' || *s == '\t') s++;
		if (*s == ':' && !strncasecmp(s + 1, l, strlen(l)) &&
		    (!s[1 + strlen(l)] || s[1 + strlen(l)] == ' ' || s[1 + strlen(l)] == '\t')) {
			d_bat->pc = i + 1;
			return 0;
		}
	}
	printf("Label not found\n");
	d_bat->stop = 1;
	return 1;
}

/* ---------------------------------------------------------------- */
/* redirection and pipes                                               */
/* ---------------------------------------------------------------- */
/* take "> file", ">> file" and "< file" out of a command */
static void d_redirects(char *cmd, char *out, int omax, int *append, char *in, int imax)
{
	char *p = cmd;
	int q = 0;
	out[0] = in[0] = 0;
	*append = 0;
	while (*p) {
		if (*p == '"') { q = !q; p++; continue; }
		if (!q && (*p == '>' || *p == '<')) {
			char *start = p, *t;
			int is_in = *p == '<', app = 0, n = 0;
			char name[300];
			p++;
			if (!is_in && *p == '>') { app = 1; p++; }
			while (*p == ' ' || *p == '\t') p++;
			while (*p && *p != ' ' && *p != '\t' && *p != '>' && *p != '<' && n < 299) name[n++] = *p++;
			name[n] = 0;
			if (is_in) snprintf(in, imax, "%s", name);
			else { snprintf(out, omax, "%s", name); *append = app; }
			for (t = start; t < p; t++) *t = ' ';
			continue;
		}
		p++;
	}
}

static int d_open_redirect(const char *name, int flags)
{
	char h[400];
	if (!strcasecmp(name, "NUL") || !strcasecmp(name, "NUL:")) {
#ifdef __MINT__
		return open("u:/dev/null", flags, 0666);
#else
		return open("/dev/null", flags, 0666);
#endif
	}
	if (!strcasecmp(name, "PRN") || !strcasecmp(name, "LPT1")) {
#ifdef __MINT__
		return open("u:/dev/prn", flags, 0666);
#else
		return -1;
#endif
	}
	if (!strcasecmp(name, "CON")) return dup(flags & O_WRONLY ? 1 : 0);
	d_host(name, h, sizeof h);
	return open(h, flags, 0666);
}

/* one command, with its redirections */
static int d_exec_redirected(char *cmd)
{
	char out[300], in[300];
	int append, so = -1, si = -1, fd, rc;
	d_redirects(cmd, out, sizeof out, &append, in, sizeof in);
	{
		/* (no blanks left behind where "> file" was: ECHO would show them) */
		int n = (int)strlen(cmd);
		while (n > 0 && (cmd[n - 1] == ' ' || cmd[n - 1] == '\t')) cmd[--n] = 0;
	}
	fflush(stdout);
	if (in[0]) {
		fd = d_open_redirect(in, O_RDONLY);
		if (fd < 0) { printf("File not found - %s\n", in); return 1; }
		si = dup(0);
		dup2(fd, 0);
		close(fd);
	}
	if (out[0]) {
		fd = d_open_redirect(out, O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC));
		if (fd < 0) {
			if (si >= 0) { dup2(si, 0); close(si); }
			printf("Access denied - %s\n", out);
			return 1;
		}
		so = dup(1);
		dup2(fd, 1);
		close(fd);
	}
	rc = d_exec_simple(cmd);
	fflush(stdout);
	if (so >= 0) { dup2(so, 1); close(so); }
	if (si >= 0) { dup2(si, 0); close(si); }
	return rc;
}

/* a | b | c: as DOS did it, through temporary files */
static int d_exec_pipeline(const char *line)
{
	char *copy = xstrdup(line), *parts[16], *p;
	int n = 0, i, q = 0, rc = 0;
	char tmp[2][300];
	parts[n++] = copy;
	for (p = copy; *p && n < 16; p++) {
		if (*p == '"') q = !q;
		if (!q && *p == '|') { *p = 0; parts[n++] = p + 1; }
	}
	if (n == 1) { rc = d_exec_redirected(copy); free(copy); return rc; }
	tp_tmpname(tmp[0], sizeof tmp[0], "DSP", (int)(getpid() % 1000) * 2);
	tp_tmpname(tmp[1], sizeof tmp[1], "DSP", (int)(getpid() % 1000) * 2 + 1);
	for (i = 0; i < n && !got_int; i++) {
		int so = -1, si = -1, fd;
		const char *rd = tmp[(i + 1) & 1], *wr = tmp[i & 1];
		fflush(stdout);
		if (i > 0) {
			fd = open(rd, O_RDONLY);
			if (fd >= 0) { si = dup(0); dup2(fd, 0); close(fd); }
		}
		if (i < n - 1) {
			fd = open(wr, O_WRONLY | O_CREAT | O_TRUNC, 0666);
			if (fd >= 0) { so = dup(1); dup2(fd, 1); close(fd); }
		}
		rc = d_exec_redirected(parts[i]);
		fflush(stdout);
		if (so >= 0) { dup2(so, 1); close(so); }
		if (si >= 0) { dup2(si, 0); close(si); }
	}
	unlink(tmp[0]);
	unlink(tmp[1]);
	free(copy);
	return rc;
}

/* a line: the commands of it */
static int d_exec_line(const char *line)
{
	const char *s = line;
	while (*s == ' ' || *s == '\t' || *s == '@') s++;
	if (!*s) return 0;
	got_int = 0;
	return d_exec_pipeline(s);
}
