/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cpm/ccp.c - the basics of CPM, the CP/M-style shell: drives A: to P:
 * and their user areas, CP/M file names and wildcards, and a few
 * helpers for the commands in cpm/cmds.c.
 *
 * CP/M has no folders.  Each drive is a folder on the Atari (by default
 * CPM\A, CPM\B ... next to CPM.TTP, or any folder given with MOUNT or
 * CPM_x=folder in the environment); user area 0 is that folder itself
 * and user areas 1 to 15 are its sub-folders 1 to 15.
 *
 * Included by msh.c (with -DWITH_CPM) after the rest of the shell, so the
 * line editor, job control and program launching of msh are shared.
 */

#define C_NDRV   16
#define C_MAXSUB 8

static char c_base[400];               /* the folder of CPM.TTP, host form, ends in '/' */
static char c_root[400];               /* where the drive folders are, ends in '/' */
static char *c_mnt[C_NDRV];            /* each drive's folder (ends in '/'), or 0 */
static int c_ro[C_NDRV];               /* STAT d:=R/O */
static int c_drv, c_usr;               /* the current drive (0 = A:) and user area */
static int c_path[4] = { 16, -1, -1, -1 };   /* SETDEF: drives searched for programs, 16 = current */
static int c_tmpdrv = 16;              /* SETDEF [TEMPORARY=d:] (shown only) */
static int c_page;                     /* SETDEF [PAGE]: TYPE stops after each screen */
static int c_display;                  /* SETDEF [DISPLAY]: show where a program came from */
static int c_subdepth;                 /* SUBMIT files running */
static int c_rc;                       /* the last command: 0 = all right */

static void c_go(void);

static void c_upper(char *s) { for (; *s; s++) *s = (char)toupper((unsigned char)*s); }

