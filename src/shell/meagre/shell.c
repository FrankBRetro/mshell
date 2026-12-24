/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * shell.c - the MeagREDOS-style command line: variables, aliases,
 * redirection, pipes, RUN, scripts (EXECUTE with .KEY, IF/ELSE/ENDIF,
 * SKIP/LAB, FAILAT, QUIT) and the commands built into the shell.
 */

typedef int (*acmd_fn)(rargs *r, const char *argline);
typedef struct {
	const char *name;          /* display spelling, e.g. "MakeDir" */
	const char *tmpl;
	acmd_fn fn;
	int internal;              /* 1: part of the shell itself (Which: INTERNAL),
	                              2: a program in SYS:C (fn is 0) */
	const char *help;
} acmd;

static const acmd *a_find_cmd(const char *name);
static void a_list_cmds(void);
static int a_execute_line(const char *line, int bg);
static int a_execute_file(const char *name, const char *args);

static int a_cli_num = 1;
static int a_failat = A_ERROR;
static long a_stack = 8192;
static char a_prompt_fmt[160] = "%N.%S> ";
static char *a_orig_path;

/* ---------------------------------------------------------------- */
/* local variables (SET), aliases, residents                         */
/* ---------------------------------------------------------------- */
#define A_MAXVARS 96
static struct { char *name, *value; } a_vars[A_MAXVARS], a_alias[A_MAXVARS], a_res[32];
static int a_nvars, a_nalias, a_nres;

static int a_tab_find(void *tab, int n, const char *name)
{
	struct { char *name, *value; } *t = tab;
	int i;
	for (i = 0; i < n; i++) if (a_eq(t[i].name, name)) return i;
	return -1;
}

static void a_tab_set(void *tab, int *n, int max, const char *name, const char *value)
{
	struct { char *name, *value; } *t = tab;
	int i = a_tab_find(tab, *n, name);
	if (i < 0) {
		if (*n >= max) return;
		i = (*n)++;
		t[i].name = xstrdup(name);
	} else free(t[i].value);
	t[i].value = xstrdup(value);
}

static int a_tab_del(void *tab, int *n, const char *name)
{
	struct { char *name, *value; } *t = tab;
	int i = a_tab_find(tab, *n, name);
	if (i < 0) return -1;
	free(t[i].name);
	free(t[i].value);
	memmove(&t[i], &t[i + 1], (*n - i - 1) * sizeof t[0]);
	(*n)--;
	return 0;
}

/* environment lookup without regard to case (MeagREDOS names aren't case sensitive) */
static const char *a_getenv(const char *name)
{
	char **e;
	size_t l = strlen(name);
	const char *v = getenv(name);
	if (v) return v;
	for (e = environ; *e; e++) if (!strncasecmp(*e, name, l) && (*e)[l] == '=') return *e + l + 1;
	return 0;
}

static const char *a_version_string(void);

static const char *a_getvar(const char *name)
{
	static char num[32];
	int i = a_tab_find(a_vars, a_nvars, name);
	if (i >= 0) return a_vars[i].value;
	if (a_eq(name, "RC")) { sprintf(num, "%d", a_rc); return num; }
	if (a_eq(name, "Result2")) { sprintf(num, "%ld", a_result2 >= 10000 ? 0 : a_result2); return num; }
	if (a_eq(name, "Process")) { sprintf(num, "%d", a_cli_num); return num; }
	if (a_eq(name, "Kickstart") || a_eq(name, "Workbench")) return a_version_string();
	return a_getenv(name);
}

/* ---------------------------------------------------------------- */
/* line scanning helpers                                             */
/* ---------------------------------------------------------------- */
/* position of the first unquoted c in s, or 0 */
static const char *a_unquoted(const char *s, int c)
{
	int q = 0;
	for (; *s; s++) {
		if (q && *s == '*' && s[1]) { s++; continue; }
		if (*s == '"') q = !q;
		else if (!q && *s == c) return s;
	}
	return 0;
}

/* first word (unquoted, malloc'ed) and pointer to the rest */
static char *a_first_word(const char *s, const char **rest)
{
	str w;
	sinit(&w);
	while (*s == ' ' || *s == '\t') s++;
	if (*s == '"') {
		s++;
		while (*s && *s != '"') sadd(&w, *s++);
		if (*s) s++;
	} else while (*s && *s != ' ' && *s != '\t') sadd(&w, *s++);
	if (rest) *rest = s;
	return w.s;
}

static int a_capture(const char *cmd, str *out);

/* $var, ${var} and `command` substitution */
static char *a_expand(const char *in)
{
	str o;
	const char *p = in;
	int q = 0;
	sinit(&o);
	while (*p) {
		if (*p == '*' && p[1] == '$') { sadd(&o, '$'); p += 2; continue; }
		if (q && *p == '*' && p[1]) { sadd(&o, *p++); sadd(&o, *p++); continue; }
		if (*p == '"') { q = !q; sadd(&o, *p++); continue; }
		if (*p == '$' && (p[1] == '{' || isalnum((unsigned char)p[1]) || p[1] == '_')) {
			char name[64];
			int n = 0;
			const char *s = p + 1, *v;
			if (*s == '{') {
				s++;
				while (*s && *s != '}' && n < 63) name[n++] = *s++;
				if (*s == '}') s++;
			} else while ((isalnum((unsigned char)*s) || *s == '_' || *s == '.') && n < 63) name[n++] = *s++;
			name[n] = 0;
			if ((v = a_getvar(name)) != 0) { sadds(&o, v); p = s; continue; }
			sadd(&o, *p++);
			continue;
		}
		if (*p == '`' && !q) {
			const char *e = strchr(p + 1, '`');
			if (e) {
				char *cmd = xmalloc(e - p);
				str cap;
				memcpy(cmd, p + 1, e - p - 1);
				cmd[e - p - 1] = 0;
				sinit(&cap);
				a_capture(cmd, &cap);
				while (cap.len && (cap.s[cap.len - 1] == '\n' || cap.s[cap.len - 1] == ' ')) cap.s[--cap.len] = 0;
				{
					int i;
					for (i = 0; i < cap.len; i++) if (cap.s[i] == '\n' || cap.s[i] == '\r') cap.s[i] = ' ';
				}
				sadds(&o, cap.s);
				free(cap.s);
				free(cmd);
				p = e + 1;
				continue;
			}
		}
		sadd(&o, *p++);
	}
	return o.s;
}

/* ---------------------------------------------------------------- */
/* building "msh" command text for external programs                 */
/* ---------------------------------------------------------------- */
static void a_shq(str *o, const char *s)
{
	sadd(o, '\'');
	for (; *s; s++) {
		if (*s == '\'') sadds(o, "'\\''");
		else sadd(o, *s);
	}
	sadd(o, '\'');
}

typedef struct { int type; char *target; } a_redir;   /* type: '<', '>', 'A' (>>) */

/* take the redirections out of a command; returns the remaining text */
static char *a_take_redirs(const char *text, a_redir *r, int *nr, int max)
{
	a_tok *t;
	int n = a_tokenize(text, &t), i;
	str o;
	sinit(&o);
	*nr = 0;
	for (i = 0; i < n; i++) {
		const char *w = t[i].text;
		if (!t[i].quoted && (w[0] == '>' || w[0] == '<') && *nr < max) {
			int ty = w[0] == '<' ? '<' : (w[1] == '>' ? 'A' : '>');
			const char *f = w + (ty == 'A' ? 2 : 1);
			if (!*f && i + 1 < n) f = t[++i].text;
			if (*f) { r[*nr].type = ty; r[*nr].target = xstrdup(f); (*nr)++; continue; }
		}
		if (o.len) sadd(&o, ' ');
		{
			int k;
			for (k = t[i].start; k < t[i].end; k++) sadd(&o, text[k]);
		}
	}
	a_free_toks(t, n);
	return o.s;
}

