/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * dos/core.c - the basics of DOS, the DOS-style shell: paths, file
 * patterns, listing a folder, environment substitution, redirection and
 * pipes, and running programs and batch files.  dos/cmds.c has the
 * commands.
 *
 * The Atari already has DOS's drive letters and backslashes, so a DOS
 * path is used as it is (C:\APPS\MSHELL); only host test builds turn it
 * into a Unix one.
 *
 * Included by msh.c (with -DWITH_DOS) after the rest of the shell, so the
 * line editor, job control and program launching of msh are shared.
 */

static char d_base[400];               /* the folder of DOS.TTP, ends in '/' */
static int d_echo = 1;                 /* ECHO ON/OFF (batch files) */
static int d_errorlevel;               /* ERRORLEVEL: the last program's exit code */
static int d_depth;                    /* batch files nested */
static int d_quit;                     /* EXIT */

static int d_exec_line(const char *line);
static int d_exec_simple(char *cmd);

/* ---------------------------------------------------------------- */
/* paths                                                              */
/* ---------------------------------------------------------------- */
static void d_upper(char *s) { for (; *s; s++) *s = (char)toupper((unsigned char)*s); }

/* a DOS path as the host wants it: as it is on the Atari; on a host
 * build without the drive letter and with '/' */
static void d_host(const char *in, char *out, int max)
{
#ifdef __MINT__
	snprintf(out, max, "%s", in);
#else
	const char *p = in;
	int n = 0;
	if (isalpha((unsigned char)p[0]) && p[1] == ':') p += 2;
	for (; *p && n < max - 1; p++) out[n++] = *p == '\\' ? '/' : *p;
	out[n] = 0;
	if (!n) strcpy(out, ".");
#endif
}

/* the current folder, DOS style: C:\APPS\MSHELL */
static void d_cwd(char *out, int max)
{
#ifdef __MINT__
	char p[300];
	int drv = (int)Dgetdrv();
	p[0] = 0;
	if (Dgetpath(p, 0) < 0) p[0] = 0;
	snprintf(out, max, "%c:%s%s", 'A' + drv, p[0] == '\\' ? "" : "\\", p);
#else
	char c[300];
	int i;
	if (!getcwd(c, sizeof c)) strcpy(c, "/");
	snprintf(out, max, "C:%s", c);
	for (i = 0; out[i]; i++) if (out[i] == '/') out[i] = '\\';
#endif
}

static int d_cur_drive(void)
{
#ifdef __MINT__
	return (int)Dgetdrv();
#else
	return 2;
#endif
}

static int d_drive_ok(int d)
{
#ifdef __MINT__
	return d >= 0 && d < 32 && (Drvmap() & (1L << d));
#else
	return d == 2;
#endif
}

static int d_isdir(const char *dospath)
{
	char h[400];
	struct stat st;
	d_host(dospath, h, sizeof h);
	return stat(h, &st) == 0 && S_ISDIR(st.st_mode);
}

static int d_exists(const char *dospath)
{
	char h[400];
	struct stat st;
	d_host(dospath, h, sizeof h);
	return stat(h, &st) == 0;
}

/* "dir\name", "C:name", "\name": joins a folder and a name */
static void d_join(const char *dir, const char *name, char *out, int max)
{
	size_t n = strlen(dir);
	if (!n || (dir[0] == '.' && !dir[1])) snprintf(out, max, "%s", name);   /* "." : the name alone */
	else if (dir[n - 1] == '\\' || dir[n - 1] == '/' || dir[n - 1] == ':') snprintf(out, max, "%s%s", dir, name);
	else snprintf(out, max, "%s\\%s", dir, name);
}

/* split "C:\X\*.TXT" into its folder ("C:\X\") and the last part */
static void d_split(const char *path, char *dir, int dmax, char *last, int lmax)
{
	const char *b = path, *p;
	for (p = path; *p; p++) if (*p == '\\' || *p == '/' || (*p == ':' && p == path + 1)) b = p + 1;
	snprintf(dir, dmax, "%.*s", (int)(b - path), path);
	snprintf(last, lmax, "%s", b);
}

/* ---------------------------------------------------------------- */
/* file patterns: * and ?, the name and extension apart                */
/* ---------------------------------------------------------------- */
static int d_glob(const char *p, const char *s)
{
	if (!*p) return !*s;
	if (*p == '*') {
		do { if (d_glob(p + 1, s)) return 1; } while (*s++);
		return 0;
	}
	if (!*s) return *p == '?' ? d_glob(p + 1, s) : 0;
	if (*p != '?' && toupper((unsigned char)*p) != toupper((unsigned char)*s)) return 0;
	return d_glob(p + 1, s + 1);
}

