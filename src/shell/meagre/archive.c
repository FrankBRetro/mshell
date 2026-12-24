/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * meagre/archive.c - the Unix commands as seen from ASH
 *
 * UNIX: is the folder of the Unix commands (SYS:BIN).  By default ASH
 * leaves it off its path, so "ls" is an unknown command and "UNIX:ls"
 * runs it; "Path UNIX: ADD" (or ASHUNIX=1 in MSHELL.INF) puts it back.
 *
 * Tar, Zip, UnZip, GZip and GUnZip take MeagREDOS templates and
 * MeagREDOS paths, and run the Unix tools from UNIX: with the matching
 * options.  Included by msh.c after core.c, shell.c and files.c.
 */

/* the host folder of the Unix commands, with a trailing slash */
static void a_unix_dir(char *out, int max)
{
	snprintf(out, max, "%sBIN/", a_base);
}

/* a Unix tool: from UNIX:, else wherever the PATH has it (malloc'ed) */
static char *a_unix_prog(const char *name)
{
	char d[400], *c, *p;
	a_unix_dir(d, sizeof d);
	c = a_strcat3(d, name, "");
	p = find_program(c);
	free(c);
	if (!p) {                                  /* host builds: next to ash */
		c = a_strcat3(a_base, name, "");
		p = find_program(c);
		free(c);
	}
	if (!p) p = find_program(name);
	return p;
}

/* "c:\x\y\" "/dev/c/x/y" "u:/c/x/y/" -> "c:/x/y" (lower case) for comparing */
static void a_norm_dir(const char *in, char *out, int max)
{
	int i, n = 0;
	char t[400];
	snprintf(t, sizeof t, "%s", in);
	for (i = 0; t[i]; i++) t[i] = t[i] == '\\' ? '/' : tolower((unsigned char)t[i]);
	i = 0;
	if (!strncmp(t, "u:/", 3) && isalpha((unsigned char)t[3]) && (t[4] == '/' || !t[4])) {
		n = snprintf(out, max, "%c:", t[3]); i = 4;
	} else if (!strncmp(t, "/dev/", 5) && isalpha((unsigned char)t[5]) && (t[6] == '/' || !t[6])) {
		n = snprintf(out, max, "%c:", t[5]); i = 6;
	}
	snprintf(out + n, max - n, "%s", t + i);
	n = strlen(out);
	while (n > 0 && out[n - 1] == '/') out[--n] = 0;
}

/* is this PATH folder the Unix commands? (ours, or a copy of them) */
static int a_is_unix_dir(const char *dir)
{
	char a[400], b[400], u[400], *c;
	int yes;
	a_unix_dir(u, sizeof u);
	a_norm_dir(dir, a, sizeof a);
	a_norm_dir(u, b, sizeof b);
	if (!strcmp(a, b)) return 1;
	c = a_join(dir, "selftest.ttp");
	yes = a_exists(c);
	free(c);
	if (yes) {
		c = a_join(dir, "ls.ttp");
		yes = a_exists(c);
		free(c);
	}
	return yes;
}

/* at start-up: the Unix commands off the path, unless ASH_UNIX=1 */
static void a_unix_path_init(void)
{
	const char *p = getenv("PATH"), *u = getenv("ASH_UNIX");
	char d[300];
	str o;
	int n = 0, dropped = 0;
	if ((u && atoi(u) > 0) || !p) return;
	sinit(&o);
	while (*p && path_next(&p, d, sizeof d)) {
		if (a_is_unix_dir(d)) { dropped = 1; continue; }
		if (n++) sadd(&o, ';');
		sadds(&o, d);
	}
	if (n == 1) sadd(&o, ';');              /* keep a drive letter from looking like a separator */
	if (dropped) setenv("PATH", o.s, 1);
	free(o.s);
}

/* ---------------------------------------------------------------- */
/* running a Unix tool with arguments built from a template           */
/* ---------------------------------------------------------------- */
static int a_unix_start(str *o, const char *tool, const char *hdr)
{
	char *prog = a_unix_prog(tool);
	if (!prog) {
		fprintf(stderr, "%s: UNIX:%s is missing\n", hdr, tool);
		a_result2 = 205;
		return -1;
	}
	sinit(o);
	a_shq(o, prog);
	free(prog);
	return 0;
}

static void a_unix_arg(str *o, const char *a)
{
	sadd(o, ' ');
	a_shq(o, a);
}

/* a MeagRE path as a host path argument; 0 if the device is unknown */
static int a_unix_path_arg(str *o, const char *ap, const char *hdr)
{
	char *h = a_path_or_fault(ap, hdr);
	if (!h) return -1;
	a_unix_arg(o, h);
	free(h);
	return 0;
}

