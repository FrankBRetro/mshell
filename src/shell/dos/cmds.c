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
/* DIR                                                                 */
/* ---------------------------------------------------------------- */
typedef struct {
	int wide, bare, sub, page, lower, all;
	char attrs[16];               /* /A:... */
	char order[16];               /* /O:... */
	long files, bytes, dirs;      /* totals of /S */
	int lines;
} d_dirop;

static const char *d_sortkey;

static int d_cmp_ext(const char *a, const char *b)
{
	const char *x = strrchr(a, '.'), *y = strrchr(b, '.');
	return strcasecmp(x ? x : "", y ? y : "");
}

static int d_entcmp(const void *pa, const void *pb)
{
	const d_ent *a = pa, *b = pb;
	const char *k;
	for (k = d_sortkey; *k; k++) {
		int rev = 0, r = 0;
		if (*k == '-') { rev = 1; k++; if (!*k) break; }
		switch (*k) {
		case 'N': r = strcasecmp(a->name, b->name); break;
		case 'E': r = d_cmp_ext(a->name, b->name); break;
		case 'S': r = (a->size > b->size) - (a->size < b->size); break;
		case 'D': {
			long da = ((long)a->y * 400 + a->mo * 32 + a->d) * 1440L + a->h * 60 + a->mi;
			long db = ((long)b->y * 400 + b->mo * 32 + b->d) * 1440L + b->h * 60 + b->mi;
			r = (da > db) - (da < db);
			break;
		}
		case 'G': r = ((b->attr & DA_DIR) != 0) - ((a->attr & DA_DIR) != 0); break;
		}
		if (r) return rev ? -r : r;
	}
	return strcasecmp(a->name, b->name);
}

/* does an entry pass /A:...? (default: not hidden or system) */
static int d_attr_ok(const d_dirop *o, int attr)
{
	const char *a = o->attrs;
	if (!o->all) return !(attr & (DA_HIDDEN | DA_SYSTEM));
	for (; *a; a++) {
		int neg = 0, bit = 0;
		if (*a == '-') { neg = 1; a++; if (!*a) break; }
		switch (*a) {
		case 'D': bit = DA_DIR; break;
		case 'H': bit = DA_HIDDEN; break;
		case 'S': bit = DA_SYSTEM; break;
		case 'R': bit = DA_RDONLY; break;
		case 'A': bit = DA_ARCH; break;
		}
		if (bit && (neg ? (attr & bit) != 0 : !(attr & bit))) return 0;
	}
	return 1;
}

static int d_dir_line(d_dirop *o)
{
	if (o->page && ++o->lines >= d_rows() - 1) {
		o->lines = 0;
		if (d_pause() < 0) return -1;
	}
	return got_int ? -1 : 0;
}

static void d_name83(const char *name, char *nm, char *ext)
{
	const char *dot = strrchr(name, '.');
	if (!dot || dot == name || !strcmp(name, "..")) { snprintf(nm, 64, "%s", name); ext[0] = 0; return; }
	snprintf(nm, 64, "%.*s", (int)(dot - name), name);
	snprintf(ext, 16, "%s", dot + 1);
}

static int d_dir_one(const char *dir, const char *pat, d_dirop *o, int top)
{
	d_list l;
	int i, shown = 0;
	long bytes = 0, nfiles = 0;
	char shown_dir[400], c[24];
	memset(&l, 0, sizeof l);
	d_scan(dir, pat, &l, 1);
	if (o->order[0] || o->sub) {
		d_sortkey = o->order[0] ? o->order : "N";
		if (l.n > 1) qsort(l.v, l.n, sizeof *l.v, d_entcmp);
	}
	if (!o->bare) {
		/* "C:\X" for the header */
		char cur[400];
		if (isalpha((unsigned char)dir[0]) && dir[1] == ':') snprintf(shown_dir, sizeof shown_dir, "%s", dir);
		else {
			d_cwd(cur, sizeof cur);
			if (!strcmp(dir, ".") || !dir[0]) snprintf(shown_dir, sizeof shown_dir, "%s", cur);
			else if (dir[0] == '\\') snprintf(shown_dir, sizeof shown_dir, "%c:%s", cur[0], dir);
			else d_join(cur, dir, shown_dir, sizeof shown_dir);
		}
		{
			size_t n = strlen(shown_dir);
			if (n > 3 && (shown_dir[n - 1] == '\\' || shown_dir[n - 1] == '/')) shown_dir[n - 1] = 0;
		}
		for (i = 0; shown_dir[i]; i++) if (shown_dir[i] == '/') shown_dir[i] = '\\';
		if (top || l.n) {
			printf("%s Directory of %s\n\n", top ? "" : "\n", shown_dir);
			o->lines += 3;
		}
	}
	for (i = 0; i < l.n && !got_int; i++) {
		d_ent *e = &l.v[i];
		char nm[64], ext[16], name[64];
		if (!d_attr_ok(o, e->attr)) continue;
		if (o->bare && (!strcmp(e->name, ".") || !strcmp(e->name, ".."))) continue;
		snprintf(name, sizeof name, "%s", e->name);
		if (o->lower) { int k; for (k = 0; name[k]; k++) name[k] = (char)tolower((unsigned char)name[k]); }
		shown++;
		if (e->attr & DA_DIR) { if (strcmp(e->name, ".") && strcmp(e->name, "..")) o->dirs++; }
		else { nfiles++; bytes += e->size; }
		if (o->bare) {
			if (o->sub) {
				char full[400];
				d_join(dir, name, full, sizeof full);
				printf("%s\n", full);
			} else printf("%s\n", name);
			if (d_dir_line(o) < 0) break;
		} else if (o->wide) {
			char w[24];
			if (e->attr & DA_DIR) snprintf(w, sizeof w, "[%s]", name);
			else snprintf(w, sizeof w, "%s", name);
			printf("%-16s", w);
			if (shown % 5 == 0) { putchar('\n'); if (d_dir_line(o) < 0) break; }
		} else {
			char size[24];
			int h12 = e->h % 12 == 0 ? 12 : e->h % 12;
			d_name83(name, nm, ext);
			if (e->attr & DA_DIR) snprintf(size, sizeof size, "<DIR>         ");
			else { d_commas(e->size, c); snprintf(size, sizeof size, "%14s", c); }
			if (strlen(nm) <= 8 && strlen(ext) <= 3)
				printf("%-8s %-3s %s %02d-%02d-%02d %2d:%02d%c\n", nm, ext, size,
				       e->mo, e->d, e->y % 100, h12, e->mi, e->h < 12 ? 'a' : 'p');
			else
				printf("%-12s %s %02d-%02d-%02d %2d:%02d%c %s\n", "", size,
				       e->mo, e->d, e->y % 100, h12, e->mi, e->h < 12 ? 'a' : 'p', name);
			if (d_dir_line(o) < 0) break;
		}
	}
	if (o->wide && shown % 5) putchar('\n');
	o->files += nfiles;
	o->bytes += bytes;
	if (!o->bare && (top || shown) && !o->sub) {
		d_commas(bytes, c);
		printf("%10ld file(s) %14s bytes\n", nfiles, c);
	} else if (!o->bare && o->sub && shown) {
		d_commas(bytes, c);
		printf("%10ld file(s) %14s bytes\n", nfiles, c);
	}
	/* folders below, for /S */
	if (o->sub && !got_int) {
		d_list sd;
		memset(&sd, 0, sizeof sd);
		d_scan(dir, "*", &sd, 0);
		for (i = 0; i < sd.n && !got_int; i++) {
			char sub[400];
			if (!(sd.v[i].attr & DA_DIR)) continue;
			d_join(dir, sd.v[i].name, sub, sizeof sub);
			d_dir_one(sub, pat, o, 0);
		}
		d_list_free(&sd);
	}
	d_list_free(&l);
	return shown;
}

