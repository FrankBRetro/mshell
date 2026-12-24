/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * dos/base.c - the basics of DOS, the DOS-style shell: paths, file
 * patterns, listing a folder, the switches of a command, questions,
 * environment substitution.  Also used by the DOS commands kept as
 * programs of their own (MSHELL\DOS, built from dos/ext.c).  dos/core.c
 * has redirection, pipes, and running programs and batch files;
 * dos/cmds.c the commands built into the shell, dos/files.c the others.
 *
 * The Atari already has DOS's drive letters and backslashes, so a DOS
 * path is used as it is (C:\APPS\MSHELL); only host test builds turn it
 * into a Unix one.
 *
 * Included by msh.c (with -DWITH_DOS) after the rest of the shell, so the
 * line editor, job control and program launching of msh are shared.
 */

static char d_base[400];               /* the folder of DOS.TTP, ends in '/' */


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

static __attribute__((unused)) int d_exists(const char *dospath)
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
static __attribute__((unused)) void d_commas(long v, char *out)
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
static __attribute__((unused)) long d_free_bytes(const char *dir)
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
static __attribute__((unused)) int d_rows(void)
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

/* the Unix commands off the PATH, unless ASH_UNIX=1 (MShell's "Unix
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


static void d_shq(str *o, const char *s)
{
	sadd(o, '\'');
	for (; *s; s++) {
		if (*s == '\'') sadds(o, "'\\''");
		else sadd(o, *s);
	}
	sadd(o, '\'');
}

/* remove a folder and everything in it */
static int d_rmtree(const char *dir, int verbose)
{
	d_list l;
	int i, rc = 0;
	char h[400];
	memset(&l, 0, sizeof l);
	d_scan(dir, "*", &l, 0);
	for (i = 0; i < l.n; i++) {
		char p[400];
		d_join(dir, l.v[i].name, p, sizeof p);
		if (l.v[i].attr & DA_DIR) rc |= d_rmtree(p, 0);
		else {
			d_host(p, h, sizeof h);
			chmod(h, 0666);
			if (unlink(h) < 0) rc = 1;
		}
	}
	d_list_free(&l);
	d_host(dir, h, sizeof h);
	if (rmdir(h) < 0) rc = 1;
	(void)verbose;
	return rc;
}