/* files (with patterns such as #?.c) as host paths */
static int a_unix_files(str *o, strlist *m, const char *hdr)
{
	int i, k;
	for (i = 0; m && i < m->n; i++) {
		if (a_is_pattern(a_file_part(m->v[i]))) {
			strlist l;
			linit(&l);
			if (!a_expand_pattern(m->v[i], &l)) {
				fprintf(stderr, "%s: %s: %s\n", hdr, m->v[i], a_fault_text(205));
				a_result2 = 205;
				lfree(&l);
				return -1;
			}
			for (k = 0; k < l.n; k++) if (a_unix_path_arg(o, l.v[k], hdr) < 0) { lfree(&l); return -1; }
			lfree(&l);
		} else if (a_unix_path_arg(o, m->v[i], hdr) < 0) return -1;
	}
	return 0;
}

/* member names inside an archive: passed on as they are */
static void a_unix_members(str *o, strlist *m)
{
	int i;
	for (i = 0; m && i < m->n; i++) a_unix_arg(o, m->v[i]);
}

static int a_unix_run(str *o)
{
	int rc = run_line(o->s);
	free(o->s);
	return rc ? A_ERROR : 0;
}

static int a_ends_with(const char *s, const char *end)
{
	size_t a = strlen(s), b = strlen(end);
	return a >= b && !strcasecmp(s + a - b, end);
}

/* Tar ARCHIVE/A,FILES/M,CREATE/S,LIST/S,EXTRACT/S,TO/K,GZIP=Z/S,
 *     VERBOSE/S,QUIET/S,KEEP/S,EXCLUDE/K */
static int c_tar(rargs *r, const char *al)
{
	const char *arc = ra_str(r, "ARCHIVE"), *to = ra_str(r, "TO"), *ex = ra_str(r, "EXCLUDE");
	strlist *files = ra_multi(r, "FILES");
	int mode = ra_sw(r, "CREATE") ? 'c' : ra_sw(r, "EXTRACT") ? 'x' : 't';
	int verbose = ra_sw(r, "VERBOSE") || (mode != 't' && !ra_sw(r, "QUIET"));
	char opt[8];
	str o;
	(void)al;
	if (ra_sw(r, "CREATE") + ra_sw(r, "EXTRACT") + ra_sw(r, "LIST") > 1) {
		fprintf(stderr, "TAR: use one of CREATE, LIST or EXTRACT\n");
		return A_ERROR;
	}
	if (mode == 'c' && (!files || !files->n)) { a_fault("TAR", 116); return A_ERROR; }
	if (a_unix_start(&o, "tar", "TAR") < 0) return A_ERROR;
	sprintf(opt, "-%c%s%s%s", mode, verbose ? "v" : "",
	        (ra_sw(r, "GZIP") || a_ends_with(arc, ".gz") || a_ends_with(arc, ".tgz")) ? "z" : "",
	        (mode == 'x' && ra_sw(r, "KEEP")) ? "k" : "");
	a_unix_arg(&o, opt);
	a_unix_arg(&o, "-f");
	if (a_unix_path_arg(&o, arc, "TAR") < 0) { free(o.s); return A_ERROR; }
	if (to) {
		a_unix_arg(&o, "-C");
		if (a_unix_path_arg(&o, to, "TAR") < 0) { free(o.s); return A_ERROR; }
	}
	if (ex && mode == 'c') {
		char *e = a_strcat3("--exclude=", ex, "");
		a_unix_arg(&o, e);
		free(e);
	}
	if (mode == 'c') { if (a_unix_files(&o, files, "TAR") < 0) { free(o.s); return A_ERROR; } }
	else a_unix_members(&o, files);
	return a_unix_run(&o);
}

/* Zip ARCHIVE/A,FILES/M/A,ALL/S,QUIET/S,DELETE/S,NOPATHS/S,LEVEL/K/N,EXCLUDE/K */
static int c_zip(rargs *r, const char *al)
{
	const char *ex = ra_str(r, "EXCLUDE");
	long level = ra_num(r, "LEVEL", -1);
	str o;
	(void)al;
	if (a_unix_start(&o, "zip", "ZIP") < 0) return A_ERROR;
	if (ra_sw(r, "ALL")) a_unix_arg(&o, "-r");
	if (ra_sw(r, "QUIET")) a_unix_arg(&o, "-q");
	if (ra_sw(r, "DELETE")) a_unix_arg(&o, "-d");
	if (ra_sw(r, "NOPATHS")) a_unix_arg(&o, "-j");
	if (level >= 0 && level <= 9) { char l[4]; sprintf(l, "-%ld", level); a_unix_arg(&o, l); }
	if (a_unix_path_arg(&o, ra_str(r, "ARCHIVE"), "ZIP") < 0) { free(o.s); return A_ERROR; }
	if (ra_sw(r, "DELETE")) a_unix_members(&o, ra_multi(r, "FILES"));
	else if (a_unix_files(&o, ra_multi(r, "FILES"), "ZIP") < 0) { free(o.s); return A_ERROR; }
	if (ex) { a_unix_arg(&o, "-x"); a_unix_arg(&o, ex); }
	return a_unix_run(&o);
}