static int cm_dir(char *t)
{
	strlist w, sw;
	d_dirop o;
	char v[32], dir[400], pat[128];
	const char *dc = getenv("DIRCMD");
	int i, shown;
	memset(&o, 0, sizeof o);
	linit(&w); linit(&sw);
	if (dc) d_args(dc, 0, &sw);
	d_args(t, &w, &sw);
	o.wide = d_sw(&sw, 'W', 0, 0);
	o.bare = d_sw(&sw, 'B', 0, 0);
	o.sub = d_sw(&sw, 'S', 0, 0);
	o.page = d_sw(&sw, 'P', 0, 0);
	o.lower = d_sw(&sw, 'L', 0, 0);
	if (d_sw(&sw, 'A', v, sizeof v)) { o.all = 1; snprintf(o.attrs, sizeof o.attrs, "%s", v); }
	if (d_sw(&sw, 'O', v, sizeof v)) snprintf(o.order, sizeof o.order, "%s", v[0] ? v : "GN");
	for (i = 0; i < w.n || i == 0; i++) {
		const char *arg = w.n ? w.v[i] : "";
		dir[0] = 0;
		pat[0] = 0;
		if (!*arg) { strcpy(dir, "."); strcpy(pat, "*.*"); }
		else if (d_isdir(arg)) { snprintf(dir, sizeof dir, "%s", arg); strcpy(pat, "*.*"); }
		else if (isalpha((unsigned char)arg[0]) && arg[1] == ':' && !arg[2]) {
			snprintf(dir, sizeof dir, "%s", arg);
			strcpy(pat, "*.*");
		} else {
			d_split(arg, dir, sizeof dir, pat, sizeof pat);
			if (!dir[0]) strcpy(dir, ".");
			if (!strchr(pat, '.') && !d_wild(pat)) strcat(pat, ".*");   /* "DIR README": README.* */
		}
		if (!o.bare && i == 0) {
			char lab[40];
#ifdef __MINT__
			char root[8];
			int drv = isalpha((unsigned char)dir[0]) && dir[1] == ':' ? toupper((unsigned char)dir[0]) : 'A' + d_cur_drive();
			lab[0] = 0;
			sprintf(root, "%c:\\", drv);
			{
				_DTA dta, *old = Fgetdta();
				char p2[12];
				Fsetdta(&dta);
				sprintf(p2, "%c:\\*.*", drv);
				if (Fsfirst(p2, 0x08) == 0) snprintf(lab, sizeof lab, "%s", dta.dta_name);
				Fsetdta(old);
			}
			(void)root;
#else
			int drv = 'C';
			lab[0] = 0;
#endif
			{
				char *dot = strchr(lab, '.');
				if (dot) memmove(dot, dot + 1, strlen(dot));
			}
			if (lab[0]) printf("\n Volume in drive %c is %s\n", drv, lab);
			else printf("\n Volume in drive %c has no label\n", drv);
		}
		shown = d_dir_one(dir, pat, &o, 1);
		if (!shown && !o.sub) {
			printf("File not found\n");
			d_errorlevel = 1;
		}
		if (!w.n) break;
	}
	if (!o.bare) {
		char c[24], f[24];
		long fr = d_free_bytes(dir);
		if (o.sub) {
			d_commas(o.bytes, c);
			printf("\n     Total files listed:\n%10ld file(s) %14s bytes\n", o.files, c);
		}
		d_commas(fr < 0 ? 0 : fr, f);
		printf("%10ld dir(s)  %14s bytes free\n", o.dirs, f);
	}
	lfree(&w); lfree(&sw);
	return 0;
}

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

static int cm_deltree(char *t)
{
	strlist w, sw;
	int i, yes;
	linit(&w); linit(&sw);
	d_args(t, &w, &sw);
	yes = d_sw(&sw, 'Y', 0, 0);
	if (!w.n) { printf("Required parameter missing\n"); lfree(&w); lfree(&sw); return 1; }
	for (i = 0; i < w.n; i++) {
		char q[440];
		if (!d_exists(w.v[i])) continue;
		if (!yes) {
			snprintf(q, sizeof q, "Delete directory \"%s\" and all its subdirectories? [yn] ", w.v[i]);
			if (!d_yes(q)) continue;
		}
		printf("Deleting %s...\n", w.v[i]);
		if (d_isdir(w.v[i])) d_rmtree(w.v[i], 0);
		else { char h[400]; d_host(w.v[i], h, sizeof h); unlink(h); }
	}
	lfree(&w); lfree(&sw);
	return 0;
}