static void a_free_redirs(a_redir *r, int nr)
{
	int i;
	for (i = 0; i < nr; i++) free(r[i].target);
}

/* append redirections in msh syntax */
static int a_redirs_text(str *o, a_redir *r, int nr)
{
	int i;
	for (i = 0; i < nr; i++) {
		char *h = a_path_or_fault(r[i].target, "Redirection");
		if (!h) return -1;
		sadds(o, r[i].type == '<' ? " < " : r[i].type == 'A' ? " >> " : " > ");
		a_shq(o, h);
		free(h);
	}
	return 0;
}

/* arguments of an external program: patterns expanded, MeagRE device
 * names translated, quotes removed */
static void a_external_args(str *o, const char *argline)
{
	a_tok *t;
	int n = a_tokenize(argline, &t), i;
	for (i = 0; i < n; i++) {
		const char *w = t[i].text;
		if (!t[i].quoted && a_is_pattern(w) && strcmp(w, "?")) {
			strlist m;
			int k;
			linit(&m);
			if (a_expand_pattern(w, &m) > 0) {
				for (k = 0; k < m.n; k++) {
					char *h = a_path(m.v[k]);
					sadd(o, ' ');
					a_shq(o, h ? h : m.v[k]);
					free(h);
				}
				lfree(&m);
				continue;
			}
			lfree(&m);
		}
		sadd(o, ' ');
		if (!t[i].quoted && a_has_device(w)) {
			char *h = a_path(w);
			a_shq(o, h ? h : w);
			free(h);
		} else a_shq(o, w);
	}
	a_free_toks(t, n);
}

/* ---------------------------------------------------------------- */
/* command resolution                                                */
/* ---------------------------------------------------------------- */
static int a_is_binary(const char *host)
{
	unsigned char b[4] = { 0, 0, 0, 0 };
	int fd = open(host, O_RDONLY), n;
	if (fd < 0) return 1;
	n = read(fd, b, 4);
	close(fd);
	if (n < 2) return 0;
	if (b[0] == 0x60 && b[1] == 0x1a) return 1;            /* TOS/MiNT program */
	if (b[0] == '#' && b[1] == '!') return 1;              /* host script */
	if (n >= 4 && b[0] == 0x7f && b[1] == 'E') return 1;   /* ELF (host) */
	return 0;
}

/* a script file: a text file found as given or in the current dir / PATH */
static char *a_find_script(const char *name)
{
	char *h = a_path(name), dir[300], *c;
	const char *p;
	struct stat st;
	if (!h) return 0;
	if (stat(h, &st) == 0 && S_ISREG(st.st_mode) && !a_is_binary(h)) return h;
	if (strchr(name, ':') || strchr(name, '/')) { free(h); return 0; }
	free(h);
	p = getenv("PATH");
	while (p && path_next(&p, dir, sizeof dir)) {
		c = a_join(dir, name);
		if (stat(c, &st) == 0 && S_ISREG(st.st_mode) && !a_is_binary(c)) return c;
		free(c);
	}
	return 0;
}

/* find an external program for an MeagRE command name (malloc'ed host
 * path); text files are scripts, not programs */
static char *a_find_program_any(const char *name)
{
	int i = a_tab_find(a_res, a_nres, name);
	char *h, *p;
	if (i >= 0) return find_program(a_res[i].value);
	if (!strchr(name, ':') && !strchr(name, '/') && !strchr(name, '\\')) return find_program(name);
	h = a_path(name);
	if (!h) return 0;
	p = find_program(h);
	if (!p && !strchr(h, '/')) {
		char *h2 = a_strcat3("./", h, "");
		p = find_program(h2);
		free(h2);
	}
	free(h);
	return p;
}

static char *a_find_program(const char *name)
{
	char *p = a_find_program_any(name);
	if (p && !a_is_binary(p)) { free(p); p = 0; }
	return p;
}

/* ---------------------------------------------------------------- */
/* the commands kept in SYS:C                                        */
/* ---------------------------------------------------------------- */
/* their file name: the command's name, upper case, cut to 8 letters */
static void a_ccmd_name(const acmd *c, char *out)
{
	int k;
	for (k = 0; c->name[k] && k < 8; k++) out[k] = (char)toupper((unsigned char)c->name[k]);
	strcpy(out + k, ".TTP");
}

/* RESIDENT: copies of SYS:C programs on the RAM disk, shared by every
 * ASH (RAM:RESIDENT), so they load from memory */
static int a_res_dir(char *out, int max)
{
	a_ramdir();
	if (!a_ram_disk) return 0;
	snprintf(out, max, "%s/RESIDENT", a_ram);
	return 1;
}

/* the program of a SYS:C command (malloc'ed), the resident copy first */
static char *a_ccmd_path(const acmd *c)
{
	char n[16], dir[400], *p;
	a_ccmd_name(c, n);
	if (a_res_dir(dir, sizeof dir)) {
		p = a_strcat3(dir, "/", n);
		if (a_exists(p)) return p;
		free(p);
	}
	return a_strcat3(a_base, "C/", n);
}

/* the msh command line that runs one: ASH_ARGS='args as typed' prog */
static void a_ccmd_text(str *o, const acmd *c, const char *args)
{
	char *p = a_ccmd_path(c);
	while (*args == ' ') args++;
	sadds(o, "ASH_ARGS=");
	a_shq(o, args);
	sadd(o, ' ');
	a_shq(o, p);
	free(p);
}

/* its exit status back to a return code: 160 + n carries the fault code
 * of entry n of the table ("Why") */
static int a_ccmd_rc(int st)
{
	if (st >= 160 && st < 160 + (int)(sizeof a_faults / sizeof a_faults[0])) {
		a_result2 = a_faults[st - 160].code;
		return A_ERROR;
	}
	if (st == 127 || st == 126) {
		fprintf(stderr, "Can't run the command (is SYS:C there?)\n");
		a_result2 = 205;
		return A_ERROR;
	}
	if (st == 128 + SIGINT) { a_result2 = 304; return A_ERROR; }
	return st;
}

/* ---------------------------------------------------------------- */
/* running commands                                                  */
/* ---------------------------------------------------------------- */
static int c_why(rargs *r, const char *al);
static int a_call(const acmd *c, const char *argline)
{
	rargs r;
	int e, rc;
	e = ra_parse(&r, c->tmpl, argline);
	if (e == RA_HELP) {
		char line[LINEMAX];
		int n = 0;
		unsigned char ch;
		ra_free(&r);
		printf("%s: ", c->tmpl);
		fflush(stdout);
		while (n < (int)sizeof line - 1 && read(0, &ch, 1) == 1 && ch != '\n') if (ch != '\r') line[n++] = ch;
		line[n] = 0;
		e = ra_parse(&r, c->tmpl, line);
	}
	if (e) {
		a_fault(c->name, e);
		ra_free(&r);
		return A_ERROR;
	}
	if (c->fn != c_why) a_result2 = 0;      /* (Why explains the one before) */
	rc = c->fn(&r, argline);
	ra_free(&r);
	fflush(stdout);
	fflush(stderr);
	return rc;
}

/* run one command (no pipe), in the shell when it is built in */
static int a_run_simple(const char *text, int bg, int depth);

/* the command text a child "msh -A -c" runs */
static void a_self_stage(str *o, const char *text)
{
	a_shq(o, self_path ? self_path : "ash");
	sadds(o, " -c ");
	a_shq(o, text);
}