static int c_isdir(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static long c_fsize(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 ? (long)st.st_size : -1L;
}

static int c_is_ro(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 && !(st.st_mode & S_IWUSR);
}

/* a system file ($SYS): hidden or system on TOS file systems */
static int c_is_sys(const char *p)
{
#ifdef __MINT__
	char dos[420];
	long a;
	if (_unx2dos(p, dos, sizeof dos) < 0) return 0;
	a = Fattrib(dos, 0, 0);
	return a >= 0 && (a & 0x06);
#else
	(void)p;
	return 0;
#endif
}

static __attribute__((unused)) void c_set_sys(const char *p, int on)
{
#ifdef __MINT__
	char dos[420];
	long a;
	if (_unx2dos(p, dos, sizeof dos) < 0) return;
	a = Fattrib(dos, 0, 0);
	if (a < 0) return;
	a = on ? (a | 0x02) : (a & ~0x06L);
	(void)Fattrib(dos, 1, (int)(a & 0x27));
#else
	(void)p; (void)on;
#endif
}

static __attribute__((unused)) void c_set_ro(const char *p, int on)
{
	struct stat st;
	if (stat(p, &st) < 0) return;
	chmod(p, on ? (st.st_mode & ~(S_IWUSR | S_IWGRP | S_IWOTH)) : (st.st_mode | S_IWUSR));
}

/* the host folder of drive d, user area u (ends in '/'); 0 if no such drive */
static int c_dir(int d, int u, char *out, int max)
{
	if (d < 0 || d >= C_NDRV || !c_mnt[d]) return 0;
	if (u) snprintf(out, max, "%s%d/", c_mnt[d], u);
	else snprintf(out, max, "%s", c_mnt[d]);
	return 1;
}

static int c_need(int d)
{
	if (d < 0 || d >= C_NDRV || !c_mnt[d]) {
		printf("Bdos Err On %c: Select\n", 'A' + (d < 0 || d >= C_NDRV ? 0 : d));
		c_rc = 1;
		return 0;
	}
	return 1;
}

static int c_rw(int d)
{
	if (c_ro[d]) {
		printf("Bdos Err On %c: R/O\n", 'A' + d);
		c_rc = 1;
		return 0;
	}
	return 1;
}

/* a user area's folder, made when it is first used */
static int c_make_user(int d, int u)
{
	char h[420];
	size_t n;
	if (!c_dir(d, u, h, sizeof h)) return -1;
	if (!u || c_isdir(h)) return 0;
	n = strlen(h);
	if (n > 1) h[n - 1] = 0;
	return mkdir(h, 0777);
}

/* a drive's folder: '\' as '/', a '/' at the end */
static void c_mount_set(int d, const char *host)
{
	char t[420];
	size_t n;
	int i;
	free(c_mnt[d]);
	c_mnt[d] = 0;
	c_ro[d] = 0;
	if (!host || !*host) return;
	snprintf(t, sizeof t - 2, "%s", host);
	for (i = 0; t[i]; i++) if (t[i] == '\\') t[i] = '/';
	n = strlen(t);
	if (n && t[n - 1] != '/') { t[n] = '/'; t[n + 1] = 0; }
	c_mnt[d] = xstrdup(t);
}

/* ---------------------------------------------------------------- */
/* file names                                                         */
/* ---------------------------------------------------------------- */
typedef struct {
	int d, u;                  /* drive and user area */
	int drive_given;           /* "B:..." */
	char name[64], type[16];   /* upper case, may hold * and ? */
	int dot;                   /* a '.' was given */
	int named;                 /* a name or type was given (not just "B:") */
	int wild;
} c_fspec;

/* "[d:]name[.typ]" (blanks and [options] end it); -1 if it isn't one */
static int c_parse(const char *s, c_fspec *f)
{
	const char *p = s;
	int n;
	memset(f, 0, sizeof *f);
	f->d = c_drv;
	f->u = c_usr;
	while (*p == ' ' || *p == '\t') p++;
	if (isalpha((unsigned char)p[0]) && p[1] == ':') {
		f->d = toupper((unsigned char)p[0]) - 'A';
		f->drive_given = 1;
		if (f->d >= C_NDRV) return -1;
		p += 2;
	}
	for (n = 0; *p && *p != '.' && *p != ' ' && *p != '\t' && *p != '['; p++) {
		if (strchr("<>,;:=|/\\\"", *p)) return -1;
		if (n < 63) f->name[n++] = (char)toupper((unsigned char)*p);
	}
	f->name[n] = 0;
	if (*p == '.') {
		f->dot = 1;
		for (p++, n = 0; *p && *p != ' ' && *p != '\t' && *p != '['; p++) {
			if (strchr("<>,;:=|/\\\".", *p)) return -1;
			if (n < 15) f->type[n++] = (char)toupper((unsigned char)*p);
		}
		f->type[n] = 0;
	}
	f->named = f->name[0] || f->type[0];
	f->wild = strpbrk(f->name, "*?") || strpbrk(f->type, "*?");
	return 0;
}

/* CP/M wildcards, case-blind: '*' the rest of the field, '?' any one
 * character (or none, at the end: a CP/M name is padded with blanks) */
static int c_glob(const char *p, const char *s)
{
	if (!*p) return !*s;
	if (*p == '*') {
		do { if (c_glob(p + 1, s)) return 1; } while (*s++);
		return 0;
	}
	if (!*s) return *p == '?' ? c_glob(p + 1, s) : 0;
	if (*p != '?' && toupper((unsigned char)*p) != toupper((unsigned char)*s)) return 0;
	return c_glob(p + 1, s + 1);
}

/* a host name: its name and type (split at the last '.') */
static void c_split(const char *host, char *nm, int nmax, char *ty, int tmax)
{
	const char *b = host, *p, *dot;
	for (p = host; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
	dot = strrchr(b, '.');
	if (dot == b) dot = 0;
	if (dot) {
		snprintf(nm, nmax, "%.*s", (int)(dot - b), b);
		snprintf(ty, tmax, "%s", dot + 1);
	} else {
		snprintf(nm, nmax, "%s", b);
		ty[0] = 0;
	}
	c_upper(nm);
	c_upper(ty);
}

static int c_allwild(const char *s)
{
	if (!*s) return 0;
	for (; *s; s++) if (*s != '*' && *s != '?') return 0;
	return 1;
}

static int c_fmatch(const c_fspec *f, const char *name)
{
	char nm[64], ty[16];
	if (!f->named) return 1;
	c_split(name, nm, sizeof nm, ty, sizeof ty);
	if (!f->dot && !strcmp(f->name, "*")) return 1;          /* "*" alone: every file */
	return c_glob(f->name, nm) && c_glob(f->type, ty);
}

static int c_namecmp(const void *a, const void *b)
{
	return strcasecmp(*(char *const *)a, *(char *const *)b);
}

/* The files of drive d, user area u that match f (host names, sorted).
 * sys: 0 directory files only (counting system files in *nsys),
 * 1 system files only, 2 both.  Returns how many. */
static int c_files(int d, int u, const c_fspec *f, int sys, strlist *out, int *nsys)
{
	char dir[420], p[600];
	DIR *dp;
	struct dirent *e;
	if (nsys) *nsys = 0;
	if (!c_dir(d, u, dir, sizeof dir)) return 0;
	if (!(dp = opendir(dir))) return 0;
	while ((e = readdir(dp)) != 0) {
		struct stat st;
		int s;
		if (e->d_name[0] == '.') continue;
		if (!c_fmatch(f, e->d_name)) continue;
		snprintf(p, sizeof p, "%s%s", dir, e->d_name);
		if (stat(p, &st) < 0 || !S_ISREG(st.st_mode)) continue;
		s = c_is_sys(p);
		if (s && sys == 0) { if (nsys) (*nsys)++; continue; }
		if (!s && sys == 1) continue;
		ladd(out, xstrdup(e->d_name));
	}
	closedir(dp);
	if (out->n > 1) qsort(out->v, out->n, sizeof(char *), c_namecmp);
	return out->n;
}

/* a file of drive d, user u by its CP/M name (any case on the host);
 * malloc'ed host path, or 0 */
static char *c_find(int d, int u, const char *name)
{
	c_fspec f;
	strlist l;
	char dir[420], *r = 0;
	if (c_parse(name, &f) < 0 || f.wild || !c_dir(d, u, dir, sizeof dir)) return 0;
	f.d = d;
	f.u = u;
	linit(&l);
	if (c_files(d, u, &f, 2, &l, 0) > 0) {
		size_t n = strlen(dir) + strlen(l.v[0]) + 1;
		r = xmalloc(n);
		snprintf(r, n, "%s%s", dir, l.v[0]);
	}
	lfree(&l);
	return r;
}

/* "NAME     TYP" (8 + 1 + 3; longer host names as they are) */
static void c_dirname(const char *host, char *out, int max)
{
	char nm[64], ty[16];
	c_split(host, nm, sizeof nm, ty, sizeof ty);
	snprintf(out, max, "%-8s %-3s", nm, ty);
}

/* "NAME.TYP" */
static void c_cpmname(const char *host, char *out, int max)
{
	char nm[64], ty[16];
	c_split(host, nm, sizeof nm, ty, sizeof ty);
	snprintf(out, max, ty[0] ? "%s.%s" : "%s", nm, ty);
}

/* a new name from a pattern and an old name: REN *.BAK=*.TXT */
static void c_newfield(const char *pat, const char *old, char *out, int max)
{
	int i = 0, n = 0, ol = (int)strlen(old);
	for (; pat[i] && n < max - 1; i++) {
		if (pat[i] == '*') {
			int k;
			for (k = i; k < ol && n < max - 1; k++) out[n++] = old[k];
			break;
		}
		if (pat[i] == '?') { if (i < ol) out[n++] = old[i]; }
		else out[n++] = pat[i];
	}
	out[n] = 0;
}

static void c_newname(const c_fspec *f, const char *oldhost, char *out, int max)
{
	char on[64], ot[16], nn[64], nt[16];
	c_split(oldhost, on, sizeof on, ot, sizeof ot);
	c_newfield(f->name, on, nn, sizeof nn);
	c_newfield(f->type, ot, nt, sizeof nt);
	snprintf(out, max, nt[0] ? "%s.%s" : "%s", nn, nt);
}

/* ---------------------------------------------------------------- */
/* the terminal                                                       */
/* ---------------------------------------------------------------- */
static int c_rows(void)
{
	int n = 0;
#ifdef TIOCGWINSZ
	struct winsize ws;
	if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) n = ws.ws_row;
#endif
	if (n <= 0) { const char *l = getenv("LINES"); n = l ? atoi(l) : 0; }
	return n > 2 ? n : 24;
}

/* a line from the terminal; -1 at the end (or ^Z first) */
static int c_read_tty(char *buf, int max)
{
	int n = 0, r = 0;
	unsigned char ch;
	fflush(stdout);
	while (n < max - 1 && (r = (int)read(0, &ch, 1)) == 1 && ch != '\n') {
		if (ch == '\r') continue;
		if (ch == 26 && n == 0) { buf[0] = 0; return -1; }
		buf[n++] = (char)ch;
	}
	buf[n] = 0;
	if (n == 0 && r != 1) return -1;
	return n;
}

/* "ALL (Y/N)?" */
static int c_yes(const char *q)
{
	char a[40];
	printf("%s", q);
	if (c_read_tty(a, sizeof a) < 0 || got_int) { putchar('\n'); return 0; }
	return toupper((unsigned char)a[0]) == 'Y';
}

/* 1234567 -> "1,234,567" */
static __attribute__((unused)) void c_commas(long v, char *out)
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

/* the size and free space of drive d's file system, in K */
static __attribute__((unused)) int c_space(int d, long *free_k, long *total_k)
{
	char h[420];
	*free_k = *total_k = 0;
	if (!c_dir(d, 0, h, sizeof h)) return -1;
#ifdef __MINT__
	{
		_DISKINFO di;
		int letter;
		char t[420];
		int i;
		snprintf(t, sizeof t, "%s", h);
		for (i = 0; t[i]; i++) t[i] = (char)tolower((unsigned char)t[i]);
		if (isalpha((unsigned char)t[0]) && t[1] == ':' && t[0] != 'u') letter = t[0];
		else if (!strncmp(t, "u:/", 3) && isalpha((unsigned char)t[3])) letter = t[3];
		else if (!strncmp(t, "/dev/", 5) && isalpha((unsigned char)t[5])) letter = t[5];
		else letter = 'a' + Dgetdrv();
		if (Dfree(&di, letter - 'a' + 1) < 0) return -1;
		*free_k = (long)((double)di.b_free * di.b_secsiz * di.b_clsiz / 1024);
		*total_k = (long)((double)di.b_total * di.b_secsiz * di.b_clsiz / 1024);
	}
#else
	{
		struct statvfs sv;
		if (statvfs(h, &sv) < 0) return -1;
		*free_k = (long)((double)sv.f_bavail * sv.f_frsize / 1024);
		*total_k = (long)((double)sv.f_blocks * sv.f_frsize / 1024);
	}
#endif
	return 0;
}

/* ---------------------------------------------------------------- */
/* the Unix commands and the path                                     */
/* ---------------------------------------------------------------- */
/* "c:\x\y\" "/dev/c/x/y" "u:/c/x/y/" -> "c:/x/y" (lower case) for comparing */
static void c_norm_dir(const char *in, char *out, int max)
{
	int i, n = 0;
	char t[400];
	snprintf(t, sizeof t, "%s", in);
	for (i = 0; t[i]; i++) t[i] = t[i] == '\\' ? '/' : (char)tolower((unsigned char)t[i]);
	i = 0;
	if (!strncmp(t, "u:/", 3) && isalpha((unsigned char)t[3]) && (t[4] == '/' || !t[4])) {
		n = snprintf(out, max, "%c:", t[3]); i = 4;
	} else if (!strncmp(t, "/dev/", 5) && isalpha((unsigned char)t[5]) && (t[6] == '/' || !t[6])) {
		n = snprintf(out, max, "%c:", t[5]); i = 6;
	}
	snprintf(out + n, max - n, "%s", t + i);
	n = (int)strlen(out);
	while (n > 0 && out[n - 1] == '/') out[--n] = 0;
}

static int c_is_unix_dir(const char *dir)
{
	char a[400], b[400], u[420], t[600];
	struct stat st;
	snprintf(u, sizeof u, "%sBIN", c_base);
	c_norm_dir(dir, a, sizeof a);
	c_norm_dir(u, b, sizeof b);
	if (!strcmp(a, b)) return 1;
	snprintf(t, sizeof t, "%s/selftest.ttp", dir);
	if (stat(t, &st) < 0) return 0;
	snprintf(t, sizeof t, "%s/ls.ttp", dir);
	return stat(t, &st) == 0;
}

/* the Unix commands off the PATH, unless ASH_UNIX=1 ("Unix commands in
 * ASH, VSH and CP/M" in MShell's Environment dialog) */
static void c_unix_path_init(void)
{
	const char *p = getenv("PATH"), *u = getenv("ASH_UNIX");
	char d[300];
	str o;
	int n = 0, dropped = 0;
	if ((u && atoi(u) > 0) || !p) return;
	sinit(&o);
	while (*p && path_next(&p, d, sizeof d)) {
		if (c_is_unix_dir(d)) { dropped = 1; continue; }
		if (n++) sadd(&o, ';');
		sadds(&o, d);
	}
	if (n == 1) sadd(&o, ';');
	if (dropped) setenv("PATH", o.s, 1);
	free(o.s);
}

/* a Unix tool (vi for ED): from BIN, else next to the shell, else the PATH */
static char *c_unix_prog(const char *name)
{
	char u[500], *p;
	snprintf(u, sizeof u, "%sBIN/%s", c_base, name);
	if ((p = find_program(u)) != 0) return p;
	snprintf(u, sizeof u, "%s%s", c_base, name);
	if ((p = find_program(u)) != 0) return p;
	return find_program(name);
}

/* single quotes for a command line run by msh */
static void c_shq(str *o, const char *s)
{
	sadd(o, '\'');
	for (; *s; s++) {
		if (*s == '\'') sadds(o, "'\\''");
		else sadd(o, *s);
	}
	sadd(o, '\'');
}

/* An argument for an Atari program: "B:FOO.TXT" (a CP/M drive, no
 * folder) becomes the file's host path; anything else stays as it is. */
static void c_host_arg(str *o, const char *a)
{
	char h[420];
	int d;
	if (isalpha((unsigned char)a[0]) && a[1] == ':' && !strpbrk(a + 2, ":/\\")) {
		d = toupper((unsigned char)a[0]) - 'A';
		if (d < C_NDRV && c_dir(d, c_usr, h, sizeof h)) {
			char *found = a[2] && !strpbrk(a + 2, "*?") ? c_find(d, c_usr, a + 2) : 0;
			if (found) { c_shq(o, found); free(found); return; }
			{
				str t;
				sinit(&t);
				sadds(&t, h);
				sadds(&t, a + 2);
				c_shq(o, t.s);
				free(t.s);
			}
			return;
		}
	}
	c_shq(o, a);
}

/* the words of a command tail ("quotes" keep blanks), as host arguments */
static void c_add_args(str *o, const char *text)
{
	const char *p = text;
	while (*p) {
		str a;
		while (*p == ' ' || *p == '\t') p++;
		if (!*p) break;
		sinit(&a);
		while (*p && *p != ' ' && *p != '\t') {
			if (*p == '"') {
				for (p++; *p && *p != '"'; p++) sadd(&a, *p);
				if (*p) p++;
			} else sadd(&a, *p++);
		}
		sadd(o, ' ');
		c_host_arg(o, a.s);
		free(a.s);
	}
}

/* run a program with a CP/M command tail */
static int c_run_prog(const char *prog, const char *tail)
{
	str o;
	int rc;
	sinit(&o);
	c_shq(&o, prog);
	if (tail) c_add_args(&o, tail);
	fflush(stdout);
	rc = run_line(o.s);
	free(o.s);
	c_rc = rc != 0;
	return rc;
}

/* ---------------------------------------------------------------- */
/* the tail of a command                                              */
/* ---------------------------------------------------------------- */
/* the [options] of a command: taken out of the tail, upper case, "NO X"
 * as "NOX" */
static void c_opts(char *tail, char *opts, int max)
{
	char *b = strchr(tail, '['), *e, *s;
	int n = 0;
	opts[0] = 0;
	if (!b) return;
	e = strchr(b, ']');
	for (s = b + 1; *s && s != e && n < max - 1; s++) opts[n++] = (char)toupper((unsigned char)*s);
	opts[n] = 0;
	if (e) memmove(b, e + 1, strlen(e + 1) + 1);
	else *b = 0;
	for (n = (int)strlen(tail); n > 0 && (tail[n - 1] == ' ' || tail[n - 1] == '\t'); n--) tail[n - 1] = 0;
	while ((s = strstr(opts, "NO ")) != 0) memmove(s + 2, s + 3, strlen(s + 3) + 1);
}

/* is option name in opts? (words split by blanks or commas; "NAME=value";
 * a word may be the start of the name, as CP/M 3 allows: [F] for [FULL]) */
static int c_opt(const char *opts, const char *name, char *val, int vmax)
{
	const char *p = opts;
	size_t n = strlen(name);
	while (*p) {
		const char *w, *eq = 0;
		size_t kl;
		while (*p == ' ' || *p == ',') p++;
		w = p;
		while (*p && *p != ' ' && *p != ',') {
			if (*p == '=' && !eq) eq = p;
			if (*p == '(') { while (*p && *p != ')') p++; if (*p) p++; continue; }
			p++;
		}
		kl = (size_t)((eq ? eq : p) - w);
		if (kl && kl <= n && !strncmp(w, name, kl) && (kl == n || !eq)) {
			if (val) {
				if (eq) snprintf(val, vmax, "%.*s", (int)(p - eq - 1), eq + 1);
				else val[0] = 0;
			}
			return 1;
		}
	}
	return 0;
}

/* the next blank-separated word of *pp */
static int c_word(const char **pp, char *out, int max)
{
	const char *p = *pp;
	int n = 0;
	while (*p == ' ' || *p == '\t') p++;
	while (*p && *p != ' ' && *p != '\t') { if (n < max - 1) out[n++] = *p; p++; }
	out[n] = 0;
	*pp = p;
	return n;
}

static void c_bad(const char *cmd, const char *w)
{
	char t[80];
	snprintf(t, sizeof t, "%s", w && *w ? w : cmd);
	c_upper(t);
	printf("%s?\n", t);
	c_rc = 1;
}