/* UnZip ARCHIVE/A,FILES/M,TO/K,LIST/S,VERBOSE/S,TEST/S,PRINT/S,
 *       OVERWRITE/S,NEVER/S,NOPATHS/S,QUIET/S,EXCLUDE/K */
static int c_unzip(rargs *r, const char *al)
{
	const char *to = ra_str(r, "TO"), *ex = ra_str(r, "EXCLUDE");
	str o;
	(void)al;
	if (a_unix_start(&o, "unzip", "UNZIP") < 0) return A_ERROR;
	if (ra_sw(r, "LIST")) a_unix_arg(&o, "-l");
	if (ra_sw(r, "VERBOSE")) a_unix_arg(&o, "-v");
	if (ra_sw(r, "TEST")) a_unix_arg(&o, "-t");
	if (ra_sw(r, "PRINT")) a_unix_arg(&o, "-p");
	if (ra_sw(r, "OVERWRITE")) a_unix_arg(&o, "-o");
	if (ra_sw(r, "NEVER")) a_unix_arg(&o, "-n");
	if (ra_sw(r, "NOPATHS")) a_unix_arg(&o, "-j");
	if (ra_sw(r, "QUIET")) a_unix_arg(&o, "-q");
	if (to) {
		a_unix_arg(&o, "-d");
		if (a_unix_path_arg(&o, to, "UNZIP") < 0) { free(o.s); return A_ERROR; }
	}
	if (a_unix_path_arg(&o, ra_str(r, "ARCHIVE"), "UNZIP") < 0) { free(o.s); return A_ERROR; }
	a_unix_members(&o, ra_multi(r, "FILES"));
	if (ex) { a_unix_arg(&o, "-x"); a_unix_arg(&o, ex); }
	return a_unix_run(&o);
}

/* GZip and GUnZip: FILES/M/A,TO/K,... (TO: write to that file instead) */
static int a_gzip(rargs *r, int decompress, const char *hdr)
{
	const char *to = ra_str(r, "TO");
	long level = ra_num(r, "LEVEL", -1);
	str o;
	if (a_unix_start(&o, "gzip", hdr) < 0) return A_ERROR;
	if (decompress) a_unix_arg(&o, "-d");
	if (ra_sw(r, "KEEP")) a_unix_arg(&o, "-k");
	if (ra_sw(r, "FORCE")) a_unix_arg(&o, "-f");
	if (ra_sw(r, "TEST")) a_unix_arg(&o, "-t");
	if (ra_sw(r, "LIST")) a_unix_arg(&o, "-l");
	if (ra_sw(r, "QUIET")) a_unix_arg(&o, "-q");
	if (ra_sw(r, "VERBOSE")) a_unix_arg(&o, "-v");
	if (ra_sw(r, "BEST")) a_unix_arg(&o, "-9");
	else if (ra_sw(r, "FAST")) a_unix_arg(&o, "-1");
	else if (level >= 1 && level <= 9) { char l[4]; sprintf(l, "-%ld", level); a_unix_arg(&o, l); }
	if (to) a_unix_arg(&o, "-c");
	if (a_unix_files(&o, ra_multi(r, "FILES"), hdr) < 0) { free(o.s); return A_ERROR; }
	if (to) {
		char *h = a_path_or_fault(to, hdr);
		if (!h) { free(o.s); return A_ERROR; }
		sadds(&o, " >");
		a_unix_arg(&o, h);
		free(h);
	}
	return a_unix_run(&o);
}

static int c_gzip(rargs *r, const char *al)
{
	(void)al;
	return a_gzip(r, ra_sw(r, "DECOMPRESS"), "GZIP");
}

static int c_gunzip(rargs *r, const char *al)
{
	(void)al;
	return a_gzip(r, 1, "GUNZIP");
}

/* Ed, Edit: the editor ($EDITOR, else UNIX:vi) - in the shell: it runs a program */
static int c_ed(rargs *r, const char *al)
{
	const char *ed = getenv("EDITOR");
	char *h = a_path_or_fault(ra_str(r, "FROM"), "ED"), *prog;
	str o;
	int rc;
	(void)al;
	if (!h) return A_ERROR;
	prog = ed && *ed ? find_program(ed) : a_unix_prog("vi");
	if (!prog) { fprintf(stderr, "ED: no editor found (set EDITOR, or put vi in UNIX:)\n"); free(h); return A_ERROR; }
	sinit(&o);
	a_shq(&o, prog);
	sadd(&o, ' ');
	a_shq(&o, h);
	rc = run_line(o.s);
	free(o.s);
	free(prog);
	free(h);
	return rc ? A_WARN : 0;
}