/* an external stage in msh syntax; 0 on success, else the return code */
static int a_external_text(str *o, const char *text, int *is_internal)
{
	a_redir r[8];
	int nr, rc = 0;
	char *rest = a_take_redirs(text, r, &nr, 8), *name, *prog;
	const char *args;
	*is_internal = 0;
	name = a_first_word(rest, &args);
	if (!*name) { free(name); free(rest); a_free_redirs(r, nr); return 0; }
	if (a_find_cmd(name) && a_find_cmd(name)->internal == 2) {
		a_ccmd_text(o, a_find_cmd(name), args);
		if (a_redirs_text(o, r, nr) < 0) rc = A_ERROR;
	} else if (a_find_cmd(name) || a_tab_find(a_alias, a_nalias, name) >= 0 || a_find_script(name)) {
		*is_internal = 1;
		a_self_stage(o, text);
	} else if ((prog = a_find_program(name)) != 0) {
		a_shq(o, prog);
		free(prog);
		a_external_args(o, args);
		if (a_redirs_text(o, r, nr) < 0) rc = A_ERROR;
	} else {
		fprintf(stderr, "%s: Unknown command\n", name);
		a_result2 = 205;
		rc = A_ERROR;
	}
	free(name);
	free(rest);
	a_free_redirs(r, nr);
	return rc;
}

/* expand an alias at the start of text; returns new text or 0 */
static char *a_alias_expand(const char *text)
{
	const char *rest;
	char *name = a_first_word(text, &rest);
	int i = a_tab_find(a_alias, a_nalias, name);
	char *r = 0;
	free(name);
	if (i >= 0) {
		const char *v = a_alias[i].value, *br = strstr(v, "[]");
		while (*rest == ' ') rest++;
		if (br) {
			str o;
			sinit(&o);
			while (v < br) sadd(&o, *v++);
			sadds(&o, rest);
			sadds(&o, br + 2);
			r = o.s;
		} else r = a_strcat3(v, *rest ? " " : "", rest);
	}
	return r;
}

static int a_run_simple(const char *text, int bg, int depth)
{
	a_redir r[8];
	int nr, rc = 0, i;
	char *alias, *rest, *name;
	const char *args;
	const acmd *c;

	if (depth < 10 && (alias = a_alias_expand(text)) != 0) {
		rc = a_run_simple(alias, bg, depth + 1);
		free(alias);
		return rc;
	}
	if (bg) {
		/* RUN: a background job (built-in commands in a new shell) */
		str o;
		int internal;
		sinit(&o);
		rc = a_external_text(&o, text, &internal);
		if (!rc && o.len) {
			sadds(&o, " &");
			rc = run_line(o.s);
		}
		free(o.s);
		return rc;
	}

	rest = a_take_redirs(text, r, &nr, 8);
	name = a_first_word(rest, &args);
	if (!*name) { free(name); free(rest); a_free_redirs(r, nr); return a_rc; }

	if ((c = a_find_cmd(name)) != 0 && c->internal == 2) {
		str o;
		sinit(&o);
		a_ccmd_text(&o, c, args);
		if (a_redirs_text(&o, r, nr) == 0) rc = a_ccmd_rc(run_line(o.s));
		else rc = A_ERROR;
		free(o.s);
	} else if (c) {
		int s0 = dup(0), s1 = dup(1), ok = 1;
		fflush(stdout);
		for (i = 0; i < nr && ok; i++) {
			char *h = a_path_or_fault(r[i].target, c->name);
			int fd;
			if (!h) { ok = 0; break; }
			fd = r[i].type == '<' ? open(h, O_RDONLY) :
			     open(h, O_WRONLY | O_CREAT | (r[i].type == 'A' ? O_APPEND : O_TRUNC), 0666);
			if (fd < 0) { a_fault_errno(r[i].target); ok = 0; }
			else { dup2(fd, r[i].type == '<' ? 0 : 1); close(fd); }
			free(h);
		}
		rc = ok ? a_call(c, args) : A_ERROR;
		fflush(stdout);
		dup2(s0, 0); dup2(s1, 1);
		close(s0); close(s1);
	} else {
		char *prog = a_find_program(name), *script = 0;
		if (prog) {
			str o;
			sinit(&o);
			a_shq(&o, prog);
			a_external_args(&o, args);
			if (a_redirs_text(&o, r, nr) == 0) {
				rc = run_line(o.s);
				if (rc >= 126 && rc <= 127) rc = A_ERROR;
				else if (rc == 128 + SIGINT) rc = A_ERROR;
			} else rc = A_ERROR;
			free(o.s);
			free(prog);
		} else {
			char *h = a_path(name);
			const char *a2 = args;
			while (*a2 == ' ') a2++;
			if (!*a2 && h && (a_is_dir(h) || name[strlen(name) - 1] == ':' || name[strlen(name) - 1] == '/')) {
				/* implied CD */
				if (chdir(h) < 0) { fprintf(stderr, "Can't find %s\n", name); rc = A_ERROR; }
				else set_cwd_vars(0);
			} else if ((script = a_find_script(name)) != 0) {
				int s0 = dup(0), s1 = dup(1), ok = 1;
				char disp[400];
				fflush(stdout);
				for (i = 0; i < nr && ok; i++) {
					char *h2 = a_path_or_fault(r[i].target, name);
					int fd;
					if (!h2) { ok = 0; break; }
					fd = r[i].type == '<' ? open(h2, O_RDONLY) :
					     open(h2, O_WRONLY | O_CREAT | (r[i].type == 'A' ? O_APPEND : O_TRUNC), 0666);
					if (fd < 0) { a_fault_errno(r[i].target); ok = 0; }
					else { dup2(fd, r[i].type == '<' ? 0 : 1); close(fd); }
					free(h2);
				}
				a_display(script, disp, sizeof disp);
				rc = ok ? a_execute_file(disp, args) : A_ERROR;
				fflush(stdout);
				dup2(s0, 0); dup2(s1, 1);
				close(s0); close(s1);
				free(script);
			} else {
				fprintf(stderr, "%s: Unknown command\n", name);
				a_result2 = 205;
				rc = A_ERROR;
			}
			free(h);
		}
	}
	free(name);
	free(rest);
	a_free_redirs(r, nr);
	return rc;
}

/* a whole line after variable expansion: a | b | c, or one command */
static int a_execute_line(const char *line, int bg)
{
	char *exp, *work;
	const char *bar;
	int rc;

	exp = a_expand(line);
	/* comments */
	{
		char *semi = (char *)a_unquoted(exp, ';');
		if (semi) *semi = 0;
	}
	work = exp;
	while (*work == ' ' || *work == '\t') work++;
	if (!*work) { free(exp); return a_rc; }

	bar = a_unquoted(work, '|');
	if (!bar) rc = a_run_simple(work, bg, 0);
	else {
		/* a pipeline: every stage is a process; built-in commands run in
		 * a new shell (ash -c) */
		str o;
		const char *p = work;
		int internal;
		sinit(&o);
		rc = 0;
		while (p && !rc) {
			const char *e = a_unquoted(p, '|');
			char *stage = e ? xmalloc(e - p + 1) : xstrdup(p);
			if (e) { memcpy(stage, p, e - p); stage[e - p] = 0; }
			if (o.len) sadds(&o, " | ");
			{
				char *al = a_alias_expand(stage);
				rc = a_external_text(&o, al ? al : stage, &internal);
				free(al);
			}
			free(stage);
			p = e ? e + 1 : 0;
		}
		if (!rc) {
			if (bg) sadds(&o, " &");
			rc = run_line(o.s);
			if (rc == 127 || rc == 126) rc = A_ERROR;
		}
		free(o.s);
	}
	free(exp);
	return rc;
}

