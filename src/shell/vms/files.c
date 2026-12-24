/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vms/files.c - the DCL commands kept as programs of their own in
 * MSHELL\SYSEXE (VMS's SYS$SYSTEM), so the shell stays small: DIRECTORY,
 * TYPE, SEARCH, DIFFERENCES, COPY, APPEND, RENAME and HELP.  Built from
 * vms/ext.c.
 */

/* ---------------------------------------------------------------- */
/* DIRECTORY                                                          */
/* ---------------------------------------------------------------- */
typedef struct { long files, blocks; } v_tot;

static void v_dir_total(v_cmd *c, v_tot *t, int sizes)
{
	(void)c;
	if (sizes) printf("\nTotal of %ld file%s, %ld block%s.\n", t->files, t->files == 1 ? "" : "s",
	                  t->blocks, t->blocks == 1 ? "" : "s");
	else printf("\nTotal of %ld file%s.\n", t->files, t->files == 1 ? "" : "s");
}

static void v_prot_str(mode_t m, int isdir, char *out)
{
	/* System, Owner, Group, World: R W E D */
	char o[8], g[8], w[8];
	int k;
	k = 0; if (m & 0400) o[k++] = 'R'; if (m & 0200) o[k++] = 'W'; if ((m & 0100) || isdir) o[k++] = 'E'; if (m & 0200) o[k++] = 'D'; o[k] = 0;
	k = 0; if (m & 040) g[k++] = 'R'; if (m & 020) g[k++] = 'W'; if (m & 010) g[k++] = 'E'; if (m & 020) g[k++] = 'D'; g[k] = 0;
	k = 0; if (m & 04) w[k++] = 'R'; if (m & 02) w[k++] = 'W'; if (m & 01) w[k++] = 'E'; if (m & 02) w[k++] = 'D'; w[k] = 0;
	sprintf(out, "(RWED,%s,%s,%s)", o, g, w);
}

static int c_directory(v_cmd *c)
{
	strlist files;
	int i, k, sizes, dates, full, brief, owner, prot, totalonly, ncols, col = 0, ndirs = 0;
	const char *cols = v_qval(c, "COLUMNS"), *since = v_qval(c, "SINCE"), *before = v_qval(c, "BEFORE");
	time_t tsince = 0, tbefore = 0;
	char curdir[600] = "";
	v_tot t = { 0, 0 }, grand = { 0, 0 };
	sizes = v_qon(c, "SIZE");
	dates = v_qon(c, "DATE");
	full = v_qon(c, "FULL");
	owner = v_qon(c, "OWNER");
	prot = v_qon(c, "PROTECTION");
	brief = v_qon(c, "BRIEF");
	totalonly = v_qon(c, "TOTAL");
	ncols = cols ? atoi(cols) : 4;
	if (ncols < 1) ncols = 1;
	if (brief) sizes = dates = full = owner = prot = 0;
	if (since && (tsince = v_parse_time(since)) == (time_t)-1) { v_msg("CLI", 'F', "IVATIME", "invalid absolute time - use DD-MMM-YYYY:HH:MM:SS.CC format"); return 0; }
	if (before && (tbefore = v_parse_time(before)) == (time_t)-1) { v_msg("CLI", 'F', "IVATIME", "invalid absolute time - use DD-MMM-YYYY:HH:MM:SS.CC format"); return 0; }
	linit(&files);
	if (!c->np) {
		if (v_expand("*.*", 0, 1, &files) == -2) goto baddev;
	}
	for (k = 0; k < c->np; k++)
		for (i = 0; i < c->p[k].n; i++) {
			int before_n = files.n, r = v_expand(c->p[k].v[i], "*.*", 1, &files);
			if (r == -2) goto baddev;
			if (r == -1) { v_msg("DIRECT", 'E', "OPENIN", "error opening %s as input", c->p[k].v[i]); v_msg2("RMS", 'F', "DIR", "error in directory name"); lfree(&files); return 0; }
			/* one named file that isn't there */
			if (files.n == before_n + 1 && !v_has_wild(c->p[k].v[i]) && !v_exists(files.v[before_n])) {
				free(files.v[--files.n]);
			}
		}
	if (!files.n) {
		v_msg("DIRECT", 'W', "NOFILES", "no files found");
		lfree(&files);
		return 0;
	}
	for (i = 0; i < files.n && !got_int; i++) {
		const char *h = files.v[i], *b = v_base_name(h);
		char dir[600], vn[160];
		struct stat st;
		int isdir;
		snprintf(dir, sizeof dir, "%.*s", (int)(b - h), h);
		if (stat(h, &st) < 0) continue;
		if (since && st.st_mtime < tsince) continue;
		if (before && st.st_mtime >= tbefore) continue;
		isdir = S_ISDIR(st.st_mode);
		if (strcmp(dir, curdir)) {
			char vd[500];
			v_hpath hp;
			if (curdir[0]) {
				if (col) { putchar('\n'); col = 0; }
				v_dir_total(c, &t, sizes);
			}
			snprintf(curdir, sizeof curdir, "%s", dir);
			v_split_host(dir[0] ? dir : ".", &hp);
			if (!dir[0]) v_cwd(&hp);
#ifdef __MINT__
			if (!hp.drive) { v_hpath cw; v_cwd(&cw); hp.drive = cw.drive; }
#endif
			v_vms_dir(&hp, vd, sizeof vd);
			printf("\nDirectory %s\n\n", vd);
			t.files = t.blocks = 0;
			ndirs++;
		}
		{
			char nm[128];
			snprintf(nm, sizeof nm, "%s", b);
			if (nm[0] && nm[strlen(nm) - 1] == '/') nm[strlen(nm) - 1] = 0;
			v_vms_name(nm, isdir, vn, sizeof vn);
		}
		t.files++; grand.files++;
		t.blocks += v_blocks(st.st_size); grand.blocks += v_blocks(st.st_size);
		if (totalonly) continue;
		if (full) {
			char d[32], pr[40];
			v_timestr(st.st_mtime, d, 1);
			v_prot_str(st.st_mode, isdir, pr);
			printf("%-30sFile ID:  (%ld,1,0)\n", vn, (long)st.st_ino);
			printf("Size:      %7ld/%-7ld   Owner:    [%s]\n", v_blocks(st.st_size), v_blocks(st.st_size), v_user_name());
			printf("Created:   %s\n", d);
			printf("Revised:   %s (1)\n", d);
			printf("Expires:   <None specified>\n");
			printf("Backup:    <No backup recorded>\n");
			printf("File organization:  %s\n", isdir ? "Sequential (directory)" : "Sequential");
			printf("Record format:      Stream_LF\n");
			{
				char o[8], g[8], w[8];
				{
					/* "(RWED,o,g,w)", parts may be empty */
					char *a = strchr(pr, ',') + 1, *b = strchr(a, ','), *e = strchr(b + 1, ','), *z = strchr(e + 1, ')');
					snprintf(o, sizeof o, "%.*s", (int)(b - a), a);
					snprintf(g, sizeof g, "%.*s", (int)(e - b - 1), b + 1);
					snprintf(w, sizeof w, "%.*s", (int)(z - e - 1), e + 1);
				}
				printf("File protection:    System:RWED, Owner:%s, Group:%s, World:%s\n\n", o, g, w);
			}
			continue;
		}
		if (!sizes && !dates && !owner && !prot) {
			int len = (int)strlen(vn);
			if (col && len >= 19) { putchar('\n'); col = 0; }
			if (col < ncols - 1 && len < 19) printf("%-19s", vn);
			else printf("%s", vn);
			col++;
			if (col >= ncols || len >= 19) { putchar('\n'); col = 0; }
			continue;
		}
		if (strlen(vn) > 18) printf("%s\n%-19s", vn, "");
		else printf("%-19s", vn);
		if (sizes) printf("%8ld", v_blocks(st.st_size));
		if (dates) { char d[32]; v_timestr(st.st_mtime, d, 1); printf("  %s", d); }
		if (owner) printf("  [%s]", v_user_name());
		if (prot) { char pr[40]; v_prot_str(st.st_mode, isdir, pr); printf("  %s", pr); }
		putchar('\n');
	}
	if (col) putchar('\n');
	if (curdir[0]) v_dir_total(c, &t, sizes || full);
	if (ndirs > 1) {
		if (sizes || full)
			printf("\nGrand total of %d directories, %ld file%s, %ld block%s.\n", ndirs, grand.files,
			       grand.files == 1 ? "" : "s", grand.blocks, grand.blocks == 1 ? "" : "s");
		else printf("\nGrand total of %d directories, %ld file%s.\n", ndirs, grand.files, grand.files == 1 ? "" : "s");
	}
	lfree(&files);
	v_status = V_SUCCESS;
	return 0;
baddev:
	v_msg("DIRECT", 'E', "OPENIN", "error opening directory");
	v_msg2("SYSTEM", 'W', "NOSUCHDEV", "no such device available");
	lfree(&files);
	return 0;
}


static int c_type(v_cmd *c)
{
	strlist f;
	int i, many, bad;
	linit(&f);
	bad = v_files_of(c, 0, "TYPE", &f);
	many = f.n > 1 || (c->p[0].n && v_has_wild(c->p[0].v[0]));
	if (v_qon(c, "PAGE") && f.n) {
		str o;
		const char *pg = getenv("PAGER");
		char *prog = pg && *pg ? find_program(pg) : 0;
		if (!prog) { char u[500]; snprintf(u, sizeof u, "%sBIN/less", v_base); prog = find_program(u); }
		if (prog) {
			sinit(&o);
			v_shq(&o, prog);
			for (i = 0; i < f.n; i++) { sadd(&o, ' '); v_shq(&o, f.v[i]); }
			v_run_msh(o.s);
			free(o.s);
			free(prog);
			lfree(&f);
			return 0;
		}
	}
	for (i = 0; i < f.n && !got_int; i++) {
		FILE *in;
		char buf[2048];
		size_t n;
		if (v_is_dir(f.v[i])) continue;
		if (!(in = fopen(f.v[i], "rb"))) {
			char vs[500];
			v_vms_spec(f.v[i], vs, sizeof vs);
			v_msg("TYPE", 'E', "OPENIN", "error opening %s as input", vs);
			v_rms(errno);
			continue;
		}
		if (many) { char vs[500]; v_vms_spec(f.v[i], vs, sizeof vs); printf("\n%s\n\n", vs); }
		while (!got_int && (n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, stdout);
		fclose(in);
	}
	fflush(stdout);
	lfree(&f);
	if (!bad) v_status = V_SUCCESS;
	return 0;
}

static int v_line_has(const char *line, const char *s, int exact)
{
	size_t n = strlen(s);
	const char *p;
	if (!n) return 1;
	for (p = line; *p; p++)
		if (exact ? !strncmp(p, s, n) : !strncasecmp(p, s, n)) return 1;
	return 0;
}

static int c_search(v_cmd *c)
{
	strlist f;
	int i, k, exact = v_qon(c, "EXACT"), nums = v_qon(c, "NUMBERS"), any = 0, many;
	const char *match = v_qval(c, "MATCH");
	char m[8] = "OR";
	strlist *strs = &c->p[1];
	if (match) { snprintf(m, sizeof m, "%s", match); v_upcase(m); }
	linit(&f);
	if (c->p[0].n == 1 && (!strcasecmp(c->p[0].v[0], "SYS$INPUT") || !strcasecmp(c->p[0].v[0], "SYS$PIPE")))
		ladd(&f, xstrdup("-"));                     /* the standard input */
	else v_files_of(c, 0, "SEARCH", &f);
	many = f.n > 1;
	for (i = 0; i < f.n && !got_int; i++) {
		FILE *in;
		char line[1024];
		long ln = 0;
		int header = 0;
		if (!strcmp(f.v[i], "-")) in = stdin;
		else if (v_is_dir(f.v[i]) || !(in = fopen(f.v[i], "r"))) continue;
		while (fgets(line, sizeof line, in) && !got_int) {
			int hits = 0, ok;
			char *e = line + strlen(line);
			while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
			ln++;
			for (k = 0; k < strs->n; k++) hits += v_line_has(line, strs->v[k], exact);
			ok = !strcmp(m, "AND") ? hits == strs->n : !strcmp(m, "NOR") ? hits == 0 :
			     !strcmp(m, "NAND") ? hits < strs->n : hits > 0;
			if (!ok) continue;
			any = 1;
			if (many && !header) {
				char vs[500];
				v_vms_spec(f.v[i], vs, sizeof vs);
				printf("\n******************************\n%s\n\n", vs);
				header = 1;
			}
			if (nums) printf("%6ld   ", ln);
			printf("%s\n", line);
		}
		if (in != stdin) fclose(in);
	}
	lfree(&f);
	if (!any) v_msg("SEARCH", 'I', "NOMATCHES", "no strings matched");
	else v_status = V_SUCCESS;
	return 0;
}

/* lines of a file (without line ends) */
static int v_read_lines(const char *h, strlist *l)
{
	FILE *in = fopen(h, "r");
	char line[1024];
	linit(l);
	if (!in) return -1;
	while (fgets(line, sizeof line, in)) {
		char *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		ladd(l, xstrdup(line));
	}
	fclose(in);
	return 0;
}

static void v_diff_section(const char *n1, strlist *a, int a0, int a1, const char *n2, strlist *b, int b0, int b1)
{
	int i;
	printf("************\nFile %s\n", n1);
	for (i = a0; i < a1; i++) printf("%5d   %s\n", i + 1, a->v[i]);
	printf("******\nFile %s\n", n2);
	for (i = b0; i < b1; i++) printf("%5d   %s\n", i + 1, b->v[i]);
}

/* compare two files: the sections that differ, found again within
 * 100 lines of each other */
static int c_differences(v_cmd *c)
{
	char *h1, *h2, n1[500], n2[500];
	strlist a, b;
	int i = 0, j = 0, sections = 0, records = 0;
	if (!(h1 = v_host_path(v_p(c, 0), 0, "DIFF"))) return 0;
	if (!(h2 = v_host_path(c->np > 1 ? v_p(c, 1) : v_p(c, 0), 0, "DIFF"))) { free(h1); return 0; }
	if (v_read_lines(h1, &a) < 0) {
		v_msg("DIFF", 'F', "OPENIN", "error opening %s as input", v_p(c, 0));
		v_rms(errno);
		free(h1); free(h2);
		return 0;
	}
	if (v_read_lines(h2, &b) < 0) {
		v_msg("DIFF", 'F', "OPENIN", "error opening %s as input", c->np > 1 ? v_p(c, 1) : v_p(c, 0));
		v_rms(errno);
		lfree(&a);
		free(h1); free(h2);
		return 0;
	}
	v_vms_spec(h1, n1, sizeof n1);
	v_vms_spec(h2, n2, sizeof n2);
	while ((i < a.n || j < b.n) && !got_int) {
		int di, dj, best = -1, bi = 0, bj = 0;
		if (i < a.n && j < b.n && !strcmp(a.v[i], b.v[j])) { i++; j++; continue; }
		/* the nearest place where both agree again */
		for (di = 0; di <= 100 && best < 0; di++)
			for (dj = 0; dj <= 100; dj++) {
				if (i + di < a.n && j + dj < b.n && !strcmp(a.v[i + di], b.v[j + dj])) {
					if (best < 0 || di + dj < best) { best = di + dj; bi = di; bj = dj; }
				}
			}
		if (best < 0) { bi = a.n - i; bj = b.n - j; }
		v_diff_section(n1, &a, i, i + bi, n2, &b, j, j + bj);
		sections++;
		records += bi + bj;
		i += bi; j += bj;
	}
	if (sections) {
		printf("************\n\nNumber of difference sections found: %d\n", sections);
		printf("Number of difference records found: %d\n\n", records);
		printf("DIFFERENCES /IGNORE=()/MERGED=1-\n    %s-\n    %s\n", n1, n2);
		v_status = 0x10000000L | V_WARNING;
	} else {
		v_msg("DIFF", 'I', "NODIFF", "no differences encountered");
		v_status = V_SUCCESS;
	}
	lfree(&a); lfree(&b);
	free(h1); free(h2);
	return 0;
}

/* ---------------------------------------------------------------- */
/* COPY, APPEND, RENAME, DELETE, PURGE, CREATE                        */
/* ---------------------------------------------------------------- */
static int v_copy_file(const char *from, const char *to, int append, long *blocks)
{
	FILE *in = fopen(from, "rb"), *out;
	char buf[4096];
	size_t n;
	long total = 0;
	if (!in) return errno;
	out = fopen(to, append ? "ab" : "wb");
	if (!out) { int e = errno; fclose(in); return e; }
	while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
		if (fwrite(buf, 1, n, out) != n) { int e = errno; fclose(in); fclose(out); return e ? e : ENOSPC; }
		total += (long)n;
	}
	fclose(in);
	if (fclose(out) != 0) return errno;
	*blocks = (total + 511) / 512;
	return 0;
}

/* the output name for in_name from a pattern ("*.BAK", "NEW.*", "*.*") */
static void v_wild_name(const char *pat, const char *in_name, char *out, int max)
{
	char pn[128], pt[64], in[128], it[64], *d;
	snprintf(pn, sizeof pn, "%s", pat);
	pt[0] = 0;
	if ((d = strchr(pn, '.')) != 0) { snprintf(pt, sizeof pt, "%s", d + 1); *d = 0; }
	else strcpy(pt, "*");
	snprintf(in, sizeof in, "%s", in_name);
	it[0] = 0;
	if ((d = strrchr(in, '.')) != 0) { snprintf(it, sizeof it, "%s", d + 1); *d = 0; }
	snprintf(out, max, "%s%s%s", strcmp(pn, "*") ? pn : in, (strcmp(pt, "*") ? pt[0] : it[0]) ? "." : "",
	         strcmp(pt, "*") ? pt : it);
}

/* where COPY or RENAME put a file */
static int v_target(const char *outspec, const char *in_host, int many, char *out, int max, int *concat)
{
	v_spec sp;
	int r = v_parse_spec(outspec, &sp);
	*concat = 0;
	if (r < 0) return r;
	if (!sp.hasname) {
		snprintf(out, max, "%s%s", sp.dir, v_base_name(in_host));
		return 0;
	}
	{
		char t[700];
		size_t l = strlen(sp.name);
		if (l > 4 && !strcasecmp(sp.name + l - 4, ".DIR")) sp.name[l - 4] = 0;
		snprintf(t, sizeof t, "%s%s", sp.dir, sp.name);
		if (!v_has_wild(sp.name) && v_is_dir(t)) {
			snprintf(out, max, "%s/%s", t, v_base_name(in_host));
			return 0;
		}
	}
	if (v_has_wild(sp.name)) {
		char nm[160];
		v_wild_name(sp.name, v_base_name(in_host), nm, sizeof nm);
		snprintf(out, max, "%s%s", sp.dir, nm);
		return 0;
	}
	{
		size_t l = strlen(sp.name);
		if (l && sp.name[l - 1] == '.') sp.name[l - 1] = 0;
	}
	snprintf(out, max, "%s%s", sp.dir, sp.name);
	*concat = many;
	return 0;
}

static int v_copy_or_append(v_cmd *c, int append)
{
	strlist f;
	int i, log = v_qon(c, "LOG"), confirm = v_qon(c, "CONFIRM"), started = 0, all = 0;
	const char *fac = append ? "APPEND" : "COPY";
	linit(&f);
	if (v_files_of(c, 0, fac, &f) && !f.n) { lfree(&f); return 0; }
	for (i = 0; i < f.n && !got_int; i++) {
		char to[700], vs1[500], vs2[500];
		int concat, e, r;
		long blocks = 0;
		if (v_is_dir(f.v[i])) continue;
		r = v_target(v_p(c, 1), f.v[i], f.n > 1, to, sizeof to, &concat);
		if (r < 0) { v_msg(fac, 'E', "OPENOUT", "error opening %s as output", v_p(c, 1)); v_msg2("RMS", 'F', r == -2 ? "DEV" : "DIR", r == -2 ? "error in device name or inappropriate device type for operation" : "error in directory name"); break; }
		v_vms_spec(f.v[i], vs1, sizeof vs1);
		if (confirm && !all) {
			int a = v_confirm(vs1, append ? "append" : "copy");
			if (a < 0) break;
			if (a == 0) continue;
			if (a == 2) all = 1;
		}
		e = v_copy_file(f.v[i], to, append || (concat && started), &blocks);
		v_vms_spec(to, vs2, sizeof vs2);
		if (e) {
			v_msg(fac, 'E', "OPENOUT", "error opening %s as output", vs2);
			v_rms(e);
			continue;
		}
		if (log) {
			if (append || (concat && started))
				v_msg(fac, 'S', "APPENDED", "%s appended to %s (%ld block%s)", vs1, vs2, blocks, blocks == 1 ? "" : "s");
			else
				v_msg(fac, 'S', "COPIED", "%s copied to %s (%ld block%s)", vs1, vs2, blocks, blocks == 1 ? "" : "s");
		}
		started = 1;
	}
	lfree(&f);
	v_status = V_SUCCESS;
	return 0;
}

static int c_copy(v_cmd *c) { return v_copy_or_append(c, 0); }
static int c_append(v_cmd *c) { return v_copy_or_append(c, 1); }

static int c_rename(v_cmd *c)
{
	strlist f;
	int i, log = v_qon(c, "LOG"), confirm = v_qon(c, "CONFIRM");
	linit(&f);
	if (v_files_of(c, 0, "RENAME", &f) && !f.n) { lfree(&f); return 0; }
	for (i = 0; i < f.n && !got_int; i++) {
		char to[700], vs1[500], vs2[500];
		int concat, r;
		r = v_target(v_p(c, 1), f.v[i], 0, to, sizeof to, &concat);
		if (r < 0) { v_msg("RENAME", 'E', "PARSEFAIL", "error parsing %s", v_p(c, 1)); break; }
		v_vms_spec(f.v[i], vs1, sizeof vs1);
		if (confirm) {
			int a = v_confirm(vs1, "rename");
			if (a < 0) break;
			if (a == 0) continue;
		}
		if (rename(f.v[i], to) < 0) {
			v_msg("RENAME", 'E', "NOTRENAMED", "%s not renamed", vs1);
			if (errno == EXDEV) v_msg2("RMS", 'E', "DEV", "error in device name or inappropriate device type for operation");
			else v_rms(errno);
			continue;
		}
		v_vms_spec(to, vs2, sizeof vs2);
		if (log) v_msg("RENAME", 'I', "RENAMED", "%s renamed to %s", vs1, vs2);
	}
	lfree(&f);
	v_status = V_SUCCESS;
	return 0;
}

/* ---------------------------------------------------------------- */
/* HELP                                                               */
/* ---------------------------------------------------------------- */
static void v_wrap(const char *text, int indent)
{
	const char *p = text;
	int col = 0;
	printf("%*s", indent, "");
	while (*p) {
		const char *w = p;
		int len;
		while (*w && *w != ' ') w++;
		len = (int)(w - p);
		if (col && col + len > 72 - indent) { printf("\n%*s", indent, ""); col = 0; }
		printf("%.*s", len, p);
		col += len;
		p = w;
		while (*p == ' ') p++;
		if (*p) { putchar(' '); col++; }
	}
	putchar('\n');
}

static const v_verb *v_find_verb(const char *word, int *ambiguous);

static void v_help_topics(void)
{
	int i, col = 0;
	printf("\n  Information available:\n\n  ");
	for (i = 0; v_verbs[i].name; i++) {
		if (!v_verbs[i].help) continue;
		printf("%-14s", v_verbs[i].name);
		if (++col == 5) { printf("\n  "); col = 0; }
	}
	printf("%sLexicals      Symbols       Logicals      Specify       Foreign\n\n", col ? "\n  " : "");
}

static void v_help_extra(const char *topic)
{
	if (!strcasecmp(topic, "LEXICALS")) {
		printf("\n  Lexicals\n\n");
		v_wrap("Lexical functions return information in expressions: F$LENGTH(s), F$EXTRACT(start,length,s), "
		       "F$LOCATE(sub,s), F$ELEMENT(n,delimiter,s), F$EDIT(s,\"TRIM,UPCASE,COMPRESS,COLLAPSE,LOWERCASE\"), "
		       "F$INTEGER(x), F$STRING(x), F$TIME(), F$CVTIME(time,,field), F$TRNLNM(name), F$TYPE(symbol), "
		       "F$SEARCH(spec), F$PARSE(spec,default,,field), F$FILE_ATTRIBUTES(spec,item), F$DIRECTORY(), "
		       "F$ENVIRONMENT(item), F$GETSYI(item), F$GETJPI(\"\",item), F$MODE(), F$USER(), F$MESSAGE(code).", 4);
	} else if (!strcasecmp(topic, "SYMBOLS")) {
		printf("\n  Symbols\n\n");
		v_wrap("name = expression sets a local symbol, name == expression a global one; := and :== store the rest "
		       "of the line as a string. 'name' in a command is replaced by the value (''name' inside quotes). "
		       "A symbol typed as a command runs its value: DIR :== DIRECTORY/SIZE. A * in the name allows "
		       "abbreviations: DI*RECT :== DIRECTORY. $STATUS and $SEVERITY hold the result of the last command.", 4);
	} else if (!strcasecmp(topic, "LOGICALS")) {
		printf("\n  Logicals\n\n");
		v_wrap("DEFINE name value gives a logical name, used as a device in file specifications: DEFINE WORK C:[PROJECTS] "
		       "then DIRECTORY WORK:. Built in: SYS$SYSTEM (the MSHELL folder), SYS$LOGIN (HOME), SYS$SCRATCH (the "
		       "temporary folder), SYS$DISK (the current drive), UNIX (the Unix commands) and SYS$OUTPUT, SYS$INPUT, "
		       "SYS$ERROR, SYS$COMMAND (the terminal). DCL$PATH, when defined, is searched for commands that are not "
		       "DCL verbs: DEFINE DCL$PATH UNIX: makes ls, grep and the other Unix commands work as they are.", 4);
	} else if (!strcasecmp(topic, "SPECIFY")) {
		printf("\n  Specify\n\n");
		v_wrap("File specifications are device:[directory]name.type;version. The device is a drive letter (C:) or a "
		       "logical name. [A.B] starts at the root of the device, [.SUB] below the current directory, [-] is the "
		       "parent, [000000] the root and [...] all directories below. * and % are wildcards. The version is "
		       "accepted and ignored: TOS keeps one version of a file, shown as ;1. TOS paths (C:\\APPS\\X.TXT) work too.", 4);
	} else if (!strcasecmp(topic, "FOREIGN")) {
		printf("\n  Foreign\n\n");
		v_wrap("A symbol whose value starts with $ is a foreign command: LS :== $UNIX:LS runs the Unix ls with the "
		       "rest of the line as its arguments, as typed. MCR program arguments does the same once. RUN starts a "
		       "program. DEFINE DCL$PATH UNIX: finds every Unix command without symbols.", 4);
	}
}

static int c_help(v_cmd *c)
{
	const v_verb *vb;
	int amb, i;
	char topic[64];
	if (!c->np) {
		v_help_topics();
		if (!interactive || v_level) return 0;
		for (;;) {
			printf("Topic? ");
			fflush(stdout);
			if (v_read_tty(topic, sizeof topic) <= 0 || got_int) break;
			{
				v_cmd t;
				v_cmd_init(&t);
				ladd(&t.p[0], xstrdup(topic));
				t.np = 1;
				c_help(&t);
				v_cmd_free(&t);
			}
		}
		putchar('\n');
		v_status = V_SUCCESS;
		return 0;
	}
	snprintf(topic, sizeof topic, "%s", v_p(c, 0));
	if (!strcasecmp(topic, "LEXICALS") || !strcasecmp(topic, "SYMBOLS") || !strcasecmp(topic, "LOGICALS") ||
	    !strcasecmp(topic, "SPECIFY") || !strcasecmp(topic, "FOREIGN")) {
		v_help_extra(topic);
		putchar('\n');
		return 0;
	}
	vb = v_find_verb(topic, &amb);
	if (!vb || !vb->help) {
		printf("Sorry, no documentation on %s\n", topic);
		v_status = V_SUCCESS;
		return 0;
	}
	printf("\n  %s\n\n", vb->name);
	v_wrap(vb->help, 4);
	if (vb->format) printf("\n    Format\n\n      %s\n", vb->format);
	if (vb->quals && *vb->quals) {
		char q[600], *tok, *ctx = 0;
		int col = 0;
		printf("\n  Additional information available:\n\n  ");
		snprintf(q, sizeof q, "%s", vb->quals);
		for (tok = strtok_r(q, ",", &ctx); tok; tok = strtok_r(0, ",", &ctx)) {
			size_t l = strlen(tok);
			if (l && tok[l - 1] == '=') tok[l - 1] = 0;
			printf("/%-13s", tok);
			if (++col == 5) { printf("\n  "); col = 0; }
		}
		putchar('\n');
	}
	putchar('\n');
	(void)i;
	v_status = V_SUCCESS;
	return 0;
}