/* ---------------------------------------------------------------- */
/* files                                                               */
/* ---------------------------------------------------------------- */
static int cm_del(char *t)
{
	strlist w, sw;
	int i, j, rc = 0, prompt, quiet;
	linit(&w); linit(&sw);
	d_args(t, &w, &sw);
	prompt = d_sw(&sw, 'P', 0, 0);
	quiet = d_sw(&sw, 'Q', 0, 0);
	if (!w.n) { printf("Required parameter missing\n"); lfree(&w); lfree(&sw); return 1; }
	for (i = 0; i < w.n; i++) {
		char dir[400], pat[128];
		d_list l;
		const char *arg = w.v[i];
		if (d_isdir(arg)) { snprintf(dir, sizeof dir, "%s", arg); strcpy(pat, "*.*"); }
		else { d_split(arg, dir, sizeof dir, pat, sizeof pat); if (!dir[0]) strcpy(dir, "."); }
		if (!prompt && !quiet && (!strcmp(pat, "*.*") || !strcmp(pat, "*")) &&
		    !d_yes("All files in directory will be deleted!\nAre you sure (Y/N)?")) continue;
		memset(&l, 0, sizeof l);
		d_scan(dir, pat, &l, 0);
		if (!l.n) { printf("File not found\n"); rc = 1; }
		for (j = 0; j < l.n && !got_int; j++) {
			char p[400], h[400];
			if (l.v[j].attr & DA_DIR) continue;
			d_join(dir, l.v[j].name, p, sizeof p);
			if (prompt) {
				char q[460];
				snprintf(q, sizeof q, "%s,    Delete (Y/N)?", p);
				if (!d_yes(q)) continue;
			}
			d_host(p, h, sizeof h);
			if (l.v[j].attr & DA_RDONLY) { printf("Access denied - %s\n", l.v[j].name); rc = 1; continue; }
			if (unlink(h) < 0) { printf("Access denied - %s\n", l.v[j].name); rc = 1; }
		}
		d_list_free(&l);
	}
	lfree(&w); lfree(&sw);
	return rc;
}

/* copy one file; 0 or -1 */
static int d_copy_file(const char *from, const char *to, int append)
{
	char hf[400], ht[400], buf[4096];
	FILE *in, *out;
	size_t n;
	d_host(from, hf, sizeof hf);
	d_host(to, ht, sizeof ht);
	if (!(in = fopen(hf, "rb"))) return -1;
	if (!(out = fopen(ht, append ? "ab" : "wb"))) { fclose(in); return -1; }
	while (!got_int && (n = fread(buf, 1, sizeof buf, in)) > 0)
		if (fwrite(buf, 1, n, out) != n) { fclose(in); fclose(out); return -1; }
	fclose(in);
	if (fclose(out) != 0) return -1;
	{
		/* the copy keeps the original's date, as DOS's COPY */
		struct stat st;
		struct utimbuf ut;
		if (stat(hf, &st) == 0) { ut.actime = st.st_atime; ut.modtime = st.st_mtime; utime(ht, &ut); }
	}
	return 0;
}

/* overwrite? 1 yes, 0 no, 2 all */
static int d_overwrite(const char *name, int *all)
{
	int k;
	if (*all) return 1;
	printf("Overwrite %s (Yes/No/All)?", name);
	k = d_key();
	if (k == 'A') { *all = 1; return 1; }
	return k == 'Y';
}