/* run cmd with its output collected in out (for `backticks`) */
static int a_capture(const char *cmd, str *out)
{
	char tmp[400];
	int fd, s1, rc;
	sprintf(tmp, "%s/AMSH%04d.TMP", a_tmpdir(), (int)(getpid() % 10000));
	fd = open(tmp, O_RDWR | O_CREAT | O_TRUNC, 0600);
	if (fd < 0) return A_ERROR;
	fflush(stdout);
	s1 = dup(1);
	dup2(fd, 1);
	rc = a_execute_line(cmd, 0);
	fflush(stdout);
	dup2(s1, 1);
	close(s1);
	lseek(fd, 0, SEEK_SET);
	{
		char b[256];
		int n;
		while ((n = read(fd, b, sizeof b)) > 0) { int i; for (i = 0; i < n; i++) sadd(out, b[i]); }
	}
	close(fd);
	unlink(tmp);
	return rc;
}

/* ---------------------------------------------------------------- */
/* control flow: IF / ELSE / ENDIF state, scripts                    */
/* ---------------------------------------------------------------- */
#define A_MAXCOND 64
static signed char a_cond[A_MAXCOND];     /* 1 running, 0 skipped branch, 2 inside a skipped block */
static int a_ncond;

static int a_executing(void)
{
	int i;
	for (i = 0; i < a_ncond; i++) if (a_cond[i] != 1) return 0;
	return 1;
}

typedef struct a_script {
	char **lines;
	int n, pc;
	int quit, quit_rc;
	int base_cond;
	int skip_to;              /* -1, or the line to continue at */
	char bra, ket, dol, dot;
} a_script;
static a_script *a_scr;

/* one line, interactive or from a script */
static int a_run_line(const char *line)
{
	const char *rest;
	char *w = a_first_word(line, &rest);
	int rc;
	if (!a_executing()) {
		/* only follow the IF nesting while skipping */
		if (a_eq(w, "IF")) { if (a_ncond < A_MAXCOND) a_cond[a_ncond++] = 2; }
		else if (a_eq(w, "ELSE")) { if (a_ncond && a_cond[a_ncond - 1] != 2) a_cond[a_ncond - 1] = !a_cond[a_ncond - 1]; }
		else if (a_eq(w, "ENDIF")) { if (a_ncond) a_ncond--; }
		free(w);
		return a_rc;
	}
	free(w);
	rc = a_execute_line(line, 0);
	a_rc = rc;
	return rc;
}

/* substitute <key>, <key$default>, <$$> in a script line */
static char *a_script_subst(a_script *s, const char *line, rargs *ra, int have_args)
{
	str o;
	const char *p = line;
	sinit(&o);
	while (*p) {
		if (*p == s->bra) {
			const char *e = strchr(p + 1, s->ket);
			if (e) {
				char key[64], def[200];
				const char *d = memchr(p + 1, s->dol, e - p - 1);
				int k;
				snprintf(key, sizeof key, "%.*s", (int)((d ? d : e) - p - 1), p + 1);
				snprintf(def, sizeof def, "%.*s", d ? (int)(e - d - 1) : 0, d ? d + 1 : "");
				if (!strcmp(key, "$$")) {
					char n[16];
					sprintf(n, "%d", a_cli_num);
					sadds(&o, n);
					p = e + 1;
					continue;
				}
				k = have_args ? ra_idx(ra, key) : -1;
				if (k >= 0) {
					if (k >= 0 && ra->set[k]) {
						if (ra->flags[k] & RF_S) {
							const char *nm = ra->names[k], *eq = strchr(nm, '=');
							str x;
							sinit(&x);
							while (*nm && nm != eq) sadd(&x, *nm++);
							sadds(&o, x.s);
							free(x.s);
						} else if (ra->flags[k] & RF_M) {
							int j;
							for (j = 0; j < ra->m[k].n; j++) {
								if (j) sadd(&o, ' ');
								if (strchr(ra->m[k].v[j], ' ')) { sadd(&o, '"'); sadds(&o, ra->m[k].v[j]); sadd(&o, '"'); }
								else sadds(&o, ra->m[k].v[j]);
							}
						} else if (ra->s[k]) sadds(&o, ra->s[k]);
					} else sadds(&o, def);
					p = e + 1;
					continue;
				}
			}
		}
		sadd(&o, *p++);
	}
	return o.s;
}

static int a_execute_file(const char *name, const char *args)
{
	char *host = a_path(name), line[LINEMAX], tmpl[256] = "";
	FILE *f;
	a_script s, *outer = a_scr;
	rargs ra;
	int have_args = 0, rc = 0, saved_failat = a_failat, i;
	strlist defs;

	if (!host || !(f = fopen(host, "r"))) {
		fprintf(stderr, "EXECUTE: can't open %s\n", name);
		a_result2 = 205;
		free(host);
		return A_FAIL;
	}
	free(host);
	memset(&s, 0, sizeof s);
	s.bra = '<'; s.ket = '>'; s.dol = '$'; s.dot = '.';
	s.skip_to = -1;
	{
		int cap = 64;
		s.lines = xmalloc(cap * sizeof(char *));
		while (fgets(line, sizeof line, f)) {
			char *e = line + strlen(line);
			while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
			if (s.n + 1 >= cap) {
				char **nl = xmalloc(cap * 2 * sizeof(char *));
				memcpy(nl, s.lines, s.n * sizeof(char *));
				free(s.lines);
				s.lines = nl;
				cap *= 2;
			}
			s.lines[s.n++] = xstrdup(line);
		}
		fclose(f);
	}
	/* dot commands */
	linit(&defs);
	for (i = 0; i < s.n; i++) {
		const char *l = s.lines[i], *arg;
		char *w;
		if (l[0] != s.dot) continue;
		w = a_first_word(l + 1, &arg);
		while (*arg == ' ') arg++;
		if (a_eq(w, "KEY") || a_eq(w, "K")) snprintf(tmpl, sizeof tmpl, "%s", arg);
		else if (a_eq(w, "BRA") && *arg) s.bra = *arg;
		else if (a_eq(w, "KET") && *arg) s.ket = *arg;
		else if ((a_eq(w, "DOLLAR") || a_eq(w, "DOL")) && *arg) s.dol = *arg;
		else if (a_eq(w, "DOT") && *arg) s.dot = *arg;
		else if (a_eq(w, "DEFAULT") || a_eq(w, "DEF")) ladd(&defs, xstrdup(arg));
		free(w);
	}
	if (tmpl[0]) {
		int e = ra_parse(&ra, tmpl, args ? args : "");
		if (e) {
			a_fault("EXECUTE", e == RA_HELP ? 116 : e);
			ra_free(&ra);
			for (i = 0; i < s.n; i++) free(s.lines[i]);
			free(s.lines);
			lfree(&defs);
			return A_FAIL;
		}
		have_args = 1;
		/* .DEF name value for keys not given */
		for (i = 0; i < defs.n; i++) {
			const char *v;
			char *k = a_first_word(defs.v[i], &v), *val;
			int idx = ra_idx(&ra, k);
			while (*v == ' ') v++;
			val = a_first_word(v, 0);
			if (idx >= 0 && !ra.set[idx]) { free(ra.s[idx]); ra.s[idx] = val; ra.set[idx] = 1; }
			else free(val);
			free(k);
		}
	}
	lfree(&defs);

	s.base_cond = a_ncond;
	a_scr = &s;
	if (!outer) a_broken = 0;
	for (s.pc = 0; s.pc < s.n && !s.quit; ) {
		char *l = s.lines[s.pc++], *x;
		if (l[0] == s.dot) continue;
		x = a_script_subst(&s, l, &ra, have_args);
		got_int = 0;
		rc = a_run_line(x);
		{
			const char *rest;
			char *w = a_first_word(x, &rest);
			if (rc >= a_failat && !s.quit && !a_broken && !got_int && a_executing()) {
				fflush(stdout);
				fprintf(stderr, "%s failed returncode %d\n", w, rc);
				s.quit = 1;
			}
			free(w);
		}
		free(x);
		if (got_int) { fprintf(stderr, "***Break\n"); a_broken = 1; rc = A_ERROR; break; }
		if (a_broken) { rc = A_ERROR; break; }        /* the command stopped at a Ctrl-C */
		/* Ctrl-D: this script stops after the command (Ctrl-C stops them all) */
		if (got_quit) { got_quit = 0; fflush(stdout); fprintf(stderr, "***Break\n"); rc = A_WARN; break; }
		if (s.skip_to >= 0) { s.pc = s.skip_to; s.skip_to = -1; }
	}
	if (s.quit) rc = s.quit_rc ? s.quit_rc : rc;
	a_ncond = s.base_cond;
	a_scr = outer;
	a_failat = saved_failat;
	if (have_args) ra_free(&ra);
	for (i = 0; i < s.n; i++) free(s.lines[i]);
	free(s.lines);
	a_rc = rc;
	return rc;
}