static int d_match(const char *pat, const char *name)
{
	char pn[128], pe[64], nn[128], ne[64];
	const char *pd, *nd;
	if (!*pat || !strcmp(pat, "*") || !strcmp(pat, "*.*")) return 1;
	pd = strrchr(pat, '.');
	nd = strrchr(name, '.');
	if (nd == name) nd = 0;                         /* ".profile": all name */
	if (!pd) return d_glob(pat, name);              /* "FOO*": the whole name */
	snprintf(pn, sizeof pn, "%.*s", (int)(pd - pat), pat);
	snprintf(pe, sizeof pe, "%s", pd + 1);
	if (nd) { snprintf(nn, sizeof nn, "%.*s", (int)(nd - name), name); snprintf(ne, sizeof ne, "%s", nd + 1); }
	else { snprintf(nn, sizeof nn, "%s", name); ne[0] = 0; }
	return d_glob(pn, nn) && d_glob(pe, ne);
}

static int d_wild(const char *s) { return strpbrk(s, "*?") != 0; }

/* ---------------------------------------------------------------- */
/* a folder's entries                                                  */
/* ---------------------------------------------------------------- */
#define DA_RDONLY 0x01
#define DA_HIDDEN 0x02
#define DA_SYSTEM 0x04
#define DA_DIR    0x10
#define DA_ARCH   0x20

typedef struct {
	char name[64];
	long size;
	int attr;
	int y, mo, d, h, mi;          /* the date and time, local */
} d_ent;

typedef struct { d_ent *v; int n, cap; } d_list;

static void d_list_add(d_list *l, const d_ent *e)
{
	if (l->n == l->cap) {
		l->cap = l->cap ? l->cap * 2 : 32;
		l->v = realloc(l->v, l->cap * sizeof *l->v);
		if (!l->v) { l->n = l->cap = 0; return; }
	}
	l->v[l->n++] = *e;
}

static void d_list_free(d_list *l) { free(l->v); l->v = 0; l->n = l->cap = 0; }

/* The entries of a folder that match pattern.  On the Atari they come
 * from Fsfirst/Fsnext, as DOS's own: one pass, with sizes, dates and
 * attributes (a stat() per file is slow on MiNT 1.08's TOS file system),
 * hidden and system files too (the caller decides).  dots: keep . and .. */
static int d_scan(const char *dir, const char *pattern, d_list *out, int dots)
{
#ifdef __MINT__
	char pat[420], dos[420];
	_DTA dta, *old;
	long r;
	d_host(dir, dos, sizeof dos);
	if (!*dos) strcpy(dos, ".\\");
	d_join(dos, "*.*", pat, sizeof pat);
	old = Fgetdta();
	Fsetdta(&dta);
	for (r = Fsfirst(pat, 0x17); r == 0; r = Fsnext()) {
		d_ent e;
		if (dta.dta_name[0] == '.' && !dots) continue;
		if (!d_match(pattern, dta.dta_name)) continue;
		memset(&e, 0, sizeof e);
		snprintf(e.name, sizeof e.name, "%s", dta.dta_name);
		e.size = dta.dta_size;
		e.attr = dta.dta_attribute;
		e.y = 1980 + ((dta.dta_date >> 9) & 127);
		e.mo = (dta.dta_date >> 5) & 15;
		e.d = dta.dta_date & 31;
		e.h = dta.dta_time >> 11;
		e.mi = (dta.dta_time >> 5) & 63;
		d_list_add(out, &e);
	}
	Fsetdta(old);
	return out->n;
#else
	char h[420], full[600];
	DIR *dp;
	struct dirent *de;
	d_host(dir, h, sizeof h);
	if (!(dp = opendir(h))) return 0;
	while ((de = readdir(dp)) != 0) {
		struct stat st;
		struct tm *tm;
		d_ent e;
		if (de->d_name[0] == '.' && !dots) continue;
		if (de->d_name[0] == '.' && de->d_name[1] && de->d_name[1] != '.') continue;   /* host dot files */
		if (!d_match(pattern, de->d_name)) continue;
		snprintf(full, sizeof full, "%s/%s", h, de->d_name);
		if (stat(full, &st) < 0) continue;
		memset(&e, 0, sizeof e);
		snprintf(e.name, sizeof e.name, "%s", de->d_name);
		e.size = S_ISDIR(st.st_mode) ? 0 : (long)st.st_size;
		e.attr = (S_ISDIR(st.st_mode) ? DA_DIR : 0) | ((st.st_mode & S_IWUSR) ? 0 : DA_RDONLY);
		tm = localtime(&st.st_mtime);
		if (tm) { e.y = tm->tm_year + 1900; e.mo = tm->tm_mon + 1; e.d = tm->tm_mday; e.h = tm->tm_hour; e.mi = tm->tm_min; }
		d_list_add(out, &e);
	}
	closedir(dp);
	return out->n;
#endif
}

