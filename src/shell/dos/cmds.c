/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * dos/cmds.c - the commands of DOS, the DOS-style shell (COMMAND.COM's
 * own and the common DOS utilities, built in), the batch file commands,
 * and what msh calls (prompt, title, completion, start-up).
 *
 * Included by msh.c after dos/core.c.
 */

#define D_VERSION VERSION


/* ---------------------------------------------------------------- */
/* folders                                                             */
/* ---------------------------------------------------------------- */
static int d_chdir(const char *path)
{
#ifdef __MINT__
	char p[400];
	int i, cur = d_cur_drive(), drv = cur;
	snprintf(p, sizeof p, "%s", path);
	for (i = 0; p[i]; i++) if (p[i] == '/') p[i] = '\\';
	if (isalpha((unsigned char)p[0]) && p[1] == ':') {
		drv = toupper((unsigned char)p[0]) - 'A';
		if (!d_drive_ok(drv)) return -1;
		if (!p[2]) return 0;                        /* "CD D:": nothing to change */
		Dsetdrv(drv);
		i = Dsetpath(p + 2) == 0;
		Dsetdrv(cur);                               /* DOS keeps the current drive */
		return i ? 0 : -1;
	}
	return Dsetpath(p) == 0 ? 0 : -1;
#else
	/* (host builds: names in any case, as on the Atari) */
	char h[400];
	d_host(path, h, sizeof h);
	if (chdir(h) == 0) return 0;
	if (!strchr(h, '/')) {
		DIR *dp = opendir(".");
		struct dirent *e;
		int rc = -1;
		while (dp && (e = readdir(dp)) != 0)
			if (!strcasecmp(e->d_name, h)) { rc = chdir(e->d_name); break; }
		if (dp) closedir(dp);
		return rc;
	}
	return -1;
#endif
}

static int cm_cd(char *t)
{
	strlist w;
	char cur[400];
	linit(&w);
	d_args(t, &w, 0);
	if (!w.n) { d_cwd(cur, sizeof cur); printf("%s\n", cur); lfree(&w); return 0; }
	if (isalpha((unsigned char)w.v[0][0]) && w.v[0][1] == ':' && !w.v[0][2]) {
#ifdef __MINT__
		/* "CD D:": D's current folder */
		char p[300];
		int d = toupper((unsigned char)w.v[0][0]) - 'A';
		if (!d_drive_ok(d)) printf("Invalid drive specification\n");
		else if (Dgetpath(p, d + 1) == 0) printf("%c:%s%s\n", 'A' + d, p[0] == '\\' ? "" : "\\", p);
#endif
		lfree(&w);
		return 0;
	}
	if (d_chdir(w.v[0]) < 0) { printf("Invalid directory\n"); lfree(&w); d_errorlevel = 1; return 1; }
	set_cwd_vars(0);
	lfree(&w);
	return 0;
}

static int cm_md(char *t)
{
	strlist w;
	int i, rc = 0;
	linit(&w);
	d_args(t, &w, 0);
	if (!w.n) { printf("Required parameter missing\n"); lfree(&w); return 1; }
	for (i = 0; i < w.n; i++) {
		char h[400];
		d_host(w.v[i], h, sizeof h);
		if (mkdir(h, 0777) < 0) { printf("Unable to create directory\n"); rc = 1; }
	}
	lfree(&w);
	return rc;
}


static int cm_rd(char *t)
{
	strlist w, sw;
	int i, rc = 0, sub, quiet;
	linit(&w); linit(&sw);
	d_args(t, &w, &sw);
	sub = d_sw(&sw, 'S', 0, 0);
	quiet = d_sw(&sw, 'Q', 0, 0);
	if (!w.n) { printf("Required parameter missing\n"); rc = 1; }
	for (i = 0; i < w.n; i++) {
		char h[400];
		if (sub) {
			if (!quiet) {
				char q[440];
				snprintf(q, sizeof q, "%s, Are you sure (Y/N)?", w.v[i]);
				if (!d_yes(q)) continue;
			}
			if (d_rmtree(w.v[i], 0)) { printf("Unable to remove %s\n", w.v[i]); rc = 1; }
			continue;
		}
		d_host(w.v[i], h, sizeof h);
		if (rmdir(h) < 0) { printf("Invalid path, not directory,\nor directory not empty\n"); rc = 1; }
	}
	lfree(&w); lfree(&sw);
	return rc;
}




