/* ---------------------------------------------------------------- */
/* commands built into the shell                                      */
/* ---------------------------------------------------------------- */
static int c_alias(rargs *r, const char *al)
{
	const char *n = ra_str(r, "NAME"), *s = ra_str(r, "STRING");
	int i;
	(void)al;
	if (!n) {
		for (i = 0; i < a_nalias; i++) printf("%-16s %s\n", a_alias[i].name, a_alias[i].value);
		return 0;
	}
	if (!s) {
		i = a_tab_find(a_alias, a_nalias, n);
		if (i >= 0) printf("%s\n", a_alias[i].value);
		return 0;
	}
	a_tab_set(a_alias, &a_nalias, A_MAXVARS, n, s);
	return 0;
}

static int c_unalias(rargs *r, const char *al)
{
	(void)al;
	if (!ra_str(r, "NAME")) return c_alias(r, "");
	a_tab_del(a_alias, &a_nalias, ra_str(r, "NAME"));
	return 0;
}

static int a_read_answer(char *buf, int max)
{
	int n = 0;
	unsigned char c;
	while (n < max - 1 && read(0, &c, 1) == 1 && c != '\n') if (c != '\r') buf[n++] = c;
	buf[n] = 0;
	return n;
}

static int c_ask(rargs *r, const char *al)
{
	char ans[64];
	(void)al;
	for (;;) {
		printf("%s ", ra_str(r, "PROMPT"));
		fflush(stdout);
		if (got_int) return A_WARN;
		a_read_answer(ans, sizeof ans);
		if (!strcasecmp(ans, "y") || !strcasecmp(ans, "yes")) return A_WARN;
		if (!strcasecmp(ans, "n") || !strcasecmp(ans, "no") || !ans[0]) return 0;
	}
}

static int c_cd(rargs *r, const char *al)
{
	const char *d = ra_str(r, "DIR");
	char *h, disp[400];
	(void)al;
	if (!d) {
		a_cwd_display(disp, sizeof disp);
		printf("%s\n", disp);
		return 0;
	}
	if (a_is_pattern(d)) {
		strlist m;
		linit(&m);
		if (a_expand_pattern(d, &m) == 1) h = a_path(m.v[0]);
		else {
			fprintf(stderr, m.n ? "CD: more than one directory matches\n" : "Can't find %s\n", d);
			lfree(&m);
			return A_ERROR;
		}
		lfree(&m);
	} else h = a_path_or_fault(d, "CD");
	if (!h) return A_ERROR;
	if (!a_is_dir(h)) {
		int ex = a_exists(h);
		if (ex) fprintf(stderr, "%s is not a directory\n", d);
		else fprintf(stderr, "Can't find %s\n", d);
		free(h);
		a_result2 = ex ? 212 : 205;
		return A_ERROR;
	}
	if (chdir(h) < 0) { a_fault_errno("CD"); free(h); return A_ERROR; }
	set_cwd_vars(0);
	free(h);
	return 0;
}

static int c_echo(rargs *r, const char *al)
{
	strlist *m = &r->m[0];
	str o;
	int i, first = ra_num(r, "FIRST", 0), len = ra_num(r, "LEN", -1);
	const char *to = ra_str(r, "TO");
	FILE *f = stdout;
	(void)al;
	sinit(&o);
	for (i = 0; m && i < m->n; i++) { if (i) sadd(&o, ' '); sadds(&o, m->v[i]); }
	if (to) {
		char *h = a_path_or_fault(to, "ECHO");
		if (!h) { free(o.s); return A_ERROR; }
		f = fopen(h, "w");
		free(h);
		if (!f) { a_fault_errno("ECHO"); free(o.s); return A_ERROR; }
	}
	{
		const char *s = o.s;
		int l = o.len;
		if (first > 0) { if (first - 1 < l) { s += first - 1; l -= first - 1; } else l = 0; }
		else if (len >= 0 && len < l) { s += l - len; l = len; }       /* LEN alone: the last LEN characters */
		if (first > 0 && len >= 0 && len < l) l = len;
		fwrite(s, 1, l, f);
	}
	if (!ra_sw(r, "NOLINE")) fputc('\n', f);
	if (f != stdout) fclose(f); else fflush(f);
	free(o.s);
	return 0;
}

static int c_else(rargs *r, const char *al)
{
	(void)r; (void)al;
	if (!a_ncond) { fprintf(stderr, "ELSE: must be within IF block\n"); return A_ERROR; }
	if (a_cond[a_ncond - 1] != 2) a_cond[a_ncond - 1] = !a_cond[a_ncond - 1];
	return a_rc;
}

static int c_endif(rargs *r, const char *al)
{
	(void)r; (void)al;
	if (!a_ncond) { fprintf(stderr, "ENDIF: must be within IF block\n"); return A_ERROR; }
	a_ncond--;
	return a_rc;
}

static int c_endcli(rargs *r, const char *al)
{
	(void)r; (void)al;
	if (interactive) printf("Process %d ending\n", a_cli_num);
	fflush(stdout);
	leave(0);
	return 0;
}

static int c_execute(rargs *r, const char *al)
{
	(void)al;
	return a_execute_file(ra_str(r, "FILE"), ra_str(r, "ARGS"));
}

static int c_failat(rargs *r, const char *al)
{
	(void)al;
	if (!ra_sw(r, "RCLIM")) { printf("Fail limit: %d\n", a_failat); return 0; }
	a_failat = (int)ra_num(r, "RCLIM", 10);
	return 0;
}

static int c_fault(rargs *r, const char *al)
{
	int k = 0, i;
	(void)al;
	for (i = 0; k >= 0 && i < r->m[k].n; i++) {
		long c = r->mnum[k][i];
		printf("Fault %ld: %s\n", c, a_fault_text(c));
	}
	return 0;
}

static int c_get(rargs *r, const char *al)
{
	int i = a_tab_find(a_vars, a_nvars, ra_str(r, "NAME"));
	(void)al;
	if (i < 0) { a_result2 = 205; return A_WARN; }
	printf("%s\n", a_vars[i].value);
	return 0;
}

static int c_set(rargs *r, const char *al)
{
	const char *n = ra_str(r, "NAME"), *s = ra_str(r, "STRING");
	int i;
	(void)al;
	if (!n) {
		for (i = 0; i < a_nvars; i++) printf("%-16s %s\n", a_vars[i].name, a_vars[i].value);
		return 0;
	}
	a_tab_set(a_vars, &a_nvars, A_MAXVARS, n, s ? s : "");
	return 0;
}

