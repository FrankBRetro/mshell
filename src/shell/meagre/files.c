/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * files.c - MeagREDOS file commands: List, Dir, Copy, Delete, Rename,
 * Move, MakeDir, MakeLink, Join, Type, Search, Sort, CountLines, Cut,
 * FileSize, MD5Sum, Protect, FileNote, SetDate, Eval, PathPart, Tee,
 * Wait, Date, Ed.
 */

/* ---------------------------------------------------------------- */
/* helpers                                                           */
/* ---------------------------------------------------------------- */
#define NOTE_FILE "FILENOTE.DAT"     /* file comments of a directory */

/* expand patterns in a list of MeagRE names; 0, or a fault code */
static int a_expand_all(strlist *in, strlist *out, const char *cmd)
{
	int i;
	linit(out);
	for (i = 0; in && i < in->n; i++) {
		if (a_is_pattern(in->v[i])) {
			if (a_expand_pattern(in->v[i], out) == 0) {
				fprintf(stderr, "%s: no match for \"%s\"\n", cmd, in->v[i]);
				a_result2 = 205;
			}
		} else ladd(out, xstrdup(in->v[i]));
	}
	return 0;
}

static const char *a_wday[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static const char *a_mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

/* MeagREDOS date: "Today", "Yesterday", "Monday" (within a week) or "30-Oct-26" */
/* day number of a calendar date (days since 1-Mar-0000); cheap, no mktime */
static long a_daynum(const struct tm *tm)
{
	long y = tm->tm_year + 1900, m = tm->tm_mon + 1;
	if (m <= 2) { y--; m += 12; }
	return 365L * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + tm->tm_mday;
}

/* today's day number, worked out once per second at most: mktime and
   localtime are slow on a 68000 and List calls this for every entry */
static long a_today(void)
{
	static time_t when = -1;
	static long day;
	time_t n = time(0);
	if (n != when) { when = n; day = a_daynum(localtime(&n)); }
	return day;
}

static void a_datestr(time_t t, char *date, char *tim, int relative)
{
	struct tm tm = *localtime(&t);
	long days = relative ? a_today() - a_daynum(&tm) : 0;
	if (relative && days == 0) strcpy(date, "Today");
	else if (relative && days == 1) strcpy(date, "Yesterday");
	else if (relative && days == -1) strcpy(date, "Tomorrow");
	else if (relative && days > 1 && days < 7) strcpy(date, a_wday[tm.tm_wday]);
	else sprintf(date, "%02d-%s-%02d", tm.tm_mday, a_mon[tm.tm_mon], tm.tm_year % 100);
	if (tim) sprintf(tim, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
}

/* parse "30-Oct-26", "30-10-26", "today", "yesterday", "monday" into tm's date */
static int a_parse_date(const char *s, struct tm *tm)
{
	time_t n = time(0);
	int i, d, y;
	char m[16];
	*tm = *localtime(&n);
	if (a_eq(s, "today")) return 0;
	if (a_eq(s, "yesterday") || a_eq(s, "tomorrow")) {
		n += a_eq(s, "yesterday") ? -86400 : 86400;
		*tm = *localtime(&n);
		return 0;
	}
	for (i = 0; i < 7; i++) if (a_eq(s, a_wday[i])) {
		int back = (tm->tm_wday - i + 7) % 7;
		if (!back) back = 7;
		n -= back * 86400L;
		*tm = *localtime(&n);
		return 0;
	}
	if (sscanf(s, "%d-%15[^-]-%d", &d, m, &y) == 3) {
		int mon = -1;
		for (i = 0; i < 12; i++) if (!strncasecmp(m, a_mon[i], 3)) mon = i;
		if (mon < 0 && isdigit((unsigned char)m[0])) mon = atoi(m) - 1;
		if (mon < 0 || mon > 11 || d < 1 || d > 31) return -1;
		if (y < 78) y += 100;              /* MeagREDOS: 78..99 = 1978..1999 */
		else if (y >= 1900) y -= 1900;
		tm->tm_mday = d; tm->tm_mon = mon; tm->tm_year = y;
		return 0;
	}
	return -1;
}

static int a_parse_time(const char *s, struct tm *tm)
{
	int h, m, sec = 0;
	if (sscanf(s, "%d:%d:%d", &h, &m, &sec) < 2 || h > 23 || m > 59 || sec > 59) return -1;
	tm->tm_hour = h; tm->tm_min = m; tm->tm_sec = sec;
	return 0;
}

/* protection bits "hsparwed": h s p a shown when set, r w e d when allowed */
static void a_protstr(const char *host, struct stat *st, char *out)
{
	strcpy(out, "--------");
#ifdef __MINT__
	{
		long at = Fattrib(host, 0, 0);
		if (at >= 0) {
			if (at & 0x02) out[0] = 'h';
			if (at & 0x20) out[3] = 'a';
		}
	}
#else
	{
		const char *b = a_file_part(host);
		if (b[0] == '.') out[0] = 'h';
	}
#endif
	if (st->st_mode & S_IRUSR) out[4] = 'r';
	if (st->st_mode & S_IWUSR) out[5] = 'w';
	if ((st->st_mode & S_IXUSR) || S_ISDIR(st->st_mode)) out[6] = 'e';
	if (st->st_mode & S_IWUSR) out[7] = 'd';
}

/* file comments ("FileNote"): FILENOTE.DAT in the file's directory */
static char *a_note_path(const char *host)
{
	const char *b = a_file_part(host);
	char dir[512];
	snprintf(dir, sizeof dir, "%.*s", (int)(b - host), host);
	return a_join(dir[0] ? dir : ".", NOTE_FILE);
}

static int a_get_note(const char *host, char *out, int max)
{
	char *np = a_note_path(host), line[400];
	const char *name = a_file_part(host);
	FILE *f = fopen(np, "r");
	free(np);
	out[0] = 0;
	if (!f) return 0;
	while (fgets(line, sizeof line, f)) {
		char *tab = strchr(line, '\t'), *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		if (tab && (int)(tab - line) == (int)strlen(name) && !strncasecmp(line, name, tab - line)) {
			snprintf(out, max, "%s", tab + 1);
			fclose(f);
			return 1;
		}
	}
	fclose(f);
	return 0;
}

/* all the notes of one directory, read once ("name\tcomment" lines) */
static void a_load_notes(const char *dirhost, strlist *out)
{
	char *np = a_join(dirhost, NOTE_FILE), line[400];
	FILE *f = fopen(np, "r");
	free(np);
	linit(out);
	if (!f) return;
	while (fgets(line, sizeof line, f)) {
		char *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		if (strchr(line, '\t')) ladd(out, xstrdup(line));
	}
	fclose(f);
}

static void a_find_note(const strlist *notes, const char *name, char *out, int max)
{
	int i, len = (int)strlen(name);
	out[0] = 0;
	for (i = 0; i < notes->n; i++) {
		const char *l = notes->v[i], *tab = strchr(l, '\t');
		if ((int)(tab - l) == len && !strncasecmp(l, name, len)) { snprintf(out, max, "%s", tab + 1); return; }
	}
}

static int a_set_note(const char *host, const char *comment)
{
	char *np = a_note_path(host), line[400];
	const char *name = a_file_part(host);
	strlist keep;
	FILE *f = fopen(np, "r");
	int i;
	linit(&keep);
	if (f) {
		while (fgets(line, sizeof line, f)) {
			char *tab = strchr(line, '\t'), *e = line + strlen(line);
			while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
			if (tab && (int)(tab - line) == (int)strlen(name) && !strncasecmp(line, name, tab - line)) continue;
			if (line[0]) ladd(&keep, xstrdup(line));
		}
		fclose(f);
	}
	if (comment && *comment) ladd(&keep, a_strcat3(name, "\t", comment));
	if (!keep.n) { unlink(np); free(np); lfree(&keep); return 0; }
	f = fopen(np, "w");
	if (!f) { free(np); lfree(&keep); return -1; }
	for (i = 0; i < keep.n; i++) fprintf(f, "%s\n", keep.v[i]);
	fclose(f);
#ifdef __MINT__
	Fattrib(np, 1, 0x02);                 /* hidden */
#endif
	free(np);
	lfree(&keep);
	return 0;
}

static int a_skip_name(const char *n)
{
	return !strcmp(n, ".") || !strcmp(n, "..") || !strcasecmp(n, NOTE_FILE);
}

/* directory entries (names) sorted, without . .. and the note file */
static int a_read_dir(const char *host, strlist *out)
{
	DIR *d = opendir(host[0] ? host : ".");
	struct dirent *e;
	linit(out);
	if (!d) return -1;
	while ((e = readdir(d)) != 0) if (!a_skip_name(e->d_name)) ladd(out, xstrdup(e->d_name));
	closedir(d);
	if (out->n > 1) qsort(out->v, out->n, sizeof(char *), lcmp);
	return 0;
}

/* ---------------------------------------------------------------- */
/* LIST                                                              */
/* ---------------------------------------------------------------- */
typedef struct {
	const char *pat, *sub, *lformat;
	int keys, dates, nodates, quick, block, nohead, files, dirs, all;
	time_t since, upto;
	long nfiles, ndirs, blocks;
	FILE *out;
	strlist *notes;                       /* notes of the directory being listed */
} a_listopt;

static void a_list_entry(a_listopt *o, const char *dirhost, const char *dirdisp, const char *name)
{
	char *full = a_join(dirhost, name), date[16], tim[12], prot[10], note[256];
	struct stat st;
	int isdir;
	long blocks;
	if (lstat(full, &st) < 0 && stat(full, &st) < 0) { free(full); return; }
	isdir = S_ISDIR(st.st_mode);
	if ((o->files && isdir) || (o->dirs && !isdir)) { free(full); return; }
	if (o->pat && !a_match(o->pat, name)) { free(full); return; }
	if (o->sub) {
		char a[256], b[256];
		int i;
		snprintf(a, sizeof a, "%s", name);
		snprintf(b, sizeof b, "%s", o->sub);
		for (i = 0; a[i]; i++) a[i] = tolower((unsigned char)a[i]);
		for (i = 0; b[i]; i++) b[i] = tolower((unsigned char)b[i]);
		if (!strstr(a, b)) { free(full); return; }
	}
	if (o->since && st.st_mtime < o->since) { free(full); return; }
	if (o->upto && st.st_mtime > o->upto) { free(full); return; }
	blocks = isdir ? 1 : (long)((st.st_size + 511) / 512) + 1;
	if (isdir) o->ndirs++; else o->nfiles++;
	o->blocks += blocks;
	a_datestr(st.st_mtime, date, tim, !o->dates);
	a_protstr(full, &st, prot);
	if (o->notes) a_find_note(o->notes, name, note, sizeof note);
	else a_get_note(full, note, sizeof note);
	if (o->lformat) {
		const char *p;
		for (p = o->lformat; *p; p++) {
			if (*p != '%' || !p[1]) { fputc(*p, o->out); continue; }
			switch (toupper((unsigned char)*++p)) {
			case 'S': case 'N': fputs(name, o->out); break;
			case 'P': fputs(dirdisp, o->out); break;
			case 'F': {
				char disp[500];
				a_display(full, disp, sizeof disp);
				fputs(disp, o->out);
				break;
			}
			case 'L': if (isdir) fputs("Dir", o->out); else fprintf(o->out, "%ld", (long)st.st_size); break;
			case 'B': fprintf(o->out, "%ld", blocks); break;
			case 'D': fputs(date, o->out); break;
			case 'T': fputs(tim, o->out); break;
			case 'A': fputs(prot, o->out); break;
			case 'C': fputs(note, o->out); break;
			case 'K': fprintf(o->out, "%ld", (long)st.st_ino); break;
			case 'E': { const char *d = strrchr(name, '.'); fputs(d ? d + 1 : "", o->out); break; }
			case 'M': { const char *d = strrchr(name, '.'); fprintf(o->out, "%.*s", d ? (int)(d - name) : (int)strlen(name), name); break; }
			case '%': fputc('%', o->out); break;
			default: fputc('%', o->out); fputc(*p, o->out);
			}
		}
		fputc('\n', o->out);
		free(full);
		return;
	}
	if (o->quick) fprintf(o->out, "%s\n", name);
	else {
		char size[24];
		if (isdir) strcpy(size, "Dir");
		else if (o->block) sprintf(size, "%ld", blocks);
		else sprintf(size, "%ld", (long)st.st_size);
		if (o->keys) fprintf(o->out, "%-20s [%6ld] ", name, (long)st.st_ino);
		else fprintf(o->out, "%-24s ", name);
		fprintf(o->out, "%7s %s", size, prot);
		if (!o->nodates) fprintf(o->out, " %-9s %s", date, tim);
		fputc('\n', o->out);
		if (note[0]) fprintf(o->out, ": %s\n", note);
	}
	free(full);
}

static int a_list_dir(a_listopt *o, const char *host, const char *disp)
{
	strlist names;
	int i;
	if (a_read_dir(host, &names) < 0) { a_fault_errno(disp); return A_ERROR; }
	if (!o->nohead && !o->lformat && !o->quick) {
		char date[16];
		time_t n = time(0);
		a_datestr(n, date, 0, 0);
		fprintf(o->out, "Directory \"%s\" on %s %s\n", disp, a_wday[localtime(&n)->tm_wday], date);
	}
	{
		strlist notes;
		a_load_notes(host, &notes);
		o->notes = &notes;
		for (i = 0; i < names.n; i++) {
			if (a_break()) { o->notes = 0; lfree(&notes); lfree(&names); return A_WARN; }
			a_list_entry(o, host, disp, names.v[i]);
		}
		o->notes = 0;
		lfree(&notes);
	}
	if (o->all) {
		for (i = 0; i < names.n; i++) {
			char *full = a_join(host, names.v[i]);
			if (a_is_dir(full)) {
				char *d2 = a_strcat3(disp, (disp[0] && disp[strlen(disp) - 1] != ':' && disp[strlen(disp) - 1] != '/') ? "/" : "", names.v[i]);
				int rc = a_list_dir(o, full, d2);
				free(d2);
				if (rc == A_WARN) { free(full); lfree(&names); return rc; }
			}
			free(full);
		}
	}
	lfree(&names);
	return 0;
}

static time_t a_arg_date(const char *s)
{
	struct tm tm;
	char d[32];
	const char *sp = strchr(s, ' ');
	if (sp) snprintf(d, sizeof d, "%.*s", (int)(sp - s), s); else snprintf(d, sizeof d, "%s", s);
	if (a_parse_date(d, &tm) < 0) return (time_t)-1;
	tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
	if (sp) a_parse_time(sp + 1, &tm);
	tm.tm_isdst = -1;
	return mktime(&tm);
}

static int c_list(rargs *r, const char *al)
{
	a_listopt o;
	strlist *dirs = ra_multi(r, "DIR");
	int i, rc = 0;
	const char *to = ra_str(r, "TO");
	(void)al;
	memset(&o, 0, sizeof o);
	o.pat = ra_str(r, "PAT"); o.sub = ra_str(r, "SUB"); o.lformat = ra_str(r, "LFORMAT");
	o.keys = ra_sw(r, "KEYS"); o.dates = ra_sw(r, "DATES"); o.nodates = ra_sw(r, "NODATES");
	o.quick = ra_sw(r, "QUICK"); o.block = ra_sw(r, "BLOCK"); o.nohead = ra_sw(r, "NOHEAD");
	o.files = ra_sw(r, "FILES"); o.dirs = ra_sw(r, "DIRS"); o.all = ra_sw(r, "ALL");
	if (ra_str(r, "SINCE") && (o.since = a_arg_date(ra_str(r, "SINCE"))) == (time_t)-1) { fprintf(stderr, "LIST: bad date for SINCE\n"); return A_ERROR; }
	if (ra_str(r, "UPTO") && (o.upto = a_arg_date(ra_str(r, "UPTO"))) == (time_t)-1) { fprintf(stderr, "LIST: bad date for UPTO\n"); return A_ERROR; }
	if (o.upto) o.upto += 86399;
	o.out = stdout;
	if (to) {
		char *h = a_path_or_fault(to, "LIST");
		if (!h || !(o.out = fopen(h, "w"))) { if (h) a_fault_errno("LIST"); free(h); return A_ERROR; }
		free(h);
	}
	if (!dirs || !dirs->n) {
		char d[400];
		a_cwd_display(d, sizeof d);
		rc = a_list_dir(&o, ".", d);
	}
	for (i = 0; dirs && i < dirs->n && rc != A_WARN; i++) {
		const char *a = dirs->v[i];
		if (a_is_pattern(a_file_part(a))) {
			/* "List #?.c": the matching entries of that directory */
			char dpart[400], *h;
			const char *fp = a_file_part(a);
			snprintf(dpart, sizeof dpart, "%.*s", (int)(fp - a), a);
			h = a_path(dpart);
			if (!h) { a_fault(a, 218); rc = A_ERROR; continue; }
			o.pat = fp;
			{
				char disp[400];
				if (dpart[0]) snprintf(disp, sizeof disp, "%s", dpart); else a_cwd_display(disp, sizeof disp);
				rc = a_list_dir(&o, h, disp);
			}
			free(h);
			o.pat = ra_str(r, "PAT");
		} else {
			char *h = a_path_or_fault(a, "LIST");
			if (!h) { rc = A_ERROR; continue; }
			if (a_is_dir(h)) rc = a_list_dir(&o, h, a);
			else if (a_exists(h)) {
				char dpart[400];
				const char *fp = a_file_part(h);
				snprintf(dpart, sizeof dpart, "%.*s", (int)(fp - h), h);
				a_list_entry(&o, dpart[0] ? dpart : ".", a, fp);
			} else { fprintf(stderr, "Can't examine \"%s\": %s\n", a, a_fault_text(205)); a_result2 = 205; rc = A_ERROR; }
			free(h);
		}
	}
	if (!o.nohead && !o.lformat && !o.quick && (o.nfiles || o.ndirs))
		fprintf(o.out, "%ld file%s - %ld director%s - %ld block%s used\n",
		        o.nfiles, o.nfiles == 1 ? "" : "s", o.ndirs, o.ndirs == 1 ? "y" : "ies", o.blocks, o.blocks == 1 ? "" : "s");
	else if (!o.nohead && !o.lformat && !o.quick && rc == 0) fprintf(o.out, "No information for \"%s\"\n", dirs && dirs->n ? dirs->v[0] : "");
	if (o.out != stdout) fclose(o.out);
	return rc;
}

/* ---------------------------------------------------------------- */
/* DIR                                                               */
/* ---------------------------------------------------------------- */
static int a_dir_inter(const char *host, const char *disp, int depth);
static int c_type_file(const char *host, const char *name, FILE *out, int hex, int number);

static int a_dir_show(const char *host, int indent, int all, int files, int dirs)
{
	strlist names, fl;
	int i, col = 0;
	if (a_read_dir(host, &names) < 0) { a_fault_errno("DIR"); return A_ERROR; }
	linit(&fl);
	for (i = 0; i < names.n; i++) {
		char *full = a_join(host, names.v[i]);
		if (a_break()) { free(full); lfree(&names); lfree(&fl); return A_WARN; }
		if (a_is_dir(full)) {
			if (!files) printf("%*s     %s (dir)\n", indent, "", names.v[i]);
			if (all && a_dir_show(full, indent + 5, all, files, dirs) == A_WARN) {
				free(full); lfree(&names); lfree(&fl);
				return A_WARN;
			}
		} else ladd(&fl, xstrdup(names.v[i]));
		free(full);
	}
	if (!dirs) {
		for (i = 0; i < fl.n; i++) {
			if (col == 0) printf("%*s  %-32s", indent, "", fl.v[i]);
			else printf("  %s\n", fl.v[i]);
			col = !col;
		}
		if (col) printf("\n");
	}
	lfree(&names);
	lfree(&fl);
	return 0;
}

static int c_dir(rargs *r, const char *al)
{
	const char *d = ra_str(r, "DIR"), *opt = ra_str(r, "OPT");
	int all = ra_sw(r, "ALL"), dirs = ra_sw(r, "DIRS"), files = ra_sw(r, "FILES"), inter = ra_sw(r, "INTER");
	char *h, disp[400];
	int rc;
	(void)al;
	if (opt) {
		if (strchr(opt, 'a') || strchr(opt, 'A')) all = 1;
		if (strchr(opt, 'd') || strchr(opt, 'D')) dirs = 1;
		if (strchr(opt, 'f') || strchr(opt, 'F')) files = 1;
		if (strchr(opt, 'i') || strchr(opt, 'I')) inter = 1;
	}
	if (d && a_is_pattern(a_file_part(d))) {
		strlist m;
		int i;
		linit(&m);
		a_expand_pattern(d, &m);
		for (i = 0; i < m.n; i++) printf("  %s%s\n", a_file_part(m.v[i]), (h = a_path(m.v[i])) && a_is_dir(h) ? " (dir)" : ""), free(h);
		lfree(&m);
		return 0;
	}
	h = a_path_or_fault(d ? d : "", "DIR");
	if (!h) return A_ERROR;
	if (!a_is_dir(h)) {
		fprintf(stderr, "Can't examine \"%s\": %s\n", d ? d : "", a_fault_text(a_exists(h) ? 212 : 205));
		free(h);
		return A_ERROR;
	}
	if (d) snprintf(disp, sizeof disp, "%s", d); else a_cwd_display(disp, sizeof disp);
	rc = inter ? a_dir_inter(h, disp, 0) : a_dir_show(h, 0, all, files, dirs);
	free(h);
	return rc;
}

/* DIR INTER: step through the entries */
static int a_dir_inter(const char *host, const char *disp, int depth)
{
	strlist names;
	int i;
	if (a_read_dir(host, &names) < 0) { a_fault_errno("DIR"); return A_ERROR; }
	for (i = 0; i < names.n; i++) {
		char *full = a_join(host, names.v[i]), ans[200];
		int isdir = a_is_dir(full);
		for (;;) {
			printf("%*s%s%s ? ", depth * 3, "", names.v[i], isdir ? " (dir)" : "");
			fflush(stdout);
			if (a_read_answer(ans, sizeof ans) < 0 || got_int) { free(full); lfree(&names); return A_WARN; }
			if (!ans[0]) break;
			if (a_eq(ans, "Q")) { free(full); lfree(&names); return A_WARN; }
			if (a_eq(ans, "B")) { free(full); lfree(&names); return 0; }
			if (a_eq(ans, "E") && isdir) {
				char *d2 = a_strcat3(disp, "/", names.v[i]);
				int rc = a_dir_inter(full, d2, depth + 1);
				free(d2);
				if (rc == A_WARN) { free(full); lfree(&names); return rc; }
				break;
			}
			if (a_eq(ans, "DEL") || a_eq(ans, "DELETE")) {
				if ((isdir ? rmdir(full) : unlink(full)) < 0) a_fault_errno(names.v[i]);
				else printf("%s  Deleted\n", names.v[i]);
				break;
			}
			if (a_eq(ans, "T") && !isdir) { c_type_file(full, names.v[i], stdout, 0, 0); break; }
			if (a_eq(ans, "C") || !strncasecmp(ans, "COM", 3)) {
				char cmd[300];
				printf("Command ? ");
				fflush(stdout);
				a_read_answer(cmd, sizeof cmd);
				if (cmd[0]) a_execute_line(cmd, 0);
				continue;
			}
			printf("Return = next, E = enter dir, B = back, DEL = delete, T = type,\n"
			       "C = run a command, Q = quit\n");
		}
		free(full);
	}
	lfree(&names);
	return 0;
}

/* ---------------------------------------------------------------- */
/* COPY / MOVE / DELETE / RENAME / MAKEDIR / MAKELINK / JOIN          */
/* ---------------------------------------------------------------- */
typedef struct { int quiet, dates, nopro, com, all, buf; } a_copyopt;

static int a_copy_data(const char *src, const char *dst, a_copyopt *o)
{
	int in, out, n, rc = 0, bufsz = o->buf > 0 ? o->buf * 512 : 32768;
	char *buf;
	struct stat st;
	if (stat(src, &st) < 0) return -1;
	if ((in = open(src, O_RDONLY)) < 0) return -1;
	if ((out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0) { int e = errno; close(in); errno = e; return -1; }
	buf = xmalloc(bufsz);
	while ((n = read(in, buf, bufsz)) > 0) {
		if (write(out, buf, n) != n) { rc = -1; break; }
		if (got_int) { rc = -2; break; }
	}
	if (n < 0) rc = -1;
	free(buf);
	close(in);
	if (close(out) < 0) rc = -1;
	if (rc) { int e = errno; unlink(dst); errno = e; return rc; }
	if (!o->nopro) chmod(dst, st.st_mode & 07777);
	if (o->dates) {
		struct utimbuf ut;
		ut.actime = st.st_atime;
		ut.modtime = st.st_mtime;
		utime(dst, &ut);
	}
	if (o->com) {
		char note[256];
		if (a_get_note(src, note, sizeof note)) a_set_note(dst, note);
	}
	return 0;
}

static int a_copy_tree(const char *src, const char *dst, const char *name, a_copyopt *o, int depth)
{
	if (a_is_dir(src)) {
		strlist names;
		int i, rc = 0;
		if (!a_is_dir(dst) && mkdir(dst, 0777) < 0) {
			fprintf(stderr, "Can't create directory %s: %s\n", dst, a_fault_text(a_errno_code(errno)));
			return A_ERROR;
		}
		if (!o->quiet && depth > 0) printf("%*s%s (Dir)\n", depth * 3, "", name);
		if (a_read_dir(src, &names) < 0) return A_ERROR;
		for (i = 0; i < names.n && rc != A_WARN; i++) {
			char *s2 = a_join(src, names.v[i]), *d2 = a_join(dst, names.v[i]);
			if (!a_is_dir(s2) || o->all) {
				int r2 = a_copy_tree(s2, d2, names.v[i], o, depth + 1);
				if (r2 > rc) rc = r2;
			}
			free(s2); free(d2);
		}
		lfree(&names);
		return rc;
	}
	{
		int r = a_copy_data(src, dst, o);
		if (r == -2) { a_break(); return A_WARN; }
		if (r < 0) {
			fprintf(stderr, "%*s%s: Not copied - %s\n", depth * 3, "", name, a_fault_text(a_errno_code(errno)));
			a_result2 = a_errno_code(errno);
			return A_ERROR;
		}
		if (!o->quiet) printf("%*s%s..copied\n", depth * 3, "", name);
		fflush(stdout);
	}
	return 0;
}

static int c_copy(rargs *r, const char *al)
{
	strlist src;
	a_copyopt o;
	char *to;
	int i, rc = 0, todir;
	(void)al;
	memset(&o, 0, sizeof o);
	o.quiet = ra_sw(r, "QUIET");
	o.dates = ra_sw(r, "DATES") || ra_sw(r, "CLONE");
	o.com = ra_sw(r, "COM") || ra_sw(r, "CLONE");
	o.nopro = ra_sw(r, "NOPRO");
	o.all = ra_sw(r, "ALL");
	o.buf = (int)ra_num(r, "BUF", 0);
	a_expand_all(ra_multi(r, "FROM"), &src, "COPY");
	if (!src.n) {
		/* "COPY TO x": nothing given */
		if (!ra_multi(r, "FROM")->n) fprintf(stderr, "COPY: %s\n", a_fault_text(116));
		lfree(&src);
		return A_ERROR;
	}
	to = a_path_or_fault(ra_str(r, "TO"), "COPY");
	if (!to) { lfree(&src); return A_ERROR; }
	todir = a_is_dir(to) || src.n > 1;
	if (src.n > 1 && !a_is_dir(to)) {
		if (mkdir(to, 0777) < 0) {
			fprintf(stderr, "COPY: destination \"%s\" is not a directory\n", ra_str(r, "TO"));
			free(to); lfree(&src);
			return A_ERROR;
		}
	}
	for (i = 0; i < src.n && rc != A_WARN; i++) {
		char *s = a_path_or_fault(src.v[i], "COPY"), *d;
		int r2;
		if (!s) { rc = A_ERROR; continue; }
		if (!a_exists(s)) {
			fprintf(stderr, "COPY: can't find %s\n", src.v[i]);
			a_result2 = 205;
			free(s);
			rc = A_ERROR;
			continue;
		}
		if (a_is_dir(s)) {
			/* a directory: its contents go into TO (created if needed) */
			d = xstrdup(to);
			r2 = a_copy_tree(s, d, src.v[i], &o, 0);
		} else {
			int q = o.quiet;
			d = todir ? a_join(to, a_file_part(s)) : xstrdup(to);
			if (src.n == 1) o.quiet = 1;          /* one file: copied silently, as on the MeagRE */
			r2 = a_copy_tree(s, d, a_file_part(src.v[i]), &o, 0);
			o.quiet = q;
		}
		if (r2 > rc) rc = r2;
		free(s);
		free(d);
	}
	free(to);
	lfree(&src);
	return rc;
}

static int a_delete(const char *host, const char *disp, int all, int quiet, int force, int depth)
{
	struct stat st;
	int rc = 0;
	if (lstat(host, &st) < 0) {
		fprintf(stderr, "%s  Not Deleted - %s\n", disp, a_fault_text(205));
		a_result2 = 205;
		return A_WARN;
	}
	if (a_break()) return A_FAIL;
	if (S_ISDIR(st.st_mode) && all) {
		strlist names;
		int i;
		if (a_read_dir(host, &names) == 0) {
			char *np = a_join(host, NOTE_FILE);
			for (i = 0; i < names.n && rc != A_FAIL; i++) {
				char *h2 = a_join(host, names.v[i]), *d2 = a_strcat3(disp, "/", names.v[i]);
				int r2 = a_delete(h2, d2, all, quiet, force, depth + 1);
				if (r2 > rc) rc = r2;
				free(h2); free(d2);
			}
			unlink(np);
			free(np);
			lfree(&names);
		}
		if (rc == A_FAIL) return rc;
	}
	if (force) chmod(host, st.st_mode | S_IWUSR);
	if ((S_ISDIR(st.st_mode) ? rmdir(host) : unlink(host)) < 0) {
		long c = a_errno_code(errno);
		if (S_ISDIR(st.st_mode) && (errno == EEXIST || errno == ENOTEMPTY || errno == EACCES)) {
			char *np = a_join(host, NOTE_FILE);
			if (a_exists(np) && unlink(np) == 0 && rmdir(host) == 0) { free(np); goto ok; }
			free(np);
			if (errno == EEXIST || errno == ENOTEMPTY) c = 216;
		}
		fprintf(stderr, "%s  Not Deleted - %s\n", disp, a_fault_text(c));
		a_result2 = c;
		return A_WARN;
	}
ok:
	a_set_note(host, 0);
	if (!quiet) printf("%s  Deleted\n", disp);
	fflush(stdout);
	return rc;
}

static int c_delete(rargs *r, const char *al)
{
	strlist f;
	int i, rc = 0;
	(void)al;
	a_expand_all(ra_multi(r, "FILE"), &f, "DELETE");
	if (!f.n) { lfree(&f); a_result2 = 205; return A_WARN; }
	for (i = 0; i < f.n; i++) {
		char *h = a_path_or_fault(f.v[i], "DELETE");
		int r2;
		if (!h) { rc = A_ERROR; continue; }
		r2 = a_delete(h, f.v[i], ra_sw(r, "ALL"), ra_sw(r, "QUIET"), ra_sw(r, "FORCE"), 0);
		free(h);
		if (r2 > rc) rc = r2;
		if (rc == A_FAIL) break;
	}
	lfree(&f);
	return rc == A_FAIL ? A_WARN : rc;
}

static int a_move_one(const char *s, const char *d, const char *disp, int quiet, int copy_ok)
{
	if (rename(s, d) == 0) {
		char note[256];
		if (a_get_note(s, note, sizeof note)) { a_set_note(d, note); a_set_note(s, 0); }
		if (copy_ok && !quiet) printf("%s..moved\n", disp);
		return 0;
	}
	if (errno == EXDEV && copy_ok) {
		a_copyopt o;
		memset(&o, 0, sizeof o);
		o.quiet = 1; o.dates = 1; o.com = 1; o.all = 1;
		if (a_copy_tree(s, d, disp, &o, 0) == 0 && a_delete(s, disp, 1, 1, 0, 0) == 0) {
			if (!quiet) printf("%s..moved\n", disp);
			return 0;
		}
		return A_ERROR;
	}
	fprintf(stderr, "Can't rename %s as %s: %s\n", disp, d, a_fault_text(a_errno_code(errno)));
	a_result2 = a_errno_code(errno);
	return A_ERROR;
}

static int a_rename_cmd(rargs *r, const char *cmd, int is_move)
{
	strlist src;
	char *to;
	int i, rc = 0, todir;
	a_expand_all(ra_multi(r, "FROM"), &src, cmd);
	if (!src.n) { lfree(&src); return A_ERROR; }
	to = a_path_or_fault(ra_str(r, "TO"), cmd);
	if (!to) { lfree(&src); return A_ERROR; }
	todir = a_is_dir(to);
	if (src.n > 1 && !todir) {
		fprintf(stderr, "%s: destination must be a directory\n", cmd);
		free(to); lfree(&src);
		return A_ERROR;
	}
	for (i = 0; i < src.n; i++) {
		char *s = a_path_or_fault(src.v[i], cmd), *d;
		int r2;
		if (!s) { rc = A_ERROR; continue; }
		/* a directory renamed onto a new name is a rename, not a move into */
		d = todir && !(src.n == 1 && !is_move && a_is_dir(s) && !a_exists(to)) ? a_join(to, a_file_part(s)) : xstrdup(to);
		r2 = a_move_one(s, d, src.v[i], ra_sw(r, "QUIET"), is_move);
		if (r2 > rc) rc = r2;
		free(s); free(d);
	}
	free(to);
	lfree(&src);
	return rc;
}

static int c_rename(rargs *r, const char *al) { (void)al; return a_rename_cmd(r, "RENAME", 0); }
static int c_move(rargs *r, const char *al) { (void)al; return a_rename_cmd(r, "MOVE", 1); }

static int a_mkdir_all(char *h)
{
	char *p;
	for (p = h + 1; *p; p++) {
		if (*p == '/' && p[-1] != ':') {
			*p = 0;
			if (!a_is_dir(h)) mkdir(h, 0777);
			*p = '/';
		}
	}
	return mkdir(h, 0777);
}

static int c_makedir(rargs *r, const char *al)
{
	strlist *m = ra_multi(r, "NAME");
	int i, rc = 0;
	(void)al;
	for (i = 0; i < m->n; i++) {
		char *h = a_path_or_fault(m->v[i], "MAKEDIR");
		int e;
		if (!h) { rc = A_ERROR; continue; }
		e = ra_sw(r, "ALL") ? a_mkdir_all(h) : mkdir(h, 0777);
		if (e < 0) {
			fprintf(stderr, "Can't create directory %s: %s\n", m->v[i], a_fault_text(a_errno_code(errno)));
			a_result2 = a_errno_code(errno);
			rc = A_ERROR;
		}
		free(h);
	}
	return rc;
}

static int c_makelink(rargs *r, const char *al)
{
	char *from = a_path_or_fault(ra_str(r, "FROM"), "MAKELINK"), *to = a_path_or_fault(ra_str(r, "TO"), "MAKELINK");
	int e;
	(void)al;
	if (!from || !to) { free(from); free(to); return A_ERROR; }
	if (ra_sw(r, "HARD")) {
		if (a_is_dir(to) && !ra_sw(r, "FORCE")) {
			fprintf(stderr, "MAKELINK: hard links to directories need FORCE\n");
			free(from); free(to);
			return A_ERROR;
		}
		e = link(to, from);
	} else e = symlink(ra_str(r, "TO")[0] && !strchr(ra_str(r, "TO"), ':') ? ra_str(r, "TO") : to, from);
	if (e < 0) {
		fprintf(stderr, "MAKELINK: can't create link %s: %s%s\n", ra_str(r, "FROM"), a_fault_text(a_errno_code(errno)),
		        (errno == EINVAL || errno == ENOSYS || errno == EPERM) ? " (TOS drives have no links; use a MiNT file system)" : "");
		a_result2 = a_errno_code(errno);
		free(from); free(to);
		return A_ERROR;
	}
	free(from); free(to);
	return 0;
}

static int c_join(rargs *r, const char *al)
{
	strlist f;
	char *as = a_path_or_fault(ra_str(r, "AS"), "JOIN");
	int i, out, rc = 0;
	(void)al;
	if (!as) return A_ERROR;
	a_expand_all(ra_multi(r, "FILE"), &f, "JOIN");
	for (i = 0; i < f.n; i++) {
		char *h = a_path(f.v[i]);
		if (h && !strcmp(h, as)) {
			fprintf(stderr, "JOIN: destination %s is also one of the files\n", ra_str(r, "AS"));
			free(h); free(as); lfree(&f);
			return A_ERROR;
		}
		free(h);
	}
	if ((out = open(as, O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0) { a_fault_errno("JOIN"); free(as); lfree(&f); return A_ERROR; }
	for (i = 0; i < f.n && !rc; i++) {
		char *h = a_path(f.v[i]), buf[4096];
		int in, n;
		if (!h || (in = open(h, O_RDONLY)) < 0) { fprintf(stderr, "JOIN: can't open %s\n", f.v[i]); rc = A_ERROR; free(h); break; }
		while ((n = read(in, buf, sizeof buf)) > 0) write(out, buf, n);
		close(in);
		free(h);
		if (a_break()) rc = A_WARN;
	}
	close(out);
	if (rc) unlink(as);
	free(as);
	lfree(&f);
	return rc;
}

/* ---------------------------------------------------------------- */
/* TYPE / SEARCH / SORT / COUNTLINES / CUT / FILESIZE / TEE          */
/* ---------------------------------------------------------------- */
static int c_type_file(const char *host, const char *name, FILE *out, int hex, int number)
{
	FILE *f = fopen(host, "rb");
	int c, line = 1, bol = 1;
	if (!f) { fprintf(stderr, "TYPE: can't open %s: %s\n", name, a_fault_text(a_errno_code(errno))); return A_ERROR; }
	if (hex) {
		unsigned char b[16];
		long off = 0;
		int n, i;
		while ((n = fread(b, 1, 16, f)) > 0) {
			fprintf(out, "%04lX: ", off);
			for (i = 0; i < 16; i++) {
				if (i < n) fprintf(out, "%02X", b[i]); else fputs("  ", out);
				if ((i & 3) == 3) fputc(' ', out);
			}
			fputc(' ', out);
			for (i = 0; i < n; i++) fputc(b[i] >= 32 && b[i] < 127 ? b[i] : '.', out);
			fputc('\n', out);
			off += n;
			if (a_break()) { fclose(f); return A_WARN; }
		}
	} else {
		while ((c = getc(f)) != EOF) {
			if (bol && number) { fprintf(out, "%5d ", line); bol = 0; }
			fputc(c, out);
			if (c == '\n') {
				line++;
				bol = 1;
				if (got_int) { fclose(f); a_break(); return A_WARN; }
			}
		}
	}
	fclose(f);
	fflush(out);
	return 0;
}

static int c_type(rargs *r, const char *al)
{
	strlist f;
	FILE *out = stdout;
	const char *opt = ra_str(r, "OPT"), *to = ra_str(r, "TO");
	int hex = ra_sw(r, "HEX") || (opt && strchr("hH", opt[0])), num = ra_sw(r, "NUMBER") || (opt && strchr("nN", opt[0]));
	int i, rc = 0;
	(void)al;
	a_expand_all(ra_multi(r, "FROM"), &f, "TYPE");
	if (to) {
		char *h = a_path_or_fault(to, "TYPE");
		if (!h || !(out = fopen(h, "w"))) { if (h) a_fault_errno("TYPE"); free(h); lfree(&f); return A_ERROR; }
		free(h);
	}
	for (i = 0; i < f.n && rc != A_WARN; i++) {
		char *h = a_path_or_fault(f.v[i], "TYPE");
		if (!h) { rc = A_ERROR; continue; }
		if (a_is_dir(h)) { fprintf(stderr, "TYPE: %s is a directory\n", f.v[i]); rc = A_ERROR; }
		else {
			int r2 = c_type_file(h, f.v[i], out, hex, num);
			if (r2 > rc) rc = r2;
		}
		free(h);
	}
	if (out != stdout) fclose(out);
	lfree(&f);
	return rc;
}

static int a_contains(const char *line, const char *what, int pattern)
{
	if (pattern) {
		char pat[600];
		snprintf(pat, sizeof pat, "#?%s#?", what);
		return a_match(pat, line);
	} else {
		size_t lw = strlen(what);
		for (; *line; line++) if (!strncasecmp(line, what, lw)) return 1;
		return lw == 0;
	}
}

typedef struct { const char *what; int nonum, quiet, quick, file, pattern, all, found; } a_searchopt;

static int a_search_file(a_searchopt *o, const char *host, const char *disp)
{
	FILE *f;
	char line[1024];
	int n = 0, shown = 0;
	if (o->file) {
		if (a_contains(a_file_part(host), o->what, o->pattern)) { printf("  %s\n", disp); o->found = 1; }
		return 0;
	}
	if (!(f = fopen(host, "r"))) return 0;
	if (!o->quiet && !o->quick) { printf("%s\n", disp); shown = 1; }
	while (fgets(line, sizeof line, f)) {
		char *e = line + strlen(line);
		n++;
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		if (a_contains(line, o->what, o->pattern)) {
			o->found = 1;
			if (!shown) { printf("%s\n", disp); shown = 1; }
			if (o->quiet) break;
			if (o->nonum) printf("%s\n", line);
			else printf("%6d %s\n", n, line);
		}
		if (got_int) break;
	}
	fclose(f);
	return 0;
}

static int a_search_dir(a_searchopt *o, const char *host, const char *disp, int depth)
{
	strlist names;
	int i;
	if (a_read_dir(host, &names) < 0) return A_ERROR;
	for (i = 0; i < names.n; i++) {
		char *h = a_join(host, names.v[i]), *d = disp[0] ? a_strcat3(disp, "/", names.v[i]) : xstrdup(names.v[i]);
		if (a_break()) { free(h); free(d); lfree(&names); return A_WARN; }
		if (a_is_dir(h)) {
			if (o->file && a_contains(names.v[i], o->what, o->pattern)) { printf("  %s (dir)\n", d); o->found = 1; }
			if (o->all && a_search_dir(o, h, d, depth + 1) == A_WARN) { free(h); free(d); lfree(&names); return A_WARN; }
		} else a_search_file(o, h, d);
		free(h); free(d);
	}
	lfree(&names);
	return 0;
}

static int c_search(rargs *r, const char *al)
{
	a_searchopt o;
	strlist f;
	int i, rc = 0;
	(void)al;
	memset(&o, 0, sizeof o);
	o.what = ra_str(r, "SEARCH");
	o.nonum = ra_sw(r, "NONUM"); o.quiet = ra_sw(r, "QUIET"); o.quick = ra_sw(r, "QUICK");
	o.file = ra_sw(r, "FILE"); o.pattern = ra_sw(r, "PATTERN"); o.all = ra_sw(r, "ALL");
	a_expand_all(ra_multi(r, "FROM"), &f, "SEARCH");
	if (!f.n) rc = a_search_dir(&o, ".", "", 0);
	for (i = 0; i < f.n && rc != A_WARN; i++) {
		char *h = a_path(f.v[i]);
		if (!h) continue;
		if (a_is_dir(h)) rc = a_search_dir(&o, h, f.v[i], 0);
		else a_search_file(&o, h, f.v[i]);
		free(h);
	}
	lfree(&f);
	if (rc == A_WARN) return rc;
	return o.found ? 0 : A_WARN;
}

static int a_sort_col, a_sort_case, a_sort_num;
static int a_sort_cmp(const void *a, const void *b)
{
	const char *x = *(char * const *)a, *y = *(char * const *)b;
	int lx = strlen(x), ly = strlen(y);
	x += a_sort_col < lx ? a_sort_col : lx;
	y += a_sort_col < ly ? a_sort_col : ly;
	if (a_sort_num) {
		long nx = strtol(x, 0, 10), ny = strtol(y, 0, 10);
		if (nx != ny) return nx < ny ? -1 : 1;
	}
	return a_sort_case ? strcmp(x, y) : strcasecmp(x, y);
}

static int c_sort(rargs *r, const char *al)
{
	char *from = a_path_or_fault(ra_str(r, "FROM"), "SORT"), *to = a_path_or_fault(ra_str(r, "TO"), "SORT");
	FILE *f;
	strlist lines;
	char buf[2048];
	int i;
	(void)al;
	if (!from || !to) { free(from); free(to); return A_ERROR; }
	if (!(f = fopen(from, "r"))) { fprintf(stderr, "SORT: can't open %s\n", ra_str(r, "FROM")); free(from); free(to); return A_ERROR; }
	linit(&lines);
	while (fgets(buf, sizeof buf, f)) {
		char *e = buf + strlen(buf);
		while (e > buf && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		ladd(&lines, xstrdup(buf));
	}
	fclose(f);
	a_sort_col = (int)ra_num(r, "COLSTART", 1) - 1;
	if (a_sort_col < 0) a_sort_col = 0;
	a_sort_case = ra_sw(r, "CASE");
	a_sort_num = ra_sw(r, "NUMERIC");
	qsort(lines.v, lines.n, sizeof(char *), a_sort_cmp);
	if (!(f = fopen(to, "w"))) { a_fault_errno("SORT"); lfree(&lines); free(from); free(to); return A_ERROR; }
	for (i = 0; i < lines.n; i++) fprintf(f, "%s\n", lines.v[i]);
	fclose(f);
	lfree(&lines);
	free(from); free(to);
	return 0;
}

static int c_countlines(rargs *r, const char *al)
{
	strlist f;
	int i, rc = 0;
	(void)al;
	a_expand_all(ra_multi(r, "NAME"), &f, "COUNTLINES");
	for (i = 0; i < f.n; i++) {
		char *h = a_path(f.v[i]);
		FILE *fp = h ? fopen(h, "r") : 0;
		long n = 0;
		int c, last = '\n';
		free(h);
		if (!fp) { fprintf(stderr, "COUNTLINES: can't open %s\n", f.v[i]); rc = A_ERROR; continue; }
		while ((c = getc(fp)) != EOF) { if (c == '\n') n++; last = c; }
		if (last != '\n') n++;
		fclose(fp);
		if (f.n == 1) printf("%ld\n", n); else printf("%-30s %ld\n", f.v[i], n);
	}
	lfree(&f);
	return rc;
}

/* "n", "n-m", "n-", "-m" (1-based, inclusive) */
static void a_range(const char *s, int *a, int *b)
{
	const char *d = strchr(s, '-');
	*a = 1; *b = 1 << 30;
	if (!d) { *a = *b = atoi(s); return; }
	if (d > s) *a = atoi(s);
	if (d[1]) *b = atoi(d + 1);
}

static int c_cut(rargs *r, const char *al)
{
	const char *s = ra_str(r, "STRING"), *c = ra_str(r, "CHAR"), *w = ra_str(r, "WORD"), *sep = ra_str(r, "SEPARATOR");
	int a, b, i;
	(void)al;
	if (c) {
		int l = strlen(s);
		a_range(c, &a, &b);
		for (i = a - 1; i < b && i < l; i++) if (i >= 0) putchar(s[i]);
		putchar('\n');
	} else if (w) {
		char sc = sep && *sep ? sep[0] : ' ';
		int n = 1, first = 1;
		const char *p = s;
		a_range(w, &a, &b);
		while (1) {
			const char *e = strchr(p, sc);
			int len = e ? (int)(e - p) : (int)strlen(p);
			if (n >= a && n <= b) { if (!first) putchar(sc); printf("%.*s", len, p); first = 0; }
			if (!e) break;
			p = e + 1;
			n++;
		}
		putchar('\n');
	} else printf("%s\n", s);
	return 0;
}

static int c_filesize(rargs *r, const char *al)
{
	strlist f;
	int i, rc = 0;
	(void)al;
	a_expand_all(ra_multi(r, "FILE"), &f, "FILESIZE");
	for (i = 0; i < f.n; i++) {
		char *h = a_path(f.v[i]);
		struct stat st;
		if (!h || stat(h, &st) < 0) { fprintf(stderr, "FILESIZE: can't find %s\n", f.v[i]); rc = A_ERROR; }
		else if (f.n == 1) printf("%ld\n", (long)st.st_size);
		else printf("%-30s %ld\n", f.v[i], (long)st.st_size);
		free(h);
	}
	lfree(&f);
	return rc;
}

static int c_tee(rargs *r, const char *al)
{
	strlist *m = ra_multi(r, "FILE");
	FILE *fs[16];
	int nf = 0, i, n;
	char buf[1024];
	(void)al;
	for (i = 0; m && i < m->n && nf < 16; i++) {
		char *h = a_path_or_fault(m->v[i], "TEE");
		if (h && (fs[nf] = fopen(h, ra_sw(r, "APPEND") ? "a" : "w")) != 0) nf++;
		else if (h) a_fault_errno(m->v[i]);
		free(h);
	}
	while ((n = read(0, buf, sizeof buf)) > 0) {
		fwrite(buf, 1, n, stdout);
		fflush(stdout);
		for (i = 0; i < nf; i++) fwrite(buf, 1, n, fs[i]);
	}
	for (i = 0; i < nf; i++) fclose(fs[i]);
	return 0;
}

/* ---------------------------------------------------------------- */
/* MD5SUM                                                            */
/* ---------------------------------------------------------------- */
typedef struct { unsigned long a, b, c, d, len_lo, len_hi; unsigned char buf[64]; int n; } a_md5;

#define MD5_F(x, y, z) (((x) & (y)) | (~(x) & (z)))
#define MD5_G(x, y, z) (((x) & (z)) | ((y) & ~(z)))
#define MD5_H(x, y, z) ((x) ^ (y) ^ (z))
#define MD5_I(x, y, z) ((y) ^ ((x) | ~(z)))
#define ROL32(v, s) ((((v) << (s)) | (((v) & 0xffffffffUL) >> (32 - (s)))) & 0xffffffffUL)

static void a_md5_block(a_md5 *m, const unsigned char *p)
{
	static const unsigned long K[64] = {
		0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
		0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
		0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
		0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
		0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
		0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
		0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
		0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391 };
	static const int S[64] = { 7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22, 5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
		4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23, 6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21 };
	unsigned long X[16], a = m->a, b = m->b, c = m->c, d = m->d, f, t;
	int i, g;
	for (i = 0; i < 16; i++) X[i] = p[i * 4] | ((unsigned long)p[i * 4 + 1] << 8) | ((unsigned long)p[i * 4 + 2] << 16) | ((unsigned long)p[i * 4 + 3] << 24);
	for (i = 0; i < 64; i++) {
		if (i < 16) { f = MD5_F(b, c, d); g = i; }
		else if (i < 32) { f = MD5_G(b, c, d); g = (5 * i + 1) & 15; }
		else if (i < 48) { f = MD5_H(b, c, d); g = (3 * i + 5) & 15; }
		else { f = MD5_I(b, c, d); g = (7 * i) & 15; }
		t = d; d = c; c = b;
		b = (b + ROL32((a + f + K[i] + X[g]) & 0xffffffffUL, S[i])) & 0xffffffffUL;
		a = t;
	}
	m->a = (m->a + a) & 0xffffffffUL; m->b = (m->b + b) & 0xffffffffUL;
	m->c = (m->c + c) & 0xffffffffUL; m->d = (m->d + d) & 0xffffffffUL;
}

static void a_md5_init(a_md5 *m) { memset(m, 0, sizeof *m); m->a = 0x67452301; m->b = 0xefcdab89; m->c = 0x98badcfe; m->d = 0x10325476; }

static void a_md5_add(a_md5 *m, const unsigned char *p, long n)
{
	while (n-- > 0) {
		m->buf[m->n++] = *p++;
		m->len_lo = (m->len_lo + 8) & 0xffffffffUL;
		if (m->len_lo == 0) m->len_hi++;
		if (m->n == 64) { a_md5_block(m, m->buf); m->n = 0; }
	}
}

static void a_md5_done(a_md5 *m, char *hex)
{
	unsigned long lo = m->len_lo, hi = m->len_hi, v[4];
	unsigned char pad = 0x80, z = 0, len[8];
	int i;
	a_md5_add(m, &pad, 1);
	while (m->n != 56) a_md5_add(m, &z, 1);
	for (i = 0; i < 4; i++) { len[i] = (lo >> (8 * i)) & 0xff; len[i + 4] = (hi >> (8 * i)) & 0xff; }
	for (i = 0; i < 8; i++) { m->buf[m->n++] = len[i]; }
	a_md5_block(m, m->buf);
	v[0] = m->a; v[1] = m->b; v[2] = m->c; v[3] = m->d;
	for (i = 0; i < 16; i++) sprintf(hex + i * 2, "%02x", (unsigned)((v[i / 4] >> (8 * (i % 4))) & 0xff));
}

static int c_md5sum(rargs *r, const char *al)
{
	strlist f;
	int i, rc = 0;
	(void)al;
	a_expand_all(ra_multi(r, "FILE"), &f, "MD5SUM");
	for (i = 0; i < f.n; i++) {
		char *h = a_path(f.v[i]), hex[40];
		unsigned char buf[4096];
		int fd = h ? open(h, O_RDONLY) : -1, n;
		a_md5 m;
		free(h);
		if (fd < 0) { fprintf(stderr, "MD5SUM: can't open %s\n", f.v[i]); rc = A_ERROR; continue; }
		a_md5_init(&m);
		while ((n = read(fd, buf, sizeof buf)) > 0) a_md5_add(&m, buf, n);
		close(fd);
		a_md5_done(&m, hex);
		printf("%s  %s\n", hex, f.v[i]);
	}
	lfree(&f);
	return rc;
}

/* ---------------------------------------------------------------- */
/* PROTECT / FILENOTE / SETDATE                                      */
/* ---------------------------------------------------------------- */
static int a_protect_one(const char *host, const char *disp, const char *flags, int add, int sub, int quiet)
{
	struct stat st;
	char cur[10];
	int want[8], i;
	const char *letters = "hsparwed", *p;
	mode_t m;
	if (stat(host, &st) < 0) { fprintf(stderr, "PROTECT: can't find %s\n", disp); return A_ERROR; }
	a_protstr(host, &st, cur);
	for (i = 0; i < 8; i++) want[i] = cur[i] != '-';
	p = flags ? flags : "";
	if (*p == '+') { add = 1; p++; }
	else if (*p == '-') { sub = 1; p++; }
	if (!add && !sub) for (i = 0; i < 8; i++) want[i] = 0;
	for (; *p; p++) {
		const char *l = strchr(letters, tolower((unsigned char)*p));
		if (!l) { fprintf(stderr, "PROTECT: invalid flag '%c'\n", *p); return A_ERROR; }
		want[l - letters] = !sub;
	}
	m = st.st_mode & 07777;
	m = want[4] ? (m | S_IRUSR) : (m & ~(S_IRUSR | S_IRGRP | S_IROTH));
	m = (want[5] || want[7]) ? (m | S_IWUSR) : (m & ~(S_IWUSR | S_IWGRP | S_IWOTH));
	if (S_ISREG(st.st_mode)) m = want[6] ? (m | S_IXUSR) : (m & ~(S_IXUSR | S_IXGRP | S_IXOTH));
	if (want[4]) m |= S_IRUSR;
	if (chmod(host, m) < 0) { a_fault_errno(disp); return A_ERROR; }
#ifdef __MINT__
	{
		long at = Fattrib(host, 0, 0);
		if (at >= 0) {
			at = want[0] ? (at | 0x02) : (at & ~0x02);
			at = want[3] ? (at | 0x20) : (at & ~0x20);
			Fattrib(host, 1, (short)(at & 0x27));
		}
	}
#endif
	if (!quiet && 0) printf("%s..done\n", disp);
	return 0;
}

static int a_walk(const char *host, const char *disp, int all, int (*fn)(const char *, const char *, void *), void *ctx)
{
	int rc = fn(host, disp, ctx);
	if (all && a_is_dir(host)) {
		strlist names;
		int i;
		if (a_read_dir(host, &names) == 0) {
			for (i = 0; i < names.n; i++) {
				char *h = a_join(host, names.v[i]), *d = a_strcat3(disp, "/", names.v[i]);
				int r2 = a_walk(h, d, all, fn, ctx);
				if (r2 > rc) rc = r2;
				free(h); free(d);
			}
			lfree(&names);
		}
	}
	return rc;
}

typedef struct { const char *flags; int add, sub, quiet, all; } a_protctx;
static int a_protect_cb(const char *h, const char *d, void *c)
{
	a_protctx *p = c;
	int rc = a_protect_one(h, d, p->flags, p->add, p->sub, p->quiet);
	if (!rc && p->all && !p->quiet) printf("%s..done\n", d);
	return rc;
}

static int c_protect(rargs *r, const char *al)
{
	strlist in, f;
	a_protctx p;
	int i, rc = 0;
	(void)al;
	linit(&in);
	ladd(&in, xstrdup(ra_str(r, "FILE")));
	a_expand_all(&in, &f, "PROTECT");
	lfree(&in);
	p.flags = ra_str(r, "FLAGS"); p.add = ra_sw(r, "ADD"); p.sub = ra_sw(r, "SUB");
	p.quiet = ra_sw(r, "QUIET"); p.all = ra_sw(r, "ALL");
	for (i = 0; i < f.n; i++) {
		char *h = a_path_or_fault(f.v[i], "PROTECT");
		int r2;
		if (!h) { rc = A_ERROR; continue; }
		r2 = a_walk(h, f.v[i], p.all, a_protect_cb, &p);
		if (r2 > rc) rc = r2;
		free(h);
	}
	lfree(&f);
	return rc;
}

typedef struct { const char *comment; int quiet, all; } a_notectx;
static int a_note_cb(const char *h, const char *d, void *c)
{
	a_notectx *n = c;
	if (n->comment && strlen(n->comment) > 79) { a_fault("FILENOTE", 220); return A_ERROR; }
	if (a_set_note(h, n->comment) < 0) { a_fault_errno(d); return A_ERROR; }
	if (n->all && !n->quiet) printf("%s..done\n", d);
	return 0;
}

static int c_filenote(rargs *r, const char *al)
{
	strlist in, f;
	a_notectx n;
	int i, rc = 0;
	(void)al;
	linit(&in);
	ladd(&in, xstrdup(ra_str(r, "FILE")));
	a_expand_all(&in, &f, "FILENOTE");
	lfree(&in);
	n.comment = ra_str(r, "COMMENT"); n.quiet = ra_sw(r, "QUIET"); n.all = ra_sw(r, "ALL");
	for (i = 0; i < f.n; i++) {
		char *h = a_path_or_fault(f.v[i], "FILENOTE");
		if (!h) { rc = A_ERROR; continue; }
		if (!a_exists(h)) { fprintf(stderr, "FILENOTE: can't find %s\n", f.v[i]); rc = A_ERROR; }
		else if (a_walk(h, f.v[i], n.all, a_note_cb, &n)) rc = A_ERROR;
		free(h);
	}
	lfree(&f);
	return rc;
}

typedef struct { time_t t; } a_datectx;
static int a_setdate_cb(const char *h, const char *d, void *c)
{
	struct utimbuf ut;
	ut.actime = ut.modtime = ((a_datectx *)c)->t;
	if (utime(h, &ut) < 0) { a_fault_errno(d); return A_ERROR; }
	return 0;
}

static int c_setdate(rargs *r, const char *al)
{
	strlist in, f;
	a_datectx dc;
	struct tm tm;
	time_t n = time(0);
	int i, rc = 0;
	(void)al;
	tm = *localtime(&n);
	if (ra_str(r, "DATE") && a_parse_date(ra_str(r, "DATE"), &tm) < 0) { fprintf(stderr, "SETDATE: invalid date\n"); return A_ERROR; }
	if (ra_str(r, "TIME") && a_parse_time(ra_str(r, "TIME"), &tm) < 0) { fprintf(stderr, "SETDATE: invalid time\n"); return A_ERROR; }
	tm.tm_isdst = -1;
	dc.t = mktime(&tm);
	linit(&in);
	ladd(&in, xstrdup(ra_str(r, "FILE")));
	a_expand_all(&in, &f, "SETDATE");
	lfree(&in);
	for (i = 0; i < f.n; i++) {
		char *h = a_path_or_fault(f.v[i], "SETDATE");
		if (!h) { rc = A_ERROR; continue; }
		if (a_walk(h, f.v[i], ra_sw(r, "ALL"), a_setdate_cb, &dc)) rc = A_ERROR;
		free(h);
	}
	lfree(&f);
	return rc;
}

/* ---------------------------------------------------------------- */
/* EVAL                                                              */
/* ---------------------------------------------------------------- */
static const char *a_ev_p;
static int a_ev_err;

static void a_ev_skip(void) { while (*a_ev_p == ' ') a_ev_p++; }
static long a_ev_or(void);

static long a_ev_atom(void)
{
	long v = 0;
	a_ev_skip();
	if (*a_ev_p == '(') {
		a_ev_p++;
		v = a_ev_or();
		a_ev_skip();
		if (*a_ev_p == ')') a_ev_p++; else a_ev_err = 1;
		return v;
	}
	if (*a_ev_p == '-') { a_ev_p++; return -a_ev_atom(); }
	if (*a_ev_p == '~') { a_ev_p++; return ~a_ev_atom(); }
	if (!strncasecmp(a_ev_p, "not", 3) && !isalnum((unsigned char)a_ev_p[3])) { a_ev_p += 3; return ~a_ev_atom(); }
	if (*a_ev_p == '\'' && a_ev_p[1]) { v = (unsigned char)a_ev_p[1]; a_ev_p += 2; return v; }
	if (*a_ev_p == '#' && (a_ev_p[1] == 'x' || a_ev_p[1] == 'X')) return strtol(a_ev_p + 2, (char **)&a_ev_p, 16);
	if (*a_ev_p == '#') return strtol(a_ev_p + 1, (char **)&a_ev_p, 8);
	if (*a_ev_p == '0' && (a_ev_p[1] == 'x' || a_ev_p[1] == 'X')) return strtol(a_ev_p + 2, (char **)&a_ev_p, 16);
	if (isdigit((unsigned char)*a_ev_p)) return strtol(a_ev_p, (char **)&a_ev_p, 10);
	a_ev_err = 1;
	return 0;
}

static int a_ev_op(const char *const *ops)
{
	int i;
	a_ev_skip();
	for (i = 0; ops[i]; i++) {
		size_t l = strlen(ops[i]);
		if (!strncasecmp(a_ev_p, ops[i], l) && (!isalpha((unsigned char)ops[i][0]) || !isalnum((unsigned char)a_ev_p[l]))) {
			a_ev_p += l;
			return i;
		}
	}
	return -1;
}

static long a_ev_mul(void)
{
	static const char *const ops[] = { "*", "/", "mod", "%", 0 };
	long v = a_ev_atom();
	int o;
	while ((o = a_ev_op(ops)) >= 0) {
		long w = a_ev_atom();
		if (o == 0) v *= w;
		else if (!w) { a_ev_err = 2; return 0; }
		else if (o == 1) v /= w;
		else v %= w;
	}
	return v;
}

static long a_ev_add(void)
{
	static const char *const ops[] = { "+", "-", 0 };
	long v = a_ev_mul();
	int o;
	while ((o = a_ev_op(ops)) >= 0) { long w = a_ev_mul(); v = o ? v - w : v + w; }
	return v;
}

static long a_ev_shift(void)
{
	static const char *const ops[] = { "<<", ">>", "lsh", "rsh", 0 };
	long v = a_ev_add();
	int o;
	while ((o = a_ev_op(ops)) >= 0) {
		long w = a_ev_add();
		v = (o == 0 || o == 2) ? (long)((unsigned long)v << w) : (long)((unsigned long)v >> w);
	}
	return v;
}

static long a_ev_or(void)
{
	static const char *const ops[] = { "&", "|", "xor", "eqv", "and", "or", 0 };
	long v = a_ev_shift();
	int o;
	while ((o = a_ev_op(ops)) >= 0) {
		long w = a_ev_shift();
		switch (o) {
		case 0: case 4: v &= w; break;
		case 1: case 5: v |= w; break;
		case 2: v ^= w; break;
		case 3: v = ~(v ^ w); break;
		}
	}
	return v;
}

static int c_eval(rargs *r, const char *al)
{
	str e;
	strlist *m = ra_multi(r, "VALUE2");
	const char *lf = ra_str(r, "LFORMAT"), *to = ra_str(r, "TO");
	long v;
	int i;
	FILE *out = stdout;
	(void)al;
	sinit(&e);
	sadds(&e, ra_str(r, "VALUE1"));
	if (ra_str(r, "OP")) { sadd(&e, ' '); sadds(&e, ra_str(r, "OP")); }
	for (i = 0; m && i < m->n; i++) { sadd(&e, ' '); sadds(&e, m->v[i]); }
	a_ev_p = e.s;
	a_ev_err = 0;
	v = a_ev_or();
	a_ev_skip();
	if (*a_ev_p) a_ev_err = 1;
	free(e.s);
	if (a_ev_err) { fprintf(stderr, a_ev_err == 2 ? "EVAL: division by zero\n" : "EVAL: syntax error in expression\n"); return A_ERROR; }
	if (to) {
		char *h = a_path_or_fault(to, "EVAL");
		if (!h || !(out = fopen(h, "w"))) { free(h); return A_ERROR; }
		free(h);
	}
	if (lf) {
		const char *p;
		for (p = lf; *p; p++) {
			if (*p == '*' && (p[1] == 'N' || p[1] == 'n')) { fputc('\n', out); p++; continue; }
			if (*p != '%' || !p[1]) { fputc(*p, out); continue; }
			switch (toupper((unsigned char)*++p)) {
			case 'N': fprintf(out, "%ld", v); break;
			case 'X': fprintf(out, "%lX", v); break;
			case 'O': fprintf(out, "%lo", v); break;
			case 'C': fputc((int)(v & 0xff), out); break;
			default: fputc(*p, out);
			}
		}
	} else fprintf(out, "%ld\n", v);
	if (out != stdout) fclose(out);
	return 0;
}

/* PATHPART DIR path | FILE path | ADD dir name */
static int c_pathpart(rargs *r, const char *al)
{
	strlist *m = ra_multi(r, "PATH");
	(void)al;
	if (ra_sw(r, "ADD")) {
		str o;
		int i;
		sinit(&o);
		for (i = 0; i < m->n; i++) {
			if (o.len && o.s[o.len - 1] != ':' && o.s[o.len - 1] != '/') sadd(&o, '/');
			if (strchr(m->v[i], ':')) { o.len = 0; o.s[0] = 0; }
			sadds(&o, m->v[i]);
		}
		printf("%s\n", o.s);
		free(o.s);
	} else if (ra_sw(r, "FILE")) printf("%s\n", a_file_part(m->v[0]));
	else {
		const char *fp = a_file_part(m->v[0]);
		int l = fp - m->v[0];
		if (l > 0 && m->v[0][l - 1] == '/' && (l < 2 || m->v[0][l - 2] != ':')) l--;
		printf("%.*s\n", l, m->v[0]);
	}
	return 0;
}

/* ---------------------------------------------------------------- */
/* WAIT / DATE / ED                                                  */
/* ---------------------------------------------------------------- */
static int a_sleep(long secs)
{
	while (secs-- > 0) {
		sleep(1);
		if (a_break()) return A_WARN;
	}
	return 0;
}

static int c_wait(rargs *r, const char *al)
{
	long n = ra_num(r, "TIME", 1);
	const char *until = ra_str(r, "UNTIL");
	(void)al;
	if (until) {
		struct tm tm;
		time_t now = time(0), t;
		tm = *localtime(&now);
		if (a_parse_time(until, &tm) < 0) { fprintf(stderr, "WAIT: time should be HH:MM\n"); return A_ERROR; }
		tm.tm_sec = 0;
		t = mktime(&tm);
		if (t <= now) t += 86400;
		return a_sleep((long)(t - now));
	}
	if (ra_sw(r, "MIN")) n *= 60;
	return a_sleep(n);
}

static int a_set_clock(struct tm *tm)
{
#ifdef __MINT__
	unsigned short d = ((tm->tm_year - 80) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday;
	unsigned short t = (tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec / 2);
	if (Tsetdate(d) < 0 || Tsettime(t) < 0) return -1;
	return 0;
#else
	(void)tm;
	errno = EPERM;
	return -1;
#endif
}

static int c_date(rargs *r, const char *al)
{
	const char *args[3];
	int i, have_date = 0, have_time = 0;
	struct tm tm;
	time_t n = time(0);
	const char *to = ra_str(r, "TO");
	(void)al;
	tm = *localtime(&n);
	args[0] = ra_str(r, "DAY"); args[1] = ra_str(r, "DATE"); args[2] = ra_str(r, "TIME");
	for (i = 0; i < 3; i++) {
		if (!args[i]) continue;
		if (strchr(args[i], ':')) {
			if (a_parse_time(args[i], &tm) < 0) { fprintf(stderr, "DATE: invalid time %s\n", args[i]); return A_ERROR; }
			have_time = 1;
		} else {
			if (a_parse_date(args[i], &tm) < 0) { fprintf(stderr, "DATE: invalid date %s\n", args[i]); return A_ERROR; }
			have_date = 1;
		}
	}
	if (have_date || have_time) {
		if (!have_time) { struct tm now = *localtime(&n); tm.tm_hour = now.tm_hour; tm.tm_min = now.tm_min; tm.tm_sec = now.tm_sec; }
		tm.tm_isdst = -1;
		mktime(&tm);
		if (a_set_clock(&tm) < 0) { fprintf(stderr, "DATE: can't set the clock: %s\n", a_fault_text(a_errno_code(errno))); return A_ERROR; }
		return 0;
	}
	{
		char date[16], tim[12];
		FILE *out = stdout;
		a_datestr(n, date, tim, 0);
		if (to) {
			char *h = a_path_or_fault(to, "DATE");
			if (!h || !(out = fopen(h, "w"))) { free(h); return A_ERROR; }
			free(h);
		}
		fprintf(out, "%s %s %s\n", a_wday[tm.tm_wday], date, tim);
		if (out != stdout) fclose(out);
	}
	return 0;
}

static char *a_unix_prog(const char *name);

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