/* "1,234,567" */
static void d_commas(long v, char *out)
{
	char t[24];
	int n, i, k = 0;
	sprintf(t, "%ld", v);
	n = (int)strlen(t);
	for (i = 0; i < n; i++) {
		out[k++] = t[i];
		if (t[i] != '-' && (n - i - 1) % 3 == 0 && i < n - 1) out[k++] = ',';
	}
	out[k] = 0;
}

/* free bytes on a drive (-1 if unknown) */
static long d_free_bytes(const char *dir)
{
#ifdef __MINT__
	_DISKINFO di;
	int drv = isalpha((unsigned char)dir[0]) && dir[1] == ':' ? toupper((unsigned char)dir[0]) - 'A' : d_cur_drive();
	if (Dfree(&di, drv + 1) < 0) return -1;
	return (long)((double)di.b_free * di.b_secsiz * di.b_clsiz > 2147483647.0 ? 2147483647L :
	              di.b_free * di.b_secsiz * di.b_clsiz);
#else
	struct statvfs sv;
	char h[400];
	d_host(dir[0] ? dir : ".", h, sizeof h);
	if (statvfs(h, &sv) < 0) return -1;
	{
		double b = (double)sv.f_bavail * sv.f_frsize;
		return b > 2147483647.0 ? 2147483647L : (long)b;
	}
#endif
}

/* ---------------------------------------------------------------- */
/* the terminal                                                       */
/* ---------------------------------------------------------------- */
static int d_rows(void)
{
	int n = 0;
#ifdef TIOCGWINSZ
	struct winsize ws;
	if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) n = ws.ws_row;
#endif
	return n > 2 ? n : 24;
}

static int d_read_tty(char *buf, int max)
{
	int n = 0, r = 0;
	unsigned char ch;
	fflush(stdout);
	while (n < max - 1 && (r = (int)read(0, &ch, 1)) == 1 && ch != '\n') {
		if (ch == '\r') continue;
		buf[n++] = (char)ch;
	}
	buf[n] = 0;
	if (n == 0 && r != 1) return -1;
	return n;
}

/* one key (the line, on a cooked terminal); its first character, upper case */
static int d_key(void)
{
	char a[40];
	if (d_read_tty(a, sizeof a) < 0) return -1;
	return toupper((unsigned char)a[0]);
}

static int d_yes(const char *q)
{
	int k;
	printf("%s", q);
	k = d_key();
	return k == 'Y';
}

static int d_pause(void)
{
	printf("Press any key to continue . . .");
	d_key();
	putchar('\n');
	return got_int ? -1 : 0;
}

/* ---------------------------------------------------------------- */
/* words and switches                                                  */
/* ---------------------------------------------------------------- */
/* the words of an argument string ("quotes" keep blanks); switches (/W)
 * separately, upper case, without the slash */
static void d_args(const char *s, strlist *words, strlist *sw)
{
	const char *p = s;
	while (*p) {
		str w;
		while (*p == ' ' || *p == '\t' || *p == ',' || *p == ';' || *p == '=') p++;
		if (!*p) break;
		if (*p == '/') {
			/* /W, /O:N, /A:-D; "/W/P" is two */
			str sw1;
			sinit(&sw1);
			p++;
			while (*p && *p != ' ' && *p != '\t' && *p != '/') sadd(&sw1, toupper((unsigned char)*p++));
			if (sw) ladd(sw, xstrdup(sw1.s));
			free(sw1.s);
			continue;
		}
		sinit(&w);
		while (*p && *p != ' ' && *p != '\t' && *p != '/' && !(*p == ',' || *p == ';')) {
			if (*p == '"') {
				for (p++; *p && *p != '"'; p++) sadd(&w, *p);
				if (*p) p++;
			} else sadd(&w, *p++);
		}
		if (words) ladd(words, xstrdup(w.s));
		free(w.s);
	}
}

/* is switch c given? (its value after ':' in val, if any) */
static int d_sw(strlist *sw, char c, char *val, int vmax)
{
	int i;
	for (i = 0; i < sw->n; i++)
		if (sw->v[i][0] == c) {
			if (val) snprintf(val, vmax, "%s", sw->v[i][1] == ':' ? sw->v[i] + 2 : sw->v[i] + 1);
			return 1;
		}
	return 0;
}