static int c_unset(rargs *r, const char *al)
{
	(void)al;
	if (!ra_str(r, "NAME")) return c_set(r, "");
	a_tab_del(a_vars, &a_nvars, ra_str(r, "NAME"));
	return 0;
}

/* global variables: ENV: files, also exported to programs */
static char *a_env_file(const char *name, int arc)
{
	char b[500];
	(void)arc;
	snprintf(b, sizeof b, "%sENV/%s", a_base, name);
	return xstrdup(b);
}

static int c_getenv(rargs *r, const char *al)
{
	const char *v = a_getenv(ra_str(r, "NAME"));
	(void)al;
	if (!v) { a_result2 = 205; return A_WARN; }
	printf("%s\n", v);
	return 0;
}

static int c_setenv(rargs *r, const char *al)
{
	const char *n = ra_str(r, "NAME"), *s = ra_str(r, "STRING");
	char **e;
	(void)al;
	if (!n) {
		for (e = environ; *e; e++) {
			const char *eq = strchr(*e, '=');
			if (eq) printf("%-16.*s %s\n", (int)(eq - *e), *e, eq + 1);
		}
		return 0;
	}
	setenv(n, s ? s : "", 1);
	{
		char *fn = a_env_file(n, 0);
		FILE *f;
		char envdir[450];
		snprintf(envdir, sizeof envdir, "%sENV", a_base);
		mkdir(envdir, 0777);
		if ((f = fopen(fn, "w")) != 0) { fputs(s ? s : "", f); fclose(f); }
		free(fn);
	}
	if (!strcmp(n, "PATH") || a_eq(n, "PATH")) setenv("PATH", s ? s : "", 1);
	return 0;
}

static int c_unsetenv(rargs *r, const char *al)
{
	const char *n = ra_str(r, "NAME");
	char *fn;
	(void)al;
	if (!n) return c_setenv(r, "");
	unsetenv(n);
	fn = a_env_file(n, 0);
	unlink(fn);
	free(fn);
	return 0;
}

/* load ENV: into the environment at start-up */
static void a_load_env(void)
{
	char dir[450];
	DIR *d;
	struct dirent *e;
	snprintf(dir, sizeof dir, "%sENV", a_base);
	if (!(d = opendir(dir))) return;
	while ((e = readdir(d)) != 0) {
		char *fn, val[512];
		int n;
		if (e->d_name[0] == '.' || getenv(e->d_name)) continue;
		fn = a_join(dir, e->d_name);
		if ((n = read_file_small(fn, val, sizeof val)) >= 0) {
			while (n > 0 && (val[n - 1] == '\n' || val[n - 1] == '\r')) val[--n] = 0;
			if (!a_eq(e->d_name, "PATH")) setenv(e->d_name, val, 0);
		}
		free(fn);
	}
	closedir(d);
}

static int a_compare(const char *a, const char *b, int val)
{
	if (val) {
		long x = strtol(a, 0, 0), y = strtol(b, 0, 0);
		return x < y ? -1 : x > y;
	}
	return strcasecmp(a, b);
}

static int c_if(rargs *r, const char *al)
{
	int cond = 0, val = ra_sw(r, "VAL"), k_a = 4;
	const char *a = r->s[k_a];
	(void)al;
	if (ra_sw(r, "WARN")) cond = a_rc >= A_WARN;
	else if (ra_sw(r, "ERROR")) cond = a_rc >= A_ERROR;
	else if (ra_sw(r, "FAIL")) cond = a_rc >= A_FAIL;
	else if (ra_str(r, "EXISTS")) {
		char *h = a_path(ra_str(r, "EXISTS"));
		cond = h && a_exists(h);
		free(h);
	} else if (ra_str(r, "EQ")) cond = a && a_compare(a, ra_str(r, "EQ"), val) == 0;
	else if (ra_str(r, "GT")) cond = a && a_compare(a, ra_str(r, "GT"), val) > 0;
	else if (ra_str(r, "GE")) cond = a && a_compare(a, ra_str(r, "GE"), val) >= 0;
	if (ra_sw(r, "NOT")) cond = !cond;
	if (a_ncond >= A_MAXCOND) { fprintf(stderr, "IF: too many levels\n"); return A_FAIL; }
	a_cond[a_ncond++] = cond ? 1 : 0;
	return a_rc;
}

static int c_lab(rargs *r, const char *al) { (void)r; (void)al; return a_rc; }

static int c_skip(rargs *r, const char *al)
{
	const char *lab = ra_str(r, "LABEL");
	int i, from;
	(void)al;
	if (!a_scr) { fprintf(stderr, "SKIP: must be in a command file\n"); return A_ERROR; }
	from = ra_sw(r, "BACK") ? 0 : a_scr->pc;
	for (i = from; i < a_scr->n; i++) {
		const char *rest;
		char *w = a_first_word(a_scr->lines[i], &rest), *l2;
		int hit = 0;
		if (lab && a_eq(w, "LAB")) {
			l2 = a_first_word(rest, 0);
			hit = a_eq(l2, lab);
			free(l2);
		} else if (!lab && a_eq(w, "ENDSKIP")) hit = 1;
		free(w);
		if (hit) {
			a_scr->skip_to = i + 1;
			a_ncond = a_scr->base_cond;
			return a_rc;
		}
	}
	fprintf(stderr, "SKIP: label \"%s\" not found by Skip\n", lab ? lab : "ENDSKIP");
	return A_FAIL;
}

static int c_quit(rargs *r, const char *al)
{
	int rc = (int)ra_num(r, "RC", 0);
	(void)al;
	if (a_scr) { a_scr->quit = 1; a_scr->quit_rc = rc; }
	return rc;
}

/* NewShell, NewCLI: a new shell in a window of its own, as on the Amiga
 * (WINDOW "CON:x/y/width/height/title" places it), or with TAB in a new
 * tab of this window */
static int c_newshell(rargs *r, const char *al)
{
	const char *win = ra_str(r, "WINDOW");
	char buf[200];
	(void)al;
	if (!getenv("MSTERM")) { fprintf(stderr, "NEWSHELL: needs MShell to open a new shell\n"); return A_ERROR; }
	fflush(stdout);
	if (ra_sw(r, "TAB")) { put("\033]777;newtab\007"); return 0; }
	if (win) {
		const char *c = strchr(win, ':');
		win = c ? c + 1 : win;                        /* CON:, RAW:, NEWCON: ... */
	}
	snprintf(buf, sizeof buf, "\033]777;newwin;%.150s\007", win ? win : "");
	put(buf);
	return 0;
}