static int cm_copy(char *t)
{
	strlist w, sw;
	int i, j, copied = 0, all, joining, rc = 0;
	char dest[400];
	linit(&w); linit(&sw);
	{
		/* "A+B C": the sources joined */
		str s;
		const char *p;
		sinit(&s);
		for (p = t; *p; p++) {
			if (*p == '+') sadds(&s, " + ");
			else sadd(&s, *p);
		}
		d_args(s.s, &w, &sw);
		free(s.s);
	}
	all = d_sw(&sw, 'Y', 0, 0) || !isatty(0) || d_bat;
	if (getenv("COPYCMD") && strstr(getenv("COPYCMD"), "/Y")) all = 1;
	if (!w.n) { printf("Required parameter missing\n"); lfree(&w); lfree(&sw); return 1; }
	joining = 0;
	for (i = 0; i < w.n; i++) if (!strcmp(w.v[i], "+")) joining = 1;
	/* the destination: the last word after the sources, else here */
	{
		int last = w.n - 1;
		int has_dest = w.n > 1 && strcmp(w.v[last - 1], "+") && strcmp(w.v[last], "+");
		if (joining) {
			/* a + b [c]: c, or the first source */
			int k = 0, plus = 0;
			for (k = 0; k < w.n; k++) if (!strcmp(w.v[k], "+")) plus++;
			has_dest = w.n > 2 * plus + 1;
		}
		if (has_dest) { snprintf(dest, sizeof dest, "%s", w.v[last]); w.n--; free(w.v[w.n]); w.v[w.n] = 0; }
		else strcpy(dest, ".");
	}
	if (joining || (w.n > 1)) {
		/* concatenation into one file */
		int first = 1;
		char target[400];
		if (d_isdir(dest)) {
			char dd[400], nn[128];
			d_split(w.v[0], dd, sizeof dd, nn, sizeof nn);
			d_join(dest, nn, target, sizeof target);
		} else snprintf(target, sizeof target, "%s", dest);
		for (i = 0; i < w.n; i++) {
			char dir[400], pat[128];
			d_list l;
			if (!strcmp(w.v[i], "+")) continue;
			d_split(w.v[i], dir, sizeof dir, pat, sizeof pat);
			if (!dir[0]) strcpy(dir, ".");
			memset(&l, 0, sizeof l);
			d_scan(dir, pat, &l, 0);
			for (j = 0; j < l.n; j++) {
				char src[400];
				if (l.v[j].attr & DA_DIR) continue;
				d_join(dir, l.v[j].name, src, sizeof src);
				printf("%s\n", src);
				if (d_copy_file(src, target, !first) < 0) { printf("File cannot be copied onto itself\n"); rc = 1; }
				first = 0;
			}
			d_list_free(&l);
		}
		if (!first) copied = 1;
	} else {
		char dir[400], pat[128];
		d_list l;
		int to_dir = d_isdir(dest) || (isalpha((unsigned char)dest[0]) && dest[1] == ':' && !dest[2]);
		if (d_isdir(w.v[0])) { snprintf(dir, sizeof dir, "%s", w.v[0]); strcpy(pat, "*.*"); }
		else d_split(w.v[0], dir, sizeof dir, pat, sizeof pat);
		if (!dir[0]) strcpy(dir, ".");
		memset(&l, 0, sizeof l);
		d_scan(dir, pat, &l, 0);
		if (!l.n) { printf("File not found - %s\n", w.v[0]); rc = 1; }
		if (l.n > 1 && !to_dir) {
			/* COPY *.TXT ALL.TXT: joined, as DOS does */
			for (j = 0; j < l.n; j++) {
				char src[400];
				if (l.v[j].attr & DA_DIR) continue;
				d_join(dir, l.v[j].name, src, sizeof src);
				printf("%s\n", l.v[j].name);
				d_copy_file(src, dest, copied > 0);
				copied = 1;
			}
		} else {
			for (j = 0; j < l.n && !got_int; j++) {
				char src[400], dst[400];
				if (l.v[j].attr & DA_DIR) continue;
				d_join(dir, l.v[j].name, src, sizeof src);
				if (to_dir) d_join(dest, l.v[j].name, dst, sizeof dst);
				else snprintf(dst, sizeof dst, "%s", dest);
				if (d_wild(pat)) printf("%s\n", l.v[j].name);
				if (d_exists(dst)) {
					char sh[400], dh[400];
					d_host(src, sh, sizeof sh);
					d_host(dst, dh, sizeof dh);
					{
						struct stat a, b;
						if (stat(sh, &a) == 0 && stat(dh, &b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev && a.st_ino) {
							printf("File cannot be copied onto itself\n");
							rc = 1;
							continue;
						}
					}
					if (!d_overwrite(dst, &all)) continue;
				}
				if (d_copy_file(src, dst, 0) < 0) { printf("Access denied - %s\n", dst); rc = 1; continue; }
				copied++;
			}
		}
		d_list_free(&l);
	}
	printf("%9d file(s) copied\n", copied);
	lfree(&w); lfree(&sw);
	return rc;
}

static int d_xcopy(const char *sdir, const char *pat, const char *ddir, int sub, int empty, int quiet, int *all, long *count)
{
	d_list l;
	int i;
	memset(&l, 0, sizeof l);
	d_scan(sdir, "*", &l, 0);
	for (i = 0; i < l.n && !got_int; i++) {
		char s[400], d[400];
		d_join(sdir, l.v[i].name, s, sizeof s);
		d_join(ddir, l.v[i].name, d, sizeof d);
		if (l.v[i].attr & DA_DIR) {
			if (!sub) continue;
			if (!d_exists(d)) { char h[400]; d_host(d, h, sizeof h); mkdir(h, 0777); }
			d_xcopy(s, pat, d, sub, empty, quiet, all, count);
			if (!empty) { char h[400]; d_host(d, h, sizeof h); rmdir(h); }   /* (stays if anything went in) */
			continue;
		}
		if (!d_match(pat, l.v[i].name)) continue;
		if (d_exists(d) && !d_overwrite(d, all)) continue;
		if (!quiet) printf("%s\n", s);
		if (d_copy_file(s, d, 0) == 0) (*count)++;
	}
	d_list_free(&l);
	return 0;
}

static int cm_xcopy(char *t)
{
	strlist w, sw;
	char sdir[400], pat[128], dest[400];
	int all;
	long count = 0;
	linit(&w); linit(&sw);
	d_args(t, &w, &sw);
	if (!w.n) { printf("Invalid number of parameters\n"); lfree(&w); lfree(&sw); return 1; }
	if (d_isdir(w.v[0])) { snprintf(sdir, sizeof sdir, "%s", w.v[0]); strcpy(pat, "*.*"); }
	else { d_split(w.v[0], sdir, sizeof sdir, pat, sizeof pat); if (!sdir[0]) strcpy(sdir, "."); }
	snprintf(dest, sizeof dest, "%s", w.n > 1 ? w.v[1] : ".");
	if (!d_exists(dest)) {
		char h[400];
		printf("Does %s specify a file name\nor directory name on the target\n(F = file, D = directory)?", dest);
		if (d_key() != 'D') { lfree(&w); lfree(&sw); return 1; }
		d_host(dest, h, sizeof h);
		mkdir(h, 0777);
	}
	all = d_sw(&sw, 'Y', 0, 0) || d_bat;
	d_xcopy(sdir, pat, dest, d_sw(&sw, 'S', 0, 0) || d_sw(&sw, 'E', 0, 0), d_sw(&sw, 'E', 0, 0),
	        d_sw(&sw, 'Q', 0, 0), &all, &count);
	printf("%ld File(s) copied\n", count);
	lfree(&w); lfree(&sw);
	return 0;
}

/* REN: the new name from a pattern ("*.BAK") and an old name */
static void d_newname(const char *pat, const char *old, char *out, int max)
{
	char pn[64], pe[16], on[64], oe[16], nn[64], ne[16];
	int i, k;
	d_name83(pat, pn, pe);
	d_name83(old, on, oe);
	for (i = 0, k = 0; pn[i] && k < 63; i++) {
		if (pn[i] == '*') { int j; for (j = i; on[j] && k < 63; j++) nn[k++] = on[j]; break; }
		nn[k++] = pn[i] == '?' ? (i < (int)strlen(on) ? on[i] : 0) : pn[i];
		if (!nn[k - 1]) k--;
	}
	nn[k] = 0;
	for (i = 0, k = 0; pe[i] && k < 15; i++) {
		if (pe[i] == '*') { int j; for (j = i; oe[j] && k < 15; j++) ne[k++] = oe[j]; break; }
		ne[k++] = pe[i] == '?' ? (i < (int)strlen(oe) ? oe[i] : 0) : pe[i];
		if (!ne[k - 1]) k--;
	}
	ne[k] = 0;
	snprintf(out, max, ne[0] ? "%s.%s" : "%s", nn, ne);
}

static int cm_ren(char *t)
{
	strlist w;
	char dir[400], pat[128];
	d_list l;
	int i, rc = 0;
	linit(&w);
	d_args(t, &w, 0);
	if (w.n < 2) { printf("Required parameter missing\n"); lfree(&w); return 1; }
	d_split(w.v[0], dir, sizeof dir, pat, sizeof pat);
	if (!dir[0]) strcpy(dir, ".");
	memset(&l, 0, sizeof l);
	d_scan(dir, pat, &l, 0);
	if (!l.n) { printf("Duplicate file name or file not found\n"); rc = 1; }
	for (i = 0; i < l.n; i++) {
		char nn[128], a[400], b[400], ha[400], hb[400];
		d_newname(w.v[1], l.v[i].name, nn, sizeof nn);
		d_join(dir, l.v[i].name, a, sizeof a);
		d_join(dir, nn, b, sizeof b);
		d_host(a, ha, sizeof ha);
		d_host(b, hb, sizeof hb);
		if (d_exists(b) && strcasecmp(l.v[i].name, nn)) { printf("Duplicate file name or file not found\n"); rc = 1; continue; }
		if (rename(ha, hb) < 0) { printf("Access denied\n"); rc = 1; }
	}
	d_list_free(&l);
	lfree(&w);
	return rc;
}

static int cm_move(char *t)
{
	strlist w, sw;
	char dir[400], pat[128], dest[400];
	d_list l;
	int i, rc = 0, all;
	linit(&w); linit(&sw);
	d_args(t, &w, &sw);
	if (w.n < 2) { printf("Required parameter missing\n"); lfree(&w); lfree(&sw); return 1; }
	all = d_sw(&sw, 'Y', 0, 0) || d_bat;
	snprintf(dest, sizeof dest, "%s", w.v[w.n - 1]);
	d_split(w.v[0], dir, sizeof dir, pat, sizeof pat);
	if (!dir[0]) strcpy(dir, ".");
	memset(&l, 0, sizeof l);
	d_scan(dir, pat, &l, 0);
	if (!l.n) { printf("File not found\n"); rc = 1; }
	for (i = 0; i < l.n; i++) {
		char a[400], b[400], ha[400], hb[400];
		d_join(dir, l.v[i].name, a, sizeof a);
		if (d_isdir(dest)) d_join(dest, l.v[i].name, b, sizeof b);
		else snprintf(b, sizeof b, "%s", dest);
		if (d_exists(b) && !(l.v[i].attr & DA_DIR) && !d_overwrite(b, &all)) continue;
		d_host(a, ha, sizeof ha);
		d_host(b, hb, sizeof hb);
		if (rename(ha, hb) == 0 || (!(l.v[i].attr & DA_DIR) && d_copy_file(a, b, 0) == 0 && unlink(ha) == 0))
			printf("%s => %s [ok]\n", a, b);
		else { printf("%s => %s [failed]\n", a, b); rc = 1; }
	}
	d_list_free(&l);
	lfree(&w); lfree(&sw);
	return rc;
}

static int cm_type(char *t)
{
	strlist w;
	int i, j, rc = 0;
	linit(&w);
	d_args(t, &w, 0);
	if (!w.n) { printf("Required parameter missing\n"); lfree(&w); return 1; }
	for (i = 0; i < w.n && !got_int; i++) {
		char dir[400], pat[128];
		d_list l;
		d_split(w.v[i], dir, sizeof dir, pat, sizeof pat);
		if (!dir[0]) strcpy(dir, ".");
		memset(&l, 0, sizeof l);
		d_scan(dir, pat, &l, 0);
		if (!l.n) { printf("File not found - %s\n", w.v[i]); rc = 1; }
		for (j = 0; j < l.n && !got_int; j++) {
			char p[400], h[400];
			FILE *f;
			int c;
			if (l.v[j].attr & DA_DIR) continue;
			d_join(dir, l.v[j].name, p, sizeof p);
			d_host(p, h, sizeof h);
			if (!(f = fopen(h, "rb"))) continue;
			if (l.n > 1 || d_wild(pat)) printf("\n%s\n\n", p);
			while (!got_int && (c = getc(f)) != EOF && c != 26) if (c != '\r') putchar(c);
			fclose(f);
		}
		d_list_free(&l);
	}
	lfree(&w);
	return rc;
}

/* MORE [file]: a screen at a time */
static int cm_more(char *t)
{
	strlist w;
	FILE *f = 0;
	int c, lines = 0, rows = d_rows(), tty;
	linit(&w);
	d_args(t, &w, 0);
	if (w.n) {
		char h[400];
		d_host(w.v[0], h, sizeof h);
		if (!(f = fopen(h, "rb"))) { printf("File not found - %s\n", w.v[0]); lfree(&w); return 1; }
	}
	tty = 1;
	while (!got_int && (c = f ? getc(f) : getchar()) != EOF) {
		if (c == '\r' || c == 26) continue;
		putchar(c);
		if (c == '\n' && tty && ++lines >= rows - 1) {
			char a[8];
			int fd;
			lines = 0;
			printf("-- More --");
			fflush(stdout);
			/* the key from the terminal, not from the text being shown */
#ifdef __MINT__
			fd = open("u:/dev/tty", O_RDONLY);
#else
			fd = open("/dev/tty", O_RDONLY);
#endif
			if (fd >= 0) {
				int n = 0;
				char ch;
				while (n < (int)sizeof a - 1 && read(fd, &ch, 1) == 1 && ch != '\n' && ch != '\r') a[n++] = ch;
				a[n] = 0;
				close(fd);
			} else tty = 0;
			printf("\r          \r");
			if (toupper((unsigned char)a[0]) == 'Q') break;
		}
	}
	if (f) fclose(f);
	lfree(&w);
	return 0;
}

/* FIND [/V /C /N /I] "string" [files] */
static int d_find_stream(FILE *f, const char *what, int v, int c, int n, int ic, const char *hdr)
{
	char line[1024];
	long ln = 0, count = 0;
	if (hdr) printf("\n---------- %s", hdr);
	if (hdr && !c) putchar('\n');
	while (!got_int && fgets(line, sizeof line, f)) {
		int hit;
		char *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		ln++;
		if (ic) {
			char *p;
			size_t wl = strlen(what);
			hit = 0;
			for (p = line; *p; p++) if (!strncasecmp(p, what, wl)) { hit = 1; break; }
			if (!wl) hit = 1;
		} else hit = strstr(line, what) != 0;
		if (hit == v) continue;
		count++;
		if (c) continue;
		if (n) printf("[%ld]", ln);
		printf("%s\n", line);
	}
	if (c) printf(hdr ? ": %ld\n" : "%ld\n", count);
	return count > 0;
}

static int cm_find(char *t)
{
	strlist w, sw;
	int i, any = 0, v, c, n, ic;
	linit(&w); linit(&sw);
	d_args(t, &w, &sw);
	v = d_sw(&sw, 'V', 0, 0); c = d_sw(&sw, 'C', 0, 0); n = d_sw(&sw, 'N', 0, 0); ic = d_sw(&sw, 'I', 0, 0);
	if (!w.n) { printf("FIND: Parameter format not correct\n"); lfree(&w); lfree(&sw); return 2; }
	if (w.n == 1) any = d_find_stream(stdin, w.v[0], v, c, n, ic, 0);
	for (i = 1; i < w.n; i++) {
		char dir[400], pat[128];
		d_list l;
		int j;
		d_split(w.v[i], dir, sizeof dir, pat, sizeof pat);
		if (!dir[0]) strcpy(dir, ".");
		memset(&l, 0, sizeof l);
		d_scan(dir, pat, &l, 0);
		if (!l.n) printf("File not found - %s\n", w.v[i]);
		for (j = 0; j < l.n; j++) {
			char p[400], h[400];
			FILE *f;
			char up[400];
			if (l.v[j].attr & DA_DIR) continue;
			d_join(dir, l.v[j].name, p, sizeof p);
			d_host(p, h, sizeof h);
			if (!(f = fopen(h, "r"))) continue;
			snprintf(up, sizeof up, "%s", p);
			d_upper(up);
			any |= d_find_stream(f, w.v[0], v, c, n, ic, up);
			fclose(f);
		}
		d_list_free(&l);
	}
	lfree(&w); lfree(&sw);
	return any ? 0 : 1;
}

static int d_linecmp(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
static int d_linecmp_r(const void *a, const void *b) { return -strcasecmp(*(char *const *)a, *(char *const *)b); }

/* SORT [/R] [file]: standard input (or the file), sorted */
static int cm_sort(char *t)
{
	strlist w, sw, lines;
	char buf[1024];
	FILE *f = stdin;
	int i;
	linit(&w); linit(&sw); linit(&lines);
	d_args(t, &w, &sw);
	if (w.n) {
		char h[400];
		d_host(w.v[0], h, sizeof h);
		if (!(f = fopen(h, "r"))) { printf("File not found - %s\n", w.v[0]); return 1; }
	}
	while (fgets(buf, sizeof buf, f)) {
		char *e = buf + strlen(buf);
		while (e > buf && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		ladd(&lines, xstrdup(buf));
	}
	if (f != stdin) fclose(f);
	if (lines.n > 1) qsort(lines.v, lines.n, sizeof(char *), d_sw(&sw, 'R', 0, 0) ? d_linecmp_r : d_linecmp);
	for (i = 0; i < lines.n; i++) printf("%s\n", lines.v[i]);
	lfree(&lines); lfree(&w); lfree(&sw);
	return 0;
}

static void d_tree(const char *dir, const char *indent, int files, int *count)
{
	d_list l;
	int i, ndirs = 0, seen = 0;
	memset(&l, 0, sizeof l);
	d_scan(dir, "*", &l, 0);
	d_sortkey = "N";
	if (l.n > 1) qsort(l.v, l.n, sizeof *l.v, d_entcmp);
	for (i = 0; i < l.n; i++) if (l.v[i].attr & DA_DIR) ndirs++;
	if (files) {
		for (i = 0; i < l.n; i++)
			if (!(l.v[i].attr & DA_DIR) && !(l.v[i].attr & DA_HIDDEN))
				printf("%s%s   %s\n", indent, ndirs ? "|" : " ", l.v[i].name);
	}
	for (i = 0; i < l.n && !got_int; i++) {
		char sub[400], ind[300];
		int last;
		if (!(l.v[i].attr & DA_DIR)) continue;
		last = ++seen == ndirs;
		printf("%s%s%s\n", indent, last ? "\\---" : "+---", l.v[i].name);
		(*count)++;
		d_join(dir, l.v[i].name, sub, sizeof sub);
		snprintf(ind, sizeof ind, "%s%s", indent, last ? "    " : "|   ");
		d_tree(sub, ind, files, count);
	}
	d_list_free(&l);
}

static int cm_tree(char *t)
{
	strlist w, sw;
	char cur[400];
	int count = 0;
	linit(&w); linit(&sw);
	d_args(t, &w, &sw);
	d_cwd(cur, sizeof cur);
	printf("Directory PATH listing\n%s\n", w.n ? w.v[0] : cur);
	d_tree(w.n ? w.v[0] : ".", "", d_sw(&sw, 'F', 0, 0), &count);
	if (!count) printf("No subdirectories exist\n");
	lfree(&w); lfree(&sw);
	return 0;
}

static int cm_attrib(char *t)
{
	strlist w;
	int i, j, set = 0, clr = 0;
	char spec[400] = "*.*";
	linit(&w);
	d_args(t, &w, 0);
	for (i = 0; i < w.n; i++) {
		const char *a = w.v[i];
		if ((a[0] == '+' || a[0] == '-') && a[1] && !a[2]) {
			int bit = 0;
			switch (toupper((unsigned char)a[1])) {
			case 'R': bit = DA_RDONLY; break;
			case 'H': bit = DA_HIDDEN; break;
			case 'S': bit = DA_SYSTEM; break;
			case 'A': bit = DA_ARCH; break;
			}
			if (a[0] == '+') set |= bit; else clr |= bit;
		} else snprintf(spec, sizeof spec, "%s", a);
	}
	{
		char dir[400], pat[128];
		d_list l;
		if (d_isdir(spec)) { snprintf(dir, sizeof dir, "%s", spec); strcpy(pat, "*.*"); }
		else { d_split(spec, dir, sizeof dir, pat, sizeof pat); if (!dir[0]) strcpy(dir, "."); }
		memset(&l, 0, sizeof l);
		d_scan(dir, pat, &l, 0);
		if (!l.n) printf("File not found - %s\n", spec);
		for (j = 0; j < l.n; j++) {
			char p[400], h[400];
			int at = l.v[j].attr;
			if (at & DA_DIR) continue;
			d_join(dir, l.v[j].name, p, sizeof p);
			d_host(p, h, sizeof h);
			if (set || clr) {
				at = (at | set) & ~clr;
#ifdef __MINT__
				{
					char dos[420];
					if (_unx2dos(h, dos, sizeof dos) >= 0) (void)Fattrib(dos, 1, at & 0x27);
				}
#else
				{
					struct stat st;
					if (stat(h, &st) == 0)
						chmod(h, (at & DA_RDONLY) ? (st.st_mode & ~0222) : (st.st_mode | 0200));
				}
#endif
			} else {
				char cur[400], full[400];
				if (dir[0] == '.' && !dir[1]) { d_cwd(cur, sizeof cur); d_join(cur, l.v[j].name, full, sizeof full); }
				else snprintf(full, sizeof full, "%s", p);
				d_upper(full);
				printf("  %c  %c%c%c     %s\n", at & DA_ARCH ? 'A' : ' ', at & DA_SYSTEM ? 'S' : ' ',
				       at & DA_HIDDEN ? 'H' : ' ', at & DA_RDONLY ? 'R' : ' ', full);
			}
		}
		d_list_free(&l);
	}
	lfree(&w);
	return 0;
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

static int cm_vol(char *t)
{
	strlist w;
	char lab[40];
	int drv;
	linit(&w);
	d_args(t, &w, 0);
	drv = w.n && isalpha((unsigned char)w.v[0][0]) ? toupper((unsigned char)w.v[0][0]) : 'A' + d_cur_drive();
	lab[0] = 0;
#ifdef __MINT__
	{
		_DTA dta, *old = Fgetdta();
		char p2[12];
		Fsetdta(&dta);
		sprintf(p2, "%c:\\*.*", drv);
		if (Fsfirst(p2, 0x08) == 0) snprintf(lab, sizeof lab, "%s", dta.dta_name);
		Fsetdta(old);
		{ char *dot = strchr(lab, '.'); if (dot) memmove(dot, dot + 1, strlen(dot)); }
	}
#endif
	if (lab[0]) printf("\n Volume in drive %c is %s\n\n", drv, lab);
	else printf("\n Volume in drive %c has no label\n\n", drv);
	lfree(&w);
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
static long d_phystop(void) { return *(volatile long *)0x42e; }
#endif

static int cm_mem(char *t)
{
	char a[24], b[24];
	long fr, tot;
	(void)t;
#ifdef __MINT__
	fr = (long)Malloc(-1L);
	tot = Supexec(d_phystop);
#else
	fr = 640L * 1024;
	tot = 1024L * 1024;
#endif
	d_commas(tot, a);
	d_commas(fr, b);
	printf("\n%15s bytes total memory\n%15s bytes largest free block\n\n", a, b);
	return 0;
}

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
	int (*fn)(char *args);
	const char *use, *help;
} d_cmd;

static int cm_help(char *t);

static const d_cmd d_cmds[] = {
	{ "ATTRIB", cm_attrib, "ATTRIB [+R|-R] [+H|-H] [+S|-S] [+A|-A] [files]", "Shows or changes file attributes." },
	{ "CALL", cm_call, "CALL batchfile [parameters]", "Runs a batch file from another and comes back." },
	{ "CD", cm_cd, "CD [drive:][path]", "Shows or changes the current directory (CHDIR too; CD.. and CD\\ work)." },
	{ "CHDIR", cm_cd, "CHDIR [drive:][path]", "The same as CD." },
	{ "CHOICE", cm_choice, "CHOICE [/C:keys] [/N] [text]", "Waits for one of the keys; ERRORLEVEL is its place (1, 2 ...)." },
	{ "CLS", cm_cls, "CLS", "Clears the screen (and MSTerm's scroll-back)." },
	{ "COPY", cm_copy, "COPY source [+ source ...] [destination] [/Y]", "Copies files; with + (or a wildcard and one file) joins them. /Y: no overwrite question." },
	{ "DATE", cm_date, "DATE [mm-dd-yy]", "Shows or sets the date." },
	{ "DEL", cm_del, "DEL files [/P] [/Q]", "Deletes files (ERASE too). /P asks for each, /Q never asks." },
	{ "DELTREE", cm_deltree, "DELTREE [/Y] path", "Deletes a directory with everything in it." },
	{ "DIR", cm_dir, "DIR [path][files] [/W] [/B] [/S] [/P] [/L] [/A[:attrs]] [/O[:order]]",
	  "Lists files. /W wide, /B names only, /S subdirectories too, /P a screen at a time, /L lower case, /A:D H S R A (- for not) which files, /O:N E S D G (- reverses) sorted. DIRCMD holds default switches." },
	{ "ECHO", cm_echo, "ECHO [ON|OFF|message]", "Shows a message, or turns the echoing of batch file commands on or off. ECHO. shows an empty line." },
	{ "EDIT", cm_edit, "EDIT [file]", "Edits a file (with MSHELL's vi)." },
	{ "ERASE", cm_del, "ERASE files [/P] [/Q]", "The same as DEL." },
	{ "EXIT", cm_exit, "EXIT", "Leaves the shell." },
	{ "FIND", cm_find, "FIND [/V] [/C] [/N] [/I] \"string\" [files]", "Shows the lines with the string (/V without it, /C counts, /N numbers, /I any case)." },
	{ "FOR", cm_for, "FOR %v IN (set) DO command", "Runs the command for each item; wildcards in the set are files. In a batch file the variable is %%v." },
	{ "GOTO", cm_goto, "GOTO label", "In a batch file: goes on after the line :label (GOTO :EOF ends it)." },
	{ "HELP", cm_help, "HELP [command]", "This list, or more about one command." },
	{ "IF", cm_if, "IF [NOT] ERRORLEVEL n | EXIST file | a==b  command", "Runs the command if the condition holds." },
	{ "MD", cm_md, "MD [drive:]path", "Makes a directory (MKDIR too)." },
	{ "MEM", cm_mem, "MEM", "Shows the memory and the largest free block." },
	{ "MKDIR", cm_md, "MKDIR [drive:]path", "The same as MD." },
	{ "MORE", cm_more, "MORE [file]  or  command | MORE", "Shows text a screen at a time (Q stops)." },
	{ "MOVE", cm_move, "MOVE [/Y] files destination", "Moves files or renames a directory." },
	{ "PATH", cm_path, "PATH [path;path...|;]", "Shows or sets where programs are looked for (; clears it)." },
	{ "PAUSE", cm_pause, "PAUSE", "Waits for a key." },
	{ "PROMPT", cm_prompt, "PROMPT [text]", "Sets the prompt: $P path, $G >, $L <, $N drive, $D date, $T time, $V version, $_ new line, $$ $." },
	{ "RD", cm_rd, "RD [/S [/Q]] path", "Removes an empty directory (RMDIR too); /S with everything in it." },
	{ "REM", cm_rem, "REM [comment]", "A comment in a batch file." },
	{ "REN", cm_ren, "REN files newname", "Renames files (RENAME too), with wildcards: REN *.TXT *.BAK." },
	{ "RENAME", cm_ren, "RENAME files newname", "The same as REN." },
	{ "RMDIR", cm_rd, "RMDIR [/S [/Q]] path", "The same as RD." },
	{ "RX", cm_rx, "RX script [arguments]",
	  "Runs a STREX (ARexx-style) script with STREX's RX (on the PATH, or in the folder STREX names); ERRORLEVEL is its return code." },
	{ "SELFTEST", cm_selftest, "SELFTEST [/ALL] [/P]",
	  "Checks that DOS works: MSHELL's selftest with DOS's tests (/ALL every shell and command, /P the speed checks). The results go to SELFTEST.LOG here too." },
	{ "SET", cm_set, "SET [variable=[value]]", "Shows, sets or (with nothing after =) removes environment variables." },
	{ "SHIFT", cm_shift, "SHIFT", "In a batch file: %2 becomes %1 and so on." },
	{ "SORT", cm_sort, "SORT [/R] [file]  or  command | SORT", "Sorts lines (/R the other way)." },
	{ "TIME", cm_time, "TIME [hh:mm[:ss]]", "Shows or sets the time." },
	{ "TREE", cm_tree, "TREE [path] [/F]", "Shows the directories below (/F their files too)." },
	{ "TUTORIAL", cm_tutorial, "TUTORIAL [step]", "A step-by-step tour of DOS that is safe to try: it works in a practice folder of its own." },
	{ "TYPE", cm_type, "TYPE files", "Shows text files." },
	{ "VER", cm_ver, "VER", "Shows the version." },
	{ "VOL", cm_vol, "VOL [drive:]", "Shows a drive's label." },
	{ "XCOPY", cm_xcopy, "XCOPY source [destination] [/S] [/E] [/Y] [/Q]", "Copies files and (with /S, /E for empty ones too) directories." },
	{ 0, 0, 0, 0 }
};

static int cm_help(char *t)
{
	char w[40];
	int i, n = 0;
	while (*t == ' ') t++;
	while (t[n] && t[n] != ' ' && n < 39) { w[n] = (char)toupper((unsigned char)t[n]); n++; }
	w[n] = 0;
	if (n) {
		for (i = 0; d_cmds[i].name; i++)
			if (!strcmp(d_cmds[i].name, w)) {
				const char *h = d_cmds[i].help;
				printf("\n%s\n\n", d_cmds[i].use);
				while (*h) {
					int l = (int)strlen(h), k = l;
					if (l > 74) { for (k = 74; k > 0 && h[k] != ' '; k--) ; if (!k) k = 74; }
					printf("  %.*s\n", k, h);
					h += k;
					while (*h == ' ') h++;
				}
				putchar('\n');
				return 0;
			}
		printf("No help for %s\n", w);
		return 1;
	}
	printf("\nCommands (HELP command for more):\n\n");
	for (i = 0; d_cmds[i].name; i++) {
		printf("  %-9s", d_cmds[i].name);
		if (i % 7 == 6) putchar('\n');
	}
	printf("\n\nAlso: drive: changes drive; programs (.PRG .TTP .TOS .APP) and batch\n"
	       "files (.BAT) run by name; > >> < and | redirect; AUTOEXEC.BAT runs at start.\n\n");
	return 0;
}

/* ---------------------------------------------------------------- */
/* one command                                                         */
/* ---------------------------------------------------------------- */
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
			rc = d_cmds[i].fn(s);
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