/* ---------------------------------------------------------------- */
/* the environment and the console                                      */
/* ---------------------------------------------------------------- */
static int cm_cls(char *t)
{
	(void)t;
	fflush(stdout);
	put("\033E");
	if (getenv("MSTERM")) put("\033]777;clearsb\007");
	return 0;
}

static int cm_echo(char *t)
{
	char w[8];
	int i = 0;
	const char *p = t;
	if (*p == '.' || *p == ':' || *p == '(' || *p == '/') { printf("%s\n", p + 1); return 0; }   /* ECHO. */
	while (*p == ' ' || *p == '\t') p++;
	while (p[i] && i < 7 && p[i] != ' ') { w[i] = (char)toupper((unsigned char)p[i]); i++; }
	w[i] = 0;
	if (!*p) { printf("ECHO is %s\n", d_echo ? "on" : "off"); return 0; }
	if (!strcmp(w, "ON") && !p[2]) { d_echo = 1; return 0; }
	if (!strcmp(w, "OFF") && !p[3]) { d_echo = 0; return 0; }
	printf("%s\n", p);
	return 0;
}

static int cm_set(char *t)
{
	char *eq;
	while (*t == ' ' || *t == '\t') t++;
	if (!*t) {
		extern char **environ;
		char **e;
		for (e = environ; *e; e++) printf("%s\n", *e);
		return 0;
	}
	eq = strchr(t, '=');
	if (!eq) {
		/* SET X: the variables starting X (later DOS) */
		extern char **environ;
		char **e;
		int any = 0;
		for (e = environ; *e; e++) if (!strncasecmp(*e, t, strlen(t))) { printf("%s\n", *e); any = 1; }
		if (!any) printf("Environment variable %s not defined\n", t);
		return any ? 0 : 1;
	}
	*eq = 0;
	{
		char name[80];
		snprintf(name, sizeof name, "%s", t);
		{
			int n = (int)strlen(name);
			while (n > 0 && name[n - 1] == ' ') name[--n] = 0;
		}
		d_upper(name);
		if (!eq[1]) unsetenv(name);
		else setenv(name, eq + 1, 1);
	}
	return 0;
}

static int cm_path(char *t)
{
	while (*t == ' ' || *t == '\t' || *t == '=') t++;
	if (!*t) {
		const char *p = getenv("PATH");
		if (p && *p) printf("PATH=%s\n", p);
		else printf("No Path\n");
		return 0;
	}
	if (!strcmp(t, ";")) { unsetenv("PATH"); return 0; }
	setenv("PATH", t, 1);
	return 0;
}

static int cm_prompt(char *t)
{
	while (*t == ' ' || *t == '\t' || *t == '=') t++;
	if (!*t) setenv("PROMPT", "$P$G", 1);
	else setenv("PROMPT", t, 1);
	return 0;
}

static int cm_ver(char *t)
{
	(void)t;
	printf("\nMShell DOS Version %s (a DOS-style shell for %s)\n\n", D_VERSION, is_magic() ? "MagiC" : "MiNT");
	return 0;
}