/* PATH: the program search path ($PATH, ';' separated host folders) */
static int c_path(rargs *r, const char *al)
{
	strlist *m = ra_multi(r, "PATH");
	const char *cur = getenv("PATH");
	strlist dirs;
	char d[300];
	const char *p = cur;
	str o;
	int i, k;
	(void)al;
	linit(&dirs);
	while (p && *p && path_next(&p, d, sizeof d)) ladd(&dirs, xstrdup(d));
	if (ra_sw(r, "RESET")) {
		lfree(&dirs);
		linit(&dirs);
		if (!m || !m->n) {
			p = a_orig_path;
			while (p && *p && path_next(&p, d, sizeof d)) ladd(&dirs, xstrdup(d));
		}
	}
	for (i = 0; m && i < m->n; i++) {
		char *h = a_path_or_fault(m->v[i], "PATH");
		if (!h) continue;
		if (ra_sw(r, "REMOVE")) {
			for (k = 0; k < dirs.n; k++)
				if (!strcasecmp(dirs.v[k], h)) { free(dirs.v[k]); memmove(dirs.v + k, dirs.v + k + 1, (dirs.n - k) * sizeof(char *)); dirs.n--; k--; }
			free(h);
		} else {
			if (!a_is_dir(h) && !ra_sw(r, "QUIET")) fprintf(stderr, "PATH: %s: %s\n", m->v[i], a_fault_text(204));
			if (ra_sw(r, "HEAD")) {
				ladd(&dirs, 0);
				memmove(dirs.v + 1, dirs.v, (dirs.n - 1) * sizeof(char *));
				dirs.v[0] = h;
			} else ladd(&dirs, h);
		}
	}
	if ((m && m->n) || ra_sw(r, "RESET")) {
		sinit(&o);
		for (k = 0; k < dirs.n; k++) { if (k) sadd(&o, ';'); sadds(&o, dirs.v[k]); }
		if (dirs.n == 1) sadd(&o, ';');       /* keep drive letters from looking like separators */
		setenv("PATH", o.s, 1);
		free(o.s);
	}
	if (ra_sw(r, "SHOW") || !m || !m->n) {
		if (!ra_sw(r, "RESET") || ra_sw(r, "SHOW")) {
			printf("Current directory\n");
			for (k = 0; k < dirs.n; k++) {
				char disp[400];
				a_display(dirs.v[k], disp, sizeof disp);
				printf("%s\n", disp);
			}
		}
	}
	lfree(&dirs);
	return 0;
}

/* PUSHCD / POPCD / SWAPCD */
static char *a_dirstack[16];
static int a_ndirs;

static int c_pushcd(rargs *r, const char *al)
{
	char cwd[512];
	int rc;
	if (a_ndirs >= 16) { fprintf(stderr, "PUSHCD: directory stack is full\n"); return A_ERROR; }
	if (!getcwd(cwd, sizeof cwd)) return A_ERROR;
	if (ra_str(r, "DIR") && (rc = c_cd(r, al)) != 0) return rc;
	a_dirstack[a_ndirs++] = xstrdup(cwd);
	return 0;
}

static int c_popcd(rargs *r, const char *al)
{
	(void)r; (void)al;
	if (!a_ndirs) { fprintf(stderr, "POPCD: directory stack is empty\n"); return A_WARN; }
	if (chdir(a_dirstack[--a_ndirs]) < 0) a_fault_errno("POPCD");
	free(a_dirstack[a_ndirs]);
	set_cwd_vars(0);
	return 0;
}

static int c_swapcd(rargs *r, const char *al)
{
	char cwd[512];
	(void)r; (void)al;
	if (!a_ndirs) { fprintf(stderr, "SWAPCD: directory stack is empty\n"); return A_WARN; }
	if (!getcwd(cwd, sizeof cwd)) return A_ERROR;
	if (chdir(a_dirstack[a_ndirs - 1]) < 0) { a_fault_errno("SWAPCD"); return A_ERROR; }
	free(a_dirstack[a_ndirs - 1]);
	a_dirstack[a_ndirs - 1] = xstrdup(cwd);
	set_cwd_vars(0);
	return 0;
}

static int c_prompt(rargs *r, const char *al)
{
	(void)al;
	snprintf(a_prompt_fmt, sizeof a_prompt_fmt, "%s", ra_str(r, "PROMPT") ? ra_str(r, "PROMPT") : "%N.%S> ");
	return 0;
}

/* copy a file (RESIDENT); 0 on success */
static int a_copy_file(const char *from, const char *to)
{
	FILE *in = fopen(from, "rb"), *out;
	char buf[4096];
	size_t n;
	int ok = 1;
	if (!in) return -1;
	if (!(out = fopen(to, "wb"))) { fclose(in); return -1; }
	while ((n = fread(buf, 1, sizeof buf, in)) > 0) if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
	fclose(in);
	if (fclose(out) != 0) ok = 0;
	if (!ok) unlink(to);
	return ok ? 0 : -1;
}

/* RESIDENT: a command kept in SYS:C is copied to RAM:RESIDENT, where every
 * ASH finds it first, so it loads from memory (on TOS a program can't be
 * shared in memory as an Amiga PURE one is: it is fixed up for where it
 * is loaded, and it writes to its own data).  Other programs are
 * remembered by name, for this shell. */
static int c_resident(rargs *r, const char *al)
{
	const char *n = ra_str(r, "NAME"), *f = ra_str(r, "FILE");
	const acmd *c;
	char dir[400];
	int i;
	(void)al;
	if (!n) {
		printf("NAME                      USECOUNT\n");
		if (a_res_dir(dir, sizeof dir)) {
			strlist l;
			DIR *d = opendir(dir);
			struct dirent *e;
			linit(&l);
			while (d && (e = readdir(d)) != 0) if (e->d_name[0] != '.') ladd(&l, xstrdup(e->d_name));
			if (d) closedir(d);
			{
				qsort(l.v, l.n, sizeof(char *), lcmp);
				for (i = 0; i < l.n; i++) {
					char nm[40], *dot;
					snprintf(nm, sizeof nm, "%s", l.v[i]);
					if ((dot = strrchr(nm, '.')) != 0) *dot = 0;
					printf("%-25s %s\n", nm, "RAM:RESIDENT");
				}
			}
			lfree(&l);
		}
		for (i = 0; i < a_nres; i++) printf("%-25s %s\n", a_res[i].name, "1");
		a_list_cmds();
		return 0;
	}
	c = a_find_cmd(a_file_part(n));
	if (c && c->internal == 2 && !f && a_res_dir(dir, sizeof dir)) {
		char fn[16], *from, *to;
		a_ccmd_name(c, fn);
		to = a_strcat3(dir, "/", fn);
		if (ra_sw(r, "REMOVE")) {
			int ok = unlink(to) == 0;
			free(to);
			if (!ok) { fprintf(stderr, "RESIDENT: %s is not resident\n", c->name); return A_WARN; }
			return 0;
		}
		if (a_exists(to) && !ra_sw(r, "REPLACE")) { free(to); return 0; }   /* already there */
		from = a_strcat3(a_base, "C/", fn);
		if (!a_is_dir(dir)) mkdir(dir, 0755);
		if (a_copy_file(from, to) < 0) {
			a_fault_errno("RESIDENT");
			free(from); free(to);
			return A_ERROR;
		}
		free(from); free(to);
		return 0;
	}
	if (ra_sw(r, "REMOVE")) {
		if (a_tab_del(a_res, &a_nres, n) < 0) { fprintf(stderr, "RESIDENT: can't find %s\n", n); return A_WARN; }
		return 0;
	}
	if (c && c->internal != 2) return 0;      /* a built-in command: always "resident" */
	{
		char *h = a_path_or_fault(f ? f : n, "RESIDENT"), *p;
		if (!h) return A_ERROR;
		p = find_program(h);
		free(h);
		if (!p) { fprintf(stderr, "RESIDENT: can't find %s\n", f ? f : n); return A_ERROR; }
		a_tab_set(a_res, &a_nres, 32, f ? n : a_file_part(n), p);
		free(p);
	}
	return 0;
}

static int c_run(rargs *r, const char *al)
{
	const char *cmd = ra_str(r, "COMMAND");
	(void)al;
	if (!cmd || !*cmd) return 0;
	return a_execute_line(cmd, 1);
}

static int c_stack(rargs *r, const char *al)
{
	(void)al;
	if (ra_sw(r, "SIZE")) {
		long s = ra_num(r, "SIZE", a_stack);
		if (s < 1600) { fprintf(stderr, "STACK: stack size too small\n"); return A_ERROR; }
		a_stack = s;
	} else printf("Current stack size is %ld bytes\n", a_stack);
	return 0;
}