/* ---------------------------------------------------------------- */
/* %VAR% and batch parameters                                           */
/* ---------------------------------------------------------------- */
typedef struct d_batch {
	char path[400];
	strlist lines;
	int pc;
	char **argv;              /* %0 %1 ... */
	int argc, shift;
	int stop;                 /* GOTO :EOF, another batch file started */
} d_batch;

static d_batch *d_bat;        /* the batch file running, or 0 */

static char *d_subst(const char *in)
{
	str o;
	const char *p;
	sinit(&o);
	for (p = in; *p; p++) {
		if (*p != '%') { sadd(&o, *p); continue; }
		if (d_bat && p[1] == '%') { sadd(&o, '%'); p++; continue; }     /* %% in a batch file */
		if (d_bat && isdigit((unsigned char)p[1])) {
			int k = p[1] - '0' + d_bat->shift;
			if (k < d_bat->argc) sadds(&o, d_bat->argv[k]);
			p++;
			continue;
		}
		{
			const char *e = strchr(p + 1, '%');
			if (e && e > p + 1) {
				char name[80];
				const char *v;
				snprintf(name, sizeof name, "%.*s", (int)(e - p - 1), p + 1);
				d_upper(name);
				if (!strpbrk(name, " \t")) {
					v = getenv(name);
					if (!v) {
						/* the environment may have it in another case */
						extern char **environ;
						char **ev;
						size_t nl = strlen(name);
						for (ev = environ; *ev; ev++)
							if (!strncasecmp(*ev, name, nl) && (*ev)[nl] == '=') { v = *ev + nl + 1; break; }
					}
					if (v) sadds(&o, v);
					p = e;
					continue;
				}
			}
		}
		sadd(&o, *p);
	}
	return o.s;
}

/* ---------------------------------------------------------------- */
/* the Unix commands and programs                                      */
/* ---------------------------------------------------------------- */
static void d_norm_dir(const char *in, char *out, int max)
{
	int i, n = 0;
	char t[400];
	snprintf(t, sizeof t, "%s", in);
	for (i = 0; t[i]; i++) t[i] = t[i] == '\\' ? '/' : (char)tolower((unsigned char)t[i]);
	i = 0;
	if (!strncmp(t, "u:/", 3) && isalpha((unsigned char)t[3]) && (t[4] == '/' || !t[4])) { n = snprintf(out, max, "%c:", t[3]); i = 4; }
	else if (!strncmp(t, "/dev/", 5) && isalpha((unsigned char)t[5]) && (t[6] == '/' || !t[6])) { n = snprintf(out, max, "%c:", t[5]); i = 6; }
	snprintf(out + n, max - n, "%s", t + i);
	n = (int)strlen(out);
	while (n > 0 && out[n - 1] == '/') out[--n] = 0;
}

static int d_is_unix_dir(const char *dir)
{
	char a[400], b[400], u[420], t[600];
	struct stat st;
	snprintf(u, sizeof u, "%sBIN", d_base);
	d_norm_dir(dir, a, sizeof a);
	d_norm_dir(u, b, sizeof b);
	if (!strcmp(a, b)) return 1;
	snprintf(t, sizeof t, "%s/selftest.ttp", dir);
	if (stat(t, &st) < 0) return 0;
	snprintf(t, sizeof t, "%s/ls.ttp", dir);
	return stat(t, &st) == 0;
}

/* the Unix commands off the PATH, unless ASH_UNIX=1 (MSTerm's "Unix
 * commands in ASH, VSH, CP/M") */
static void d_unix_path_init(void)
{
	const char *p = getenv("PATH"), *u = getenv("ASH_UNIX");
	char d[300];
	str o;
	int n = 0, dropped = 0;
	if ((u && atoi(u) > 0) || !p) return;
	sinit(&o);
	while (*p && path_next(&p, d, sizeof d)) {
		if (d_is_unix_dir(d)) { dropped = 1; continue; }
		if (n++) sadd(&o, ';');
		sadds(&o, d);
	}
	if (n == 1) sadd(&o, ';');
	if (dropped) setenv("PATH", o.s, 1);
	free(o.s);
}

static char *d_unix_prog(const char *name)
{
	char u[500], *p;
	snprintf(u, sizeof u, "%sBIN/%s", d_base, name);
	if ((p = find_program(u)) != 0) return p;
	snprintf(u, sizeof u, "%s%s", d_base, name);
	if ((p = find_program(u)) != 0) return p;
	return find_program(name);
}

static void d_shq(str *o, const char *s)
{
	sadd(o, '\'');
	for (; *s; s++) {
		if (*s == '\'') sadds(o, "'\\''");
		else sadd(o, *s);
	}
	sadd(o, '\'');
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