static int cm_date(char *t)
{
	static const char *wd[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
	time_t now = time(0);
	struct tm *tm = localtime(&now);
	char a[40];
	int m, d, y;
	while (*t == ' ') t++;
	if (!*t) {
		printf("Current date is %s %02d-%02d-%04d\n", wd[tm->tm_wday], tm->tm_mon + 1, tm->tm_mday, tm->tm_year + 1900);
		printf("Enter new date (mm-dd-yy): ");
		if (d_read_tty(a, sizeof a) <= 0) return 0;
		t = a;
	}
	if (sscanf(t, "%d%*[-/.]%d%*[-/.]%d", &m, &d, &y) != 3 || m < 1 || m > 12 || d < 1 || d > 31) {
		printf("Invalid date\n");
		return 1;
	}
	if (y < 80) y += 2000; else if (y < 100) y += 1900;
#ifdef __MINT__
	if (Tsetdate((unsigned)(((y - 1980) << 9) | (m << 5) | d)) < 0) { printf("Invalid date\n"); return 1; }
#else
	printf("(the date is the host's here)\n");
#endif
	return 0;
}

static int cm_time(char *t)
{
	time_t now = time(0);
	struct tm *tm = localtime(&now);
	char a[40];
	int h, mi, s = 0;
	while (*t == ' ') t++;
	if (!*t) {
		printf("Current time is %2d:%02d:%02d.00%c\n", tm->tm_hour % 12 == 0 ? 12 : tm->tm_hour % 12,
		       tm->tm_min, tm->tm_sec, tm->tm_hour < 12 ? 'a' : 'p');
		printf("Enter new time: ");
		if (d_read_tty(a, sizeof a) <= 0) return 0;
		t = a;
	}
	if (sscanf(t, "%d:%d:%d", &h, &mi, &s) < 2 || h > 23 || mi > 59 || s > 59) { printf("Invalid time\n"); return 1; }
	if (strchr(t, 'p') || strchr(t, 'P')) { if (h < 12) h += 12; }
#ifdef __MINT__
	if (Tsettime((unsigned)((h << 11) | (mi << 5) | (s / 2))) < 0) { printf("Invalid time\n"); return 1; }
#else
	printf("(the time is the host's here)\n");
#endif
	return 0;
}

#ifdef __MINT__
#endif


static int cm_pause(char *t)
{
	(void)t;
	return d_pause() < 0 ? 1 : 0;
}

/* CHOICE [/C:keys] [/N] [text]: ERRORLEVEL is the key's place */
static int cm_choice(char *t)
{
	strlist w, sw;
	char keys[40] = "YN", text[300] = "";
	int i, k;
	linit(&w); linit(&sw);
	{
		/* the text is everything that isn't a switch, as it is */
		const char *p = t;
		str o;
		sinit(&o);
		while (*p) {
			if (*p == '/' ) { while (*p && *p != ' ') p++; continue; }
			sadd(&o, *p++);
		}
		{
			char *s = o.s;
			while (*s == ' ') s++;
			snprintf(text, sizeof text, "%s", s);
			if (text[0] == '"') { memmove(text, text + 1, strlen(text)); if (strrchr(text, '"')) *strrchr(text, '"') = 0; }
		}
		free(o.s);
	}
	d_args(t, 0, &sw);
	if (d_sw(&sw, 'C', keys, sizeof keys)) { d_upper(keys); if (!keys[0]) strcpy(keys, "YN"); }
	for (;;) {
		printf("%s", text);
		if (!d_sw(&sw, 'N', 0, 0)) {
			printf("%s[", text[0] ? " " : "");
			for (i = 0; keys[i]; i++) printf("%s%c", i ? "," : "", keys[i]);
			printf("]?");
		}
		k = d_key();
		if (k < 0 || got_int) { d_errorlevel = 0; break; }
		for (i = 0; keys[i] && keys[i] != k; i++) ;
		if (keys[i]) { d_errorlevel = i + 1; break; }
		putchar('\a');
	}
	lfree(&w); lfree(&sw);
	return d_errorlevel;
}

static int cm_edit(char *t)
{
	char *prog = d_unix_prog("vi");
	int rc;
	if (!prog) { printf("EDIT: vi isn't there (it lives in MSHELL's BIN folder)\n"); return 1; }
	rc = d_run_prog(prog, t);
	free(prog);
	return rc;
}

static int cm_tutorial(char *t)
{
	char *prog = d_unix_prog("tutorial");
	str a;
	int rc;
	if (!prog) { printf("TUTORIAL: tutorial isn't there (it lives in MSHELL's BIN folder)\n"); return 1; }
	sinit(&a);
	sadds(&a, "dos ");
	sadds(&a, t);
	rc = d_run_prog(prog, a.s);
	free(a.s);
	free(prog);
	return rc;
}

/* RX script [arguments]: a STREX script; ERRORLEVEL is its return code */
static int cm_rx(char *t)
{
	char *prog = find_rx();
	int rc;
	while (*t == ' ') t++;
	if (!*t) { printf("Required parameter missing\n"); return 1; }
	if (!prog) { printf("RX: STREX's RX isn't on the PATH\n"); return 1; }
	rc = d_run_prog(prog, t);
	free(prog);
	return rc;
}

/* SELFTEST [/ALL] [/P]: MSHELL's selftest with DOS's own tests */
static int cm_selftest(char *t)
{
	char *prog = d_unix_prog("selftest");
	strlist sw;
	int rc;
	if (!prog) { printf("SELFTEST: selftest isn't there (it lives in MSHELL's BIN folder)\n"); return 1; }
	linit(&sw);
	d_args(t, 0, &sw);
	if (d_sw(&sw, 'P', 0, 0)) rc = d_run_prog(prog, "-p");
	else if (d_sw(&sw, 'A', 0, 0) || strstr(t, "ALL") || strstr(t, "all")) rc = d_run_prog(prog, "");
	else rc = d_run_prog(prog, "dos");
	lfree(&sw);
	free(prog);
	return rc;
}

/* ---------------------------------------------------------------- */
/* batch file commands                                                 */
/* ---------------------------------------------------------------- */
static int cm_rem(char *t) { (void)t; return 0; }

static int cm_goto(char *t)
{
	strlist w;
	int rc;
	linit(&w);
	d_args(t, &w, 0);
	rc = w.n ? d_goto(w.v[0]) : 0;
	lfree(&w);
	return rc;
}

static int cm_shift(char *t)
{
	(void)t;
	if (d_bat && d_bat->shift < d_bat->argc) d_bat->shift++;
	return 0;
}

static int cm_call(char *t)
{
	char word[300];
	const char *p = t;
	int n = 0, is_bat, is_dos;
	char *found;
	while (*p == ' ') p++;
	while (*p && *p != ' ' && n < 299) word[n++] = *p++;
	word[n] = 0;
	found = d_find_cmd(word, &is_bat, &is_dos);
	if (found && is_bat) {
		strlist w;
		int rc;
		linit(&w);
		ladd(&w, xstrdup(word));
		d_args(p, &w, 0);
		rc = d_run_batch(found, w.n, w.v);
		lfree(&w);
		free(found);
		return rc;
	}
	free(found);
	return d_exec_line(t);
}

static int cm_exit(char *t)
{
	(void)t;
	if (d_bat) { d_bat->stop = 1; }
	d_quit = 1;
	return 0;
}

/* IF [NOT] ERRORLEVEL n | EXIST file | a==b  command */
static int cm_if(char *t)
{
	char *p = t, w[300];
	int neg = 0, cond = 0, n;
	while (*p == ' ') p++;
	if (!strncasecmp(p, "NOT ", 4)) { neg = 1; p += 4; while (*p == ' ') p++; }
	if (!strncasecmp(p, "ERRORLEVEL ", 11)) {
		p += 11;
		cond = d_errorlevel >= atoi(p);
		while (*p == ' ') p++;
		while (*p && *p != ' ') p++;
	} else if (!strncasecmp(p, "EXIST ", 6)) {
		char dir[400], pat[128];
		d_list l;
		p += 6;
		while (*p == ' ') p++;
		for (n = 0; *p && *p != ' ' && n < 299; ) w[n++] = *p++;
		w[n] = 0;
		d_split(w, dir, sizeof dir, pat, sizeof pat);
		if (!dir[0]) strcpy(dir, ".");
		memset(&l, 0, sizeof l);
		cond = d_isdir(w) || d_scan(dir, pat, &l, 0) > 0;
		d_list_free(&l);
	} else {
		/* a==b (either may be "quoted") */
		char a[300], b[300];
		char *eq = strstr(p, "==");
		if (!eq) { printf("Syntax error\n"); return 1; }
		snprintf(a, sizeof a, "%.*s", (int)(eq - p), p);
		{ int k = (int)strlen(a); while (k > 0 && a[k - 1] == ' ') a[--k] = 0; }
		p = eq + 2;
		while (*p == ' ') p++;
		if (*p == '"') {
			char *q = strchr(p + 1, '"');
			n = q ? (int)(q - p + 1) : (int)strlen(p);
		} else for (n = 0; p[n] && p[n] != ' '; n++) ;
		snprintf(b, sizeof b, "%.*s", n, p);
		p += n;
		cond = !strcmp(a, b);
	}
	while (*p == ' ') p++;
	if (cond != neg && *p) return d_exec_simple(p);
	return 0;
}

/* FOR %v IN (set) DO command */
static int cm_for(char *t)
{
	char var[8], set[600], *p = t, *open, *close, *cmd;
	strlist items;
	int i, j;
	while (*p == ' ') p++;
	if (*p != '%' || !p[1]) { printf("Syntax error\n"); return 1; }
	var[0] = '%';
	var[1] = p[1];
	var[2] = 0;
	open = strchr(p, '(');
	close = open ? strchr(open, ')') : 0;
	cmd = close ? close + 1 : 0;
	if (!cmd) { printf("Syntax error\n"); return 1; }
	while (*cmd == ' ') cmd++;
	if (strncasecmp(cmd, "DO ", 3)) { printf("Syntax error\n"); return 1; }
	cmd += 3;
	snprintf(set, sizeof set, "%.*s", (int)(close - open - 1), open + 1);
	linit(&items);
	{
		strlist w;
		linit(&w);
		d_args(set, &w, 0);
		for (i = 0; i < w.n; i++) {
			if (d_wild(w.v[i])) {
				char dir[400], pat[128];
				d_list l;
				d_split(w.v[i], dir, sizeof dir, pat, sizeof pat);
				memset(&l, 0, sizeof l);
				d_scan(dir[0] ? dir : ".", pat, &l, 0);
				for (j = 0; j < l.n; j++) {
					char full[400];
					if (l.v[j].attr & DA_DIR) continue;
					d_join(dir, l.v[j].name, full, sizeof full);
					ladd(&items, xstrdup(dir[0] ? full : l.v[j].name));
				}
				d_list_free(&l);
			} else ladd(&items, xstrdup(w.v[i]));
		}
		lfree(&w);
	}
	for (i = 0; i < items.n && !got_int && !d_quit; i++) {
		str o;
		const char *c;
		sinit(&o);
		for (c = cmd; *c; c++) {
			if (c[0] == var[0] && toupper((unsigned char)c[1]) == toupper((unsigned char)var[1])) { sadds(&o, items.v[i]); c++; }
			else sadd(&o, *c);
		}
		d_exec_line(o.s);
		free(o.s);
	}
	lfree(&items);
	return 0;
}

/* ---------------------------------------------------------------- */
/* the command table                                                   */
/* ---------------------------------------------------------------- */
typedef struct {
	const char *name;
	int (*fn)(char *args);        /* 0: the program MSHELL\DOS\<name>.TTP */
} d_cmd;


#define DCMDI(n, f, u, h) { n, f },
#define DCMDX(n, f, u, h) { n, 0 },
static const d_cmd d_cmds[] = {
#include "cmdtab.h"
	{ 0, 0 }
};


/* ---------------------------------------------------------------- */
/* one command                                                         */
/* ---------------------------------------------------------------- */
/* a command kept as a program in MSHELL\DOS: the arguments go to it in
 * DOS_ARGS, as typed */
static int d_run_ext(const char *name, const char *args)
{
	char prog[500];
	str o;
	int rc, k, n;
	if (!strcmp(name, "ERASE")) name = "DEL";            /* the same programs */
	else if (!strcmp(name, "RENAME")) name = "REN";
	n = snprintf(prog, sizeof prog, "%sDOS/", d_base);
	for (k = 0; name[k] && k < 8 && n < (int)sizeof prog - 6; k++) prog[n++] = name[k];
	strcpy(prog + n, ".TTP");
	sinit(&o);
	sadds(&o, "DOS_ARGS=");
	d_shq(&o, args);
	sadd(&o, ' ');
	d_shq(&o, prog);
	fflush(stdout);
	rc = run_line(o.s);
	free(o.s);
	if (rc == 127 || rc == 126) { printf("Can't run %s (is MSHELL\\DOS there?)\n", prog); rc = 1; }
	return rc;
}

static int d_exec_simple(char *s)
{
	char word[300], uw[300];
	int n = 0, i;
	while (*s == ' ' || *s == '\t' || *s == '@') s++;
	if (!*s) return 0;
	/* the command word: "CD.." and "DIR/W" have no blank, as DOS allows */
	while (s[n] && s[n] != ' ' && s[n] != '\t' && n < 299) {
		if (n && (s[n] == '/' || ((s[n] == '.' || s[n] == '\\') && isalpha((unsigned char)s[0])))) {
			/* a built-in followed straight by its argument */
			char t[300];
			int k;
			for (k = 0; k < n; k++) t[k] = (char)toupper((unsigned char)s[k]);
			t[k] = 0;
			for (k = 0; d_cmds[k].name; k++) if (!strcmp(d_cmds[k].name, t)) break;
			if (d_cmds[k].name) break;
		}
		word[n] = s[n];
		n++;
	}
	word[n] = 0;
	s += n;
	if (*s == ' ' || *s == '\t') s++;
	snprintf(uw, sizeof uw, "%s", word);
	d_upper(uw);
	/* "D:": change drive */
	if (isalpha((unsigned char)uw[0]) && uw[1] == ':' && !uw[2]) {
		int d = uw[0] - 'A';
		if (!d_drive_ok(d)) { printf("Invalid drive specification\n"); return 1; }
#ifdef __MINT__
		Dsetdrv(d);
#endif
		set_cwd_vars(0);
		return 0;
	}
	for (i = 0; d_cmds[i].name; i++)
		if (!strcmp(d_cmds[i].name, uw)) {
			int rc;
			if (d_cmds[i].fn) rc = d_cmds[i].fn(s);
			else {
				rc = d_run_ext(d_cmds[i].name, s);
				if (rc && !strcmp(uw, "DIR")) d_errorlevel = rc;   /* "File not found" */
			}
			fflush(stdout);
			/* COMMAND.COM's own commands leave ERRORLEVEL alone; the DOS
			 * utilities (separate programs on DOS) set it, as there */
			if (strstr(" ATTRIB DELTREE FIND MEM MORE MOVE SORT TREE XCOPY EDIT ", uw) &&
			    uw[0] && strstr(" ATTRIB DELTREE FIND MEM MORE MOVE SORT TREE XCOPY EDIT ", uw)[-1] == ' ')
				d_errorlevel = rc;
			return rc;
		}
	{
		int is_bat, is_dos;
		char *found = d_find_cmd(word, &is_bat, &is_dos);
		if (!found) {
			printf("Bad command or file name\n");
			d_errorlevel = 1;
			return 1;
		}
		if (is_dos) {
			printf("%s is a PC (DOS) program: it can't run on the Atari\n", word);
			free(found);
			d_errorlevel = 1;
			return 1;
		}
		if (is_bat) {
			/* a batch file started from a batch file takes its place */
			strlist w;
			int rc, inside = d_bat != 0;
			linit(&w);
			ladd(&w, xstrdup(word));
			d_args(s, &w, 0);
			rc = d_run_batch(found, w.n, w.v);
			lfree(&w);
			free(found);
			if (inside && d_bat) d_bat->stop = 1;
			return rc;
		}
		d_run_prog(found, s);
		free(found);
		return d_errorlevel;
	}
}

/* ---------------------------------------------------------------- */
/* what msh calls                                                     */
/* ---------------------------------------------------------------- */
static const char *meagre_prompt(void)
{
	static char pr[400];
	const char *p = getenv("PROMPT");
	int n = 0;
	if (!p || !*p) p = "$P$G";
	for (; *p && n < (int)sizeof pr - 80; p++) {
		if (*p != '$' || !p[1]) { pr[n++] = *p; continue; }
		p++;
		switch (toupper((unsigned char)*p)) {
		case 'P': { char c[300]; d_cwd(c, sizeof c); n += snprintf(pr + n, sizeof pr - n, "%.200s", c); break; }
		case 'N': pr[n++] = (char)('A' + d_cur_drive()); break;
		case 'G': pr[n++] = '>'; break;
		case 'L': pr[n++] = '<'; break;
		case 'B': pr[n++] = '|'; break;
		case 'Q': pr[n++] = '='; break;
		case '$': pr[n++] = '$'; break;
		case '_': pr[n++] = '\r'; pr[n++] = '\n'; break;
		case 'E': pr[n++] = 27; break;
		case 'H': pr[n++] = '\b'; break;
		case 'V': n += snprintf(pr + n, sizeof pr - n, "MShell DOS %s", D_VERSION); break;
		case 'D': {
			static const char *wd[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
			time_t now = time(0);
			struct tm *tm = localtime(&now);
			n += snprintf(pr + n, sizeof pr - n, "%s %02d-%02d-%04d", wd[tm->tm_wday], tm->tm_mon + 1, tm->tm_mday, tm->tm_year + 1900);
			break;
		}
		case 'T': {
			time_t now = time(0);
			struct tm *tm = localtime(&now);
			n += snprintf(pr + n, sizeof pr - n, "%2d:%02d:%02d.00", tm->tm_hour, tm->tm_min, tm->tm_sec);
			break;
		}
		}
	}
	pr[n] = 0;
	return pr;
}

static void meagre_title(void)
{
	char c[300], t[48];
	d_cwd(c, sizeof c);
	snprintf(t, sizeof t, "%.40s", strlen(c) > 40 ? c + strlen(c) - 40 : c);
	set_title(t);
}

static void meagre_complete_cmds(const char *base, strlist *out)
{
	int i, k;
	size_t n = strlen(base);
	for (i = 0; d_cmds[i].name; i++)
		if (!strncasecmp(d_cmds[i].name, base, n)) {
			char w[16];
			for (k = 0; d_cmds[i].name[k] && k < 15; k++)
				w[k] = (char)(n && islower((unsigned char)base[0]) ? tolower((unsigned char)d_cmds[i].name[k]) : d_cmds[i].name[k]);
			w[k] = 0;
			ladd(out, xstrdup(w));
		}
}

/* Tab completion of "C:\APPS\", "SUB\": the folder */
static int meagre_complete_dir(const char *dir, char *host, int max, char *sep)
{
	d_host(dir, host, max);
	*sep = '\\';
	return 1;
}

/* a line typed at the prompt */
static int d_main_line(const char *line)
{
	char *x = d_subst(line);
	d_exec_line(x);
	free(x);
	return 0;
}

static void dos_init(const char *argv0)
{
	const char *b, *p;
	char *q;
	if (self_path) argv0 = self_path;
	for (b = p = argv0; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
	if (b != argv0) snprintf(d_base, sizeof d_base, "%.*s", (int)(b - argv0), argv0);
	else if (getcwd(d_base, sizeof d_base - 1)) strcat(d_base, "/");
	for (q = d_base; *q; q++) if (*q == '\\') *q = '/';
	if (!getenv("PROMPT")) setenv("PROMPT", "$P$G", 1);
	d_unix_path_init();
}

/* AUTOEXEC.BAT next to DOS.TTP, when the first DOS starts */
static void dos_startup(void)
{
	char h[500];
	struct stat st;
	snprintf(h, sizeof h, "%sAUTOEXEC.BAT", d_base);
	if (stat(h, &st) == 0) {
		char *av[1];
		av[0] = (char *)"AUTOEXEC";
		d_run_batch(h, 1, av);
	}
}

/* dos -c "command" or dos file.BAT args */
static int dos_run_args(const char *cmd, int argc, char **argv)
{
	if (cmd) {
		char *x = d_subst(cmd);
		d_exec_line(x);
		free(x);
		return d_errorlevel;
	}
	d_echo = 1;
	d_run_batch(argv[0], argc, argv);
	return d_errorlevel;
}