static int c_why(rargs *r, const char *al)
{
	(void)r; (void)al;
	if (!a_rc && !a_result2) printf("The last command did not set a return code\n");
	else if (!a_result2) printf("The last command failed with return code %d\n", a_rc);
	else printf("Last command failed because %s\n", a_fault_text(a_result2));
	return 0;
}

static int c_history(rargs *r, const char *al)
{
	int i, n = (int)ra_num(r, "NUM", hist_n);
	(void)al;
	if (ra_sw(r, "CLEAR")) {
		for (i = 0; i < hist_n; i++) free(history[i]);
		hist_n = 0;
		save_history_file();
		return 0;
	}
	for (i = hist_n - n < 0 ? 0 : hist_n - n; i < hist_n; i++) printf("%4d  %s\n", i + 1, history[i]);
	return 0;
}

/* JOBS / FG / BG / KILL: msh's job control under MeagREDOS names */
static int a_argv_call(int (*f)(int, char **), const char *cmd, const char *al)
{
	a_tok *t;
	int n = a_tokenize(al, &t), i, rc;
	char **v = xmalloc((n + 2) * sizeof(char *));
	v[0] = (char *)cmd;
	for (i = 0; i < n; i++) v[i + 1] = t[i].text;
	v[n + 1] = 0;
	rc = f(n + 1, v);
	free(v);
	a_free_toks(t, n);
	return rc ? A_WARN : 0;
}
static int c_jobs(rargs *r, const char *al) { (void)r; return a_argv_call(b_jobs, "jobs", al); }
static int c_fg(rargs *r, const char *al) { (void)r; return a_argv_call(b_fg, "fg", al); }
static int c_bg(rargs *r, const char *al) { (void)r; return a_argv_call(b_bg, "bg", al); }

static int c_help(rargs *r, const char *al)
{
	(void)r; (void)al;
	printf("MeagREDOS commands (built in).  Type a command followed by ? to see its\n"
	       "template, e.g. \"List ?\".  MAN ASH explains the shell.\n\n");
	a_list_cmds();
	printf("\nOther programs on the PATH run as well.  The Unix commands are in UNIX:\n"
	       "(UNIX:ls, UNIX:grep, UNIX:top ...); \"Path UNIX: ADD\" puts them on the path.\n");
	return 0;
}

static int c_which(rargs *r, const char *al)
{
	const char *n = ra_str(r, "FILE");
	const acmd *c = a_find_cmd(n);
	char *p, disp[400];
	int any = 0, all = ra_sw(r, "ALL");
	(void)al;
	if (c && c->internal == 2) {
		p = a_ccmd_path(c);
		a_display(p, disp, sizeof disp);
		free(p);
		printf("%s\n", disp);
		any = 1;
		if (!all) return 0;
	} else if (c && !ra_sw(r, "NORES")) {
		printf("%s %s\n", c->internal ? "INTERNAL" : "RES", c->name);
		any = 1;
		if (!all) return 0;
	}
	if (ra_sw(r, "RES")) return any ? 0 : A_WARN;
	if ((p = a_find_program(n)) != 0) {
		a_display(p, disp, sizeof disp);
		printf("%s\n", disp);
		free(p);
		any = 1;
	} else if ((p = a_find_script(n)) != 0) {
		a_display(p, disp, sizeof disp);
		printf("%s\n", disp);
		free(p);
		any = 1;
	}
	if (!any) { a_result2 = 205; return A_WARN; }
	return 0;
}

/* ---------------------------------------------------------------- */
/* prompt, title, start-up                                           */
/* ---------------------------------------------------------------- */
static const char *meagre_prompt(void)
{
	static char buf[512];
	const char *p;
	str o;
	sinit(&o);
	for (p = a_prompt_fmt; *p; p++) {
		if (*p != '%' || !p[1]) { sadd(&o, *p); continue; }
		p++;
		switch (toupper((unsigned char)*p)) {
		case 'N': { char n[12]; sprintf(n, "%d", a_cli_num); sadds(&o, n); break; }
		case 'S': { char d[400]; a_cwd_display(d, sizeof d); sadds(&o, d); break; }
		case 'R': { char n[12]; sprintf(n, "%d", a_rc); sadds(&o, n); break; }
		case '%': sadd(&o, '%'); break;
		default: sadd(&o, '%'); sadd(&o, *p);
		}
	}
	snprintf(buf, sizeof buf, "%s", o.s);
	free(o.s);
	return buf;
}

static void meagre_title(void)
{
	char d[400], t[80];
	a_cwd_display(d, sizeof d);
	/* MShell puts "ASH n:" in front of it */
	snprintf(t, sizeof t, "%.40s", d);
	set_title(t);
}

/* Tab completion of "RAM:", "SYS:C/", "work/" ...: the host folder */
static int meagre_complete_dir(const char *dir, char *host, int max, char *sep)
{
	char *h = a_path(dir);
	if (!h) return 0;
	snprintf(host, max, "%s", h);
	free(h);
	*sep = '/';
	return 1;
}

static void meagre_complete_cmds(const char *base, strlist *out);
static void a_unix_path_init(void);

static void meagre_init(const char *argv0)
{
	const char *b = argv0, *p, *id = getenv("MSTERM_ID");
	char *dir;
	/* SYS: = the folder holding MSH.TTP */
	if (self_path) argv0 = self_path;
	for (b = p = argv0; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
	if (b != argv0) snprintf(a_base, sizeof a_base, "%.*s", (int)(b - argv0), argv0);
	else if (getcwd(a_base, sizeof a_base - 1)) strcat(a_base, "/");
	for (dir = a_base; *dir; dir++) if (*dir == '\\') *dir = '/';
	if (getenv("AMSH_SYS")) snprintf(a_base, sizeof a_base, "%s/", getenv("AMSH_SYS"));
	else {
		/* SYS: for the commands in SYS:C */
		char sys[400];
		snprintf(sys, sizeof sys, "%s", a_base);
		if (sys[0] && sys[strlen(sys) - 1] == '/') sys[strlen(sys) - 1] = 0;
		setenv("AMSH_SYS", sys, 1);
	}
	if (id && atoi(id) > 0) a_cli_num = atoi(id);
	a_unix_path_init();                  /* the Unix commands only as UNIX:ls ... */
	a_orig_path = xstrdup(getenv("PATH") ? getenv("PATH") : "");
	a_load_env();
#ifdef __MINT__
	/* RAM: as on the Amiga: MSHELL's RAM disk.  If there isn't one yet,
	 * RAMFS.PRG (next to ASH) adds it to MiNT as U:\RAM and stays; on a
	 * kernel that can't do that at run time it ends quietly, and RAMFS.XFS
	 * in MiNT's boot folder does it instead.  ASH_RAMFS=0: don't. */
	{
		const char *rf = getenv("ASH_RAMFS");
		if (!is_magic() && !(rf && *rf == '0') && (a_ramdir(), !a_ram_disk)) {
			char prog[500], *av[2];
			struct stat st;
			snprintf(prog, sizeof prog, "%sRAMFS.PRG", a_base);
			if (stat(prog, &st) == 0) {
				av[0] = prog;
				av[1] = 0;
				tp_run_wait(prog, av);
				a_ram[0] = 0;                /* look again */
			}
		}
	}
#endif
}

/* the start-up script SYS:S/Shell-Startup (8.3: SHELL-ST) */
static void meagre_startup(void)
{
	char fn[500];
	struct stat st;
	snprintf(fn, sizeof fn, "%sS/Shell-Startup", a_base);
	if (stat(fn, &st) < 0) snprintf(fn, sizeof fn, "%sS/SHELL-ST", a_base);
	if (stat(fn, &st) == 0) {
		char disp[500];
		a_display(fn, disp, sizeof disp);
		a_execute_file(disp, "");
	}
}
