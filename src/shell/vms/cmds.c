/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vms/cmds.c - VSH: the DCL commands and the verb table.
 */

/* from vms/proc.c */
static int v_goto(const char *label);
static int v_next_data_line(char *buf, int max);
static int v_in_procedure(void);
static void v_set_on(int on);
static void v_stop_all(void);
static int v_exec(const char *line);
static int c_at(v_cmd *c);
static int c_if(v_cmd *c);
static int c_then(v_cmd *c);
static int c_else(v_cmd *c);
static int c_endif(v_cmd *c);
static int c_goto(v_cmd *c);
static int c_gosub(v_cmd *c);
static int c_return(v_cmd *c);
static int c_exit(v_cmd *c);
static int c_on(v_cmd *c);
static void v_logout(int full);
static const v_verb v_verbs[];

static long v_blocks(off_t size) { return (long)((size + 511) / 512); }

/* the name part of a host path */
static const char *v_base_name(const char *h)
{
	const char *b = h, *p;
	for (p = h; *p; p++) if ((*p == '/' || *p == '\\') && p[1]) b = p + 1;
	return b;
}

/* an answer to "..., delete? [N]:" : 1 yes, 0 no, 2 all, -1 quit */
static int v_confirm(const char *what, const char *action)
{
	char a[32];
	printf("%s, %s? [N]: ", what, action);
	fflush(stdout);
	if (v_read_tty(a, sizeof a) < 0 || got_int) return -1;
	v_upcase(a);
	if (!strcmp(a, "Y") || !strcmp(a, "YES") || !strcmp(a, "T") || !strcmp(a, "TRUE") || !strcmp(a, "1")) return 1;
	if (!strcmp(a, "A") || !strcmp(a, "ALL")) return 2;
	if (!strcmp(a, "Q") || !strcmp(a, "QUIT")) return -1;
	return 0;
}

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
				if (sscanf(pr, "(RWED,%7[^,],%7[^,],%7[^)])", o, g, w) < 3) {
					/* empty parts */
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

/* ---------------------------------------------------------------- */
/* TYPE, SEARCH, DIFFERENCES                                          */
/* ---------------------------------------------------------------- */
/* every file of every item of parameter k; messages for those missing */
static int v_files_of(v_cmd *c, int k, const char *fac, strlist *out)
{
	int i, bad = 0;
	for (i = 0; k < c->np && i < c->p[k].n; i++) {
		int before = out->n, r = v_expand(c->p[k].v[i], 0, 0, out);
		if (r < 0 || (r == 0) || (!v_has_wild(c->p[k].v[i]) && out->n == before + 1 && !v_exists(out->v[before]))) {
			if (out->n > before && !v_exists(out->v[out->n - 1])) free(out->v[--out->n]);
			v_msg(fac, 'W', "SEARCHFAIL", "error searching for %s", c->p[k].v[i]);
			if (r == -2) v_msg2("RMS", 'F', "DEV", "error in device name or inappropriate device type for operation");
			else if (r == -1) v_msg2("RMS", 'F', "DIR", "error in directory name");
			else v_msg2("RMS", 'E', "FNF", "file not found");
			bad = 1;
		}
	}
	return bad;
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

static int c_delete(v_cmd *c)
{
	strlist f;
	int i, k, log = v_qon(c, "LOG"), confirm = v_qon(c, "CONFIRM"), all = 0, any = 0;
	if (v_qon(c, "SYMBOL")) {
		/* DELETE/SYMBOL name [/GLOBAL] [/ALL] */
		int global = v_qon(c, "GLOBAL");
		if (v_qon(c, "ALL")) {
			for (i = 0; i < v_nsym; i++)
				if ((global && v_syms[i].level < 0) || (!global && v_syms[i].level == v_level)) {
					free(v_syms[i].name); free(v_syms[i].value);
					v_syms[i--] = v_syms[--v_nsym];
				}
			v_status = V_SUCCESS;
			return 0;
		}
		for (k = 0; k < c->np; k++)
			for (i = 0; i < c->p[k].n; i++)
				if (v_sym_del(c->p[k].v[i], global) < 0) {
					v_msg("DCL", 'W', "UNDSYM", "undefined symbol - check validity and spelling");
					v_msg_item(c->p[k].v[i]);
					return 0;
				}
		v_status = V_SUCCESS;
		return 0;
	}
	if (!c->np) { v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters"); return 0; }
	for (k = 0; k < c->np; k++)
		for (i = 0; i < c->p[k].n; i++) {
			const char *s = c->p[k].v[i], *semi = strrchr(s, ';');
			if (!semi || strpbrk(semi, "]>")) {
				v_msg("DELETE", 'E', "DELVER", "explicit version number or wild card required");
				v_msg_item(s);
				return 0;
			}
		}
	linit(&f);
	v_files_of(c, 0, "DELETE", &f);
	for (i = 0; i < f.n && !got_int; i++) {
		char vs[500];
		struct stat st;
		long blocks;
		if (stat(f.v[i], &st) < 0) continue;
		blocks = v_blocks(st.st_size);
		v_vms_spec(f.v[i], vs, sizeof vs);
		if (confirm && !all) {
			int a = v_confirm(vs, "delete");
			if (a < 0) break;
			if (a == 0) continue;
			if (a == 2) all = 1;
		}
		if ((S_ISDIR(st.st_mode) ? rmdir(f.v[i]) : unlink(f.v[i])) < 0) {
			v_msg("DELETE", 'W', "FILNOTDEL", "error deleting %s", vs);
			if (errno == ENOTEMPTY || errno == EEXIST) v_msg2("RMS", 'E', "DIRNOTEMPTY", "directory not empty");
			else v_rms(errno);
			continue;
		}
		any = 1;
		if (log) v_msg("DELETE", 'I', "FILDELETED", "%s deleted (%ld block%s)", vs, blocks, blocks == 1 ? "" : "s");
	}
	lfree(&f);
	if (any) v_status = V_SUCCESS;
	return 0;
}

static int c_purge(v_cmd *c)
{
	/* a TOS file has only one version: there is never anything to purge */
	if (v_qon(c, "LOG")) v_msg("PURGE", 'I', "NOFILPURG", "no files purged");
	v_status = V_SUCCESS;
	return 0;
}

/* make a folder and the ones it is in */
static int v_mkdirs(const char *dir)
{
	char t[700];
	size_t i, n;
	snprintf(t, sizeof t, "%s", dir);
	n = strlen(t);
	for (i = 1; i <= n; i++) {
		if (t[i] == '/' || t[i] == '\\' || t[i] == 0) {
			char save = t[i];
			t[i] = 0;
			if (i > 2 || (i == 1 && t[0] != '/')) {
				if (!(i == 2 && t[1] == ':') && !v_is_dir(t) && mkdir(t, 0777) < 0 && errno != EEXIST) return errno;
			}
			t[i] = save;
		}
	}
	return 0;
}

static int c_create(v_cmd *c)
{
	int i, k;
	if (v_qon(c, "DIRECTORY")) {
		for (k = 0; k < c->np; k++)
			for (i = 0; i < c->p[k].n; i++) {
				v_spec sp;
				char vd[500];
				int r = v_parse_spec(c->p[k].v[i], &sp), e;
				if (r < 0) { v_msg("CREATE", 'E', "DIRNOTCREATED", "%s not created", c->p[k].v[i]); v_msg2("RMS", 'F', "DIR", "error in directory name"); continue; }
				v_host_to_vmsdir(sp.dir, vd, sizeof vd);
				if (v_is_dir(sp.dir)) {
					if (v_qon(c, "LOG")) v_msg("CREATE", 'I', "EXISTS", "%s already exists", vd);
					continue;
				}
				e = v_mkdirs(sp.dir);
				if (e) { v_msg("CREATE", 'E', "DIRNOTCREATED", "%s not created", vd); v_rms(e); continue; }
				if (v_qon(c, "LOG")) v_msg("CREATE", 'I', "CREATED", "%s created", vd);
			}
		v_status = V_SUCCESS;
		return 0;
	}
	/* CREATE file: the text that follows (in a procedure) or typed in,
	 * up to ^Z */
	{
		char *h = v_host_path(v_p(c, 0), 0, "CREATE"), line[1024];
		FILE *out;
		if (!h) return 0;
		if (!(out = fopen(h, "w"))) {
			v_msg("CREATE", 'E', "OPENOUT", "error opening %s as output", v_p(c, 0));
			v_rms(errno);
			free(h);
			return 0;
		}
		if (v_in_procedure()) {
			while (v_next_data_line(line, sizeof line) >= 0) fprintf(out, "%s\n", line);
		} else if (interactive) {
			while (v_read_tty(line, sizeof line) >= 0 && !got_int) fprintf(out, "%s\n", line);
			got_int = 0;
		}
		fclose(out);
		free(h);
	}
	v_status = V_SUCCESS;
	return 0;
}

/* ---------------------------------------------------------------- */
/* logical names                                                      */
/* ---------------------------------------------------------------- */
static int v_define(v_cmd *c, const char *name, strlist *vals)
{
	str o;
	int i, r, sys = v_qon(c, "SYSTEM");
	sinit(&o);
	for (i = 0; i < vals->n; i++) { if (i) sadd(&o, ','); sadds(&o, vals->v[i]); }
	r = v_lnm_set(name, o.s, sys);
	if (r == 1 && v_q(c, "LOG") != 0) {
		char n[64];
		snprintf(n, sizeof n, "%s", name);
		v_upcase(n);
		v_msg("DCL", 'I', "SUPERSEDE", "previous value of %s has been superseded", n);
	}
	free(o.s);
	v_status = V_SUCCESS;
	return 0;
}

static int c_define(v_cmd *c) { return v_define(c, v_p(c, 0), &c->p[1]); }
static int c_assign(v_cmd *c) { return v_define(c, v_p(c, 1), &c->p[0]); }

static int c_deassign(v_cmd *c)
{
	int i;
	if (v_qon(c, "ALL")) {
		for (i = 0; i < v_nlnm; i++) if (!v_lnms[i].system && strncasecmp(v_lnms[i].name, "SYS$", 4)) v_lnms[i--] = v_lnms[--v_nlnm];
		v_status = V_SUCCESS;
		return 0;
	}
	for (i = 0; i < c->p[0].n; i++)
		if (v_lnm_del(c->p[0].v[i]) < 0) {
			v_msg("SYSTEM", 'F', "NOLOGNAM", "no logical name match");
			return 0;
		}
	v_status = V_SUCCESS;
	return 0;
}

/* ---------------------------------------------------------------- */
/* files opened by OPEN, and WRITE, READ, INQUIRE                     */
/* ---------------------------------------------------------------- */
typedef struct { char name[32]; FILE *f; } v_chan;
static v_chan v_chans[8];

static v_chan *v_chan_find(const char *name)
{
	int i;
	for (i = 0; i < 8; i++) if (v_chans[i].f && !strcasecmp(v_chans[i].name, name)) return &v_chans[i];
	return 0;
}

static int v_is_tt(const char *n)
{
	return !strcasecmp(n, "SYS$OUTPUT") || !strcasecmp(n, "SYS$INPUT") || !strcasecmp(n, "SYS$COMMAND") ||
	       !strcasecmp(n, "SYS$ERROR") || !strcasecmp(n, "TT") || !strcasecmp(n, "TT:");
}

static int c_open(v_cmd *c)
{
	const char *name = v_p(c, 0);
	char *h;
	const char *mode = v_qon(c, "APPEND") ? "a" : v_qon(c, "WRITE") ? (v_qon(c, "READ") ? "r+" : "w") : "r";
	int i;
	if (v_chan_find(name)) {
		v_msg("DCL", 'W', "FILOPN", "file is already open");
		return 0;
	}
	if (!(h = v_host_path(v_p(c, 1), 0, "OPEN"))) return 0;
	for (i = 0; i < 8 && v_chans[i].f; i++) ;
	if (i == 8) { v_msg("DCL", 'W', "INSFMEM", "insufficient dynamic memory"); free(h); return 0; }
	if (!(v_chans[i].f = fopen(h, mode))) {
		v_msg("DCL", 'E', "OPENIN", "error opening %s as %s", v_p(c, 1), *mode == 'r' && !v_qon(c, "WRITE") ? "input" : "output");
		v_rms(errno);
		free(h);
		return 0;
	}
	snprintf(v_chans[i].name, sizeof v_chans[0].name, "%s", name);
	v_lnm_set(name, v_p(c, 1), 0);
	free(h);
	v_status = V_SUCCESS;
	return 0;
}

static int c_close(v_cmd *c)
{
	v_chan *ch = v_chan_find(v_p(c, 0));
	if (!ch) {
		if (v_q(c, "ERROR") < 0) v_msg("DCL", 'W', "UNDFIL", "file has not been opened by DCL - check logical name");
		return 0;
	}
	fclose(ch->f);
	ch->f = 0;
	v_lnm_del(ch->name);
	v_status = V_SUCCESS;
	return 0;
}

/* WRITE channel expression[,expression...] */
static int c_write(v_cmd *c)
{
	const char *p = c->rest ? c->rest : "";
	char chan[64];
	int k = 0, depth = 0, inq = 0;
	str all, item;
	FILE *out = stdout;
	v_chan *ch;
	while (*p == ' ') p++;
	while (*p && *p != ' ' && *p != '\t' && k < 63) chan[k++] = *p++;
	chan[k] = 0;
	if (!chan[0]) { v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters"); return 0; }
	if (!strcasecmp(chan, "SYS$ERROR")) out = stderr;
	else if (!v_is_tt(chan)) {
		if (!(ch = v_chan_find(chan))) { v_msg("DCL", 'W', "UNDFIL", "file has not been opened by DCL - check logical name"); return 0; }
		out = ch->f;
	}
	sinit(&all);
	sinit(&item);
	for (;; p++) {
		if (*p == '"') inq = !inq;
		if (!inq && *p == '(') depth++;
		if (!inq && *p == ')') depth--;
		if (!*p || (!inq && !depth && *p == ',')) {
			v_val v;
			char *s = item.s;
			while (*s == ' ') s++;
			if (*s) {
				if (v_eval(s, &v) < 0) { free(all.s); free(item.s); return 0; }
				s = v_as_str(&v);
				sadds(&all, s);
				free(s);
				v_val_free(&v);
			}
			item.len = 0; item.s[0] = 0;
			if (!*p) break;
			continue;
		}
		sadd(&item, *p);
	}
	fprintf(out, "%s\n", all.s);
	fflush(out);
	free(all.s);
	free(item.s);
	v_status = V_SUCCESS;
	return 0;
}

static void v_set_string_sym(const char *name, const char *val, int global)
{
	v_sym_set(name, val, global, 0);
}

static int c_read(v_cmd *c)
{
	const char *chan = v_p(c, 0), *sym = v_p(c, 1), *eof = v_qval(c, "END_OF_FILE"), *prompt = v_qval(c, "PROMPT");
	char line[1024];
	int r;
	if (v_is_tt(chan)) {
		if (!strcasecmp(chan, "SYS$INPUT") && v_in_procedure()) r = v_next_data_line(line, sizeof line);
		else {
			if (prompt) { printf("%s", prompt); fflush(stdout); }
			r = v_read_tty(line, sizeof line);
		}
	} else {
		v_chan *ch = v_chan_find(chan);
		if (!ch) { v_msg("DCL", 'W', "UNDFIL", "file has not been opened by DCL - check logical name"); return 0; }
		if (!fgets(line, sizeof line, ch->f)) r = -1;
		else {
			char *e = line + strlen(line);
			while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
			r = 0;
		}
	}
	if (r < 0) {
		if (eof) { v_goto(eof); return 0; }
		v_msg("RMS", 'E', "EOF", "end of file detected");
		return 0;
	}
	v_set_string_sym(sym, line, v_qon(c, "GLOBAL"));
	v_status = V_SUCCESS;
	return 0;
}

static int c_inquire(v_cmd *c)
{
	const char *sym = v_p(c, 0), *prompt = v_p(c, 1);
	char line[512];
	printf("%s: ", prompt ? prompt : sym);
	fflush(stdout);
	if (v_read_tty(line, sizeof line) < 0) line[0] = 0;
	if (!v_qon(c, "PUNCTUATION")) {
		/* DCL upper-cases and compresses what was typed */
		v_edit_string(line, "TRIM,COMPRESS,UPCASE");
	}
	v_set_string_sym(sym, line, v_qon(c, "GLOBAL"));
	v_status = V_SUCCESS;
	return 0;
}

/* ---------------------------------------------------------------- */
/* running programs: RUN, MCR, SPAWN, PIPE, EDIT and the archivers    */
/* ---------------------------------------------------------------- */
/* a program by VMS spec, host path or name: from UNIX: or the PATH */
static char *v_find_program(const char *spec)
{
	char *h = 0, *p = 0;
	if (strchr(spec, ':') || strchr(spec, '[') || strchr(spec, '<')) {
		strlist t;
		linit(&t);
		if (v_expand(spec, 0, 0, &t) > 0) h = xstrdup(t.v[0]);
		lfree(&t);
		if (h) {
			size_t l = strlen(h);
			if (l > 4 && !strcasecmp(h + l - 4, ".EXE")) h[l - 4] = 0;   /* RUN X.EXE */
			p = find_program(h);
			free(h);
		}
		return p;
	}
	{
		char u[500];
		snprintf(u, sizeof u, "%sBIN/%s", v_base, spec);
		p = find_program(u);
	}
	if (!p) p = find_program(spec);
	if (!p) {
		/* DCL upper-cases words; on a file system that keeps case the
		 * Unix commands are lower case */
		char lc[200], u[500];
		int i;
		snprintf(lc, sizeof lc, "%s", spec);
		for (i = 0; lc[i]; i++) lc[i] = (char)tolower((unsigned char)lc[i]);
		snprintf(u, sizeof u, "%sBIN/%s", v_base, lc);
		p = find_program(u);
		if (!p) p = find_program(lc);
	}
	return p;
}

/* split the text of a foreign command into arguments: blanks separate,
 * "quotes" keep blanks */
static void v_add_args(str *o, const char *text)
{
	const char *p = text;
	while (*p) {
		str a;
		while (*p == ' ' || *p == '\t') p++;
		if (!*p) break;
		sinit(&a);
		while (*p && *p != ' ' && *p != '\t') {
			if (*p == '"') {
				p++;
				while (*p && !(*p == '"' && p[1] != '"')) { if (*p == '"') p++; sadd(&a, *p++); }
				if (*p == '"') p++;
				continue;
			}
			sadd(&a, *p++);
		}
		sadd(o, ' ');
		v_shq(o, a.s);
		free(a.s);
	}
}

static int v_run_program(const char *prog, const char *args, int nowait)
{
	str o;
	sinit(&o);
	v_shq(&o, prog);
	if (args) v_add_args(&o, args);
	if (nowait) sadds(&o, " &");
	v_run_msh(o.s);
	free(o.s);
	return 0;
}

static int c_run(v_cmd *c)
{
	char *prog = v_find_program(v_p(c, 0));
	str args;
	int k, i;
	if (!prog) {
		v_msg("DCL", 'W', "ACTIMAGE", "error activating image %s", v_p(c, 0));
		v_msg2("RMS", 'E', "FNF", "file not found");
		return 0;
	}
	sinit(&args);
	for (k = 1; k < c->np; k++)
		for (i = 0; i < c->p[k].n; i++) { sadd(&args, ' '); sadds(&args, c->p[k].v[i]); }
	v_run_program(prog, args.s, v_qon(c, "NOWAIT") || v_qon(c, "DETACHED"));
	free(args.s);
	free(prog);
	return 0;
}

/* MCR program args: the rest of the line goes to the program as it is */
static int c_mcr(v_cmd *c)
{
	const char *p = c->rest ? c->rest : "";
	char name[200];
	int k = 0;
	char *prog;
	while (*p == ' ') p++;
	while (*p && *p != ' ' && k < 199) name[k++] = *p++;
	name[k] = 0;
	if (!name[0]) { v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters"); return 0; }
	if (!(prog = v_find_program(name))) {
		v_msg("DCL", 'W', "ACTIMAGE", "error activating image %s", name);
		v_msg2("RMS", 'E', "FNF", "file not found");
		return 0;
	}
	v_run_program(prog, p, 0);
	free(prog);
	return 0;
}

/* RX script [arguments]: a STREX script (RX on the PATH or in STREX) */
static int c_rx(v_cmd *c)
{
	const char *p = c->rest ? c->rest : "";
	char *prog = find_rx();
	while (*p == ' ') p++;
	if (!*p) { v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters"); return 0; }
	if (!prog) {
		v_msg("DCL", 'W', "ACTIMAGE", "error activating image RX");
		v_msg2("RMS", 'E', "FNF", "file not found (STREX's RX is not on the PATH)");
		return 0;
	}
	v_run_program(prog, p, 0);
	free(prog);
	return 0;
}

static int c_spawn(v_cmd *c)
{
	const char *p = c->rest ? c->rest : "";
	int nowait = v_qon(c, "NOWAIT");
	char pname[48];
	str o;
	while (*p == ' ') p++;
	if (!self_path) { v_msg("DCL", 'E', "NOSPAWN", "cannot find VSH to spawn"); return 0; }
	snprintf(pname, sizeof pname, "%s_1", v_procname[0] ? v_procname : v_user_name());
	sinit(&o);
	v_shq(&o, self_path);
	if (*p) { sadds(&o, " -c "); v_shq(&o, p); }
	if (nowait) sadds(&o, " &");
	if (!*p || v_q(c, "LOG") != 0) v_msg("DCL", 'S', "SPAWNED", "process %s spawned", pname);
	if (!*p) v_msg("DCL", 'S', "ATTACHED", "terminal now attached to process %s", pname);
	v_run_msh(o.s);
	if (!*p) v_msg("DCL", 'S', "RETURNED", "control returned to process %s", v_procname[0] ? v_procname : v_user_name());
	free(o.s);
	return 0;
}

/* PIPE a | b > file: each part runs in a VSH of its own */
static int c_pipe(v_cmd *c)
{
	const char *p = c->rest ? c->rest : "";
	str o, seg;
	int inq = 0;
	if (!self_path) { v_msg("DCL", 'E', "NOSPAWN", "cannot find VSH"); return 0; }
	sinit(&o);
	sinit(&seg);
	for (;; p++) {
		if (*p == '"') inq = !inq;
		if (!*p || (!inq && (*p == '|' || *p == '>' || *p == '<'))) {
			char *s = seg.s, *e;
			while (*s == ' ') s++;
			e = s + strlen(s);
			while (e > s && e[-1] == ' ') *--e = 0;
			if (*s) {
				v_shq(&o, self_path);
				sadds(&o, " -c ");
				v_shq(&o, s);
			}
			seg.len = 0; seg.s[0] = 0;
			if (!*p) break;
			if (*p == '|') { sadds(&o, " | "); continue; }
			{
				/* a redirection: the file */
				char op[3] = { *p, 0, 0 }, name[400];
				int k = 0;
				char *h;
				if (p[1] == '>') { op[1] = '>'; p++; }
				p++;
				while (*p == ' ') p++;
				while (*p && *p != ' ' && *p != '|' && k < 399) name[k++] = *p++;
				name[k] = 0;
				p--;
				if (!(h = v_host_path(name, 0, "PIPE"))) { free(o.s); free(seg.s); return 0; }
				sadd(&o, ' ');
				sadds(&o, op);
				sadd(&o, ' ');
				v_shq(&o, h);
				free(h);
			}
			continue;
		}
		sadd(&seg, *p);
	}
	v_run_msh(o.s);
	free(o.s);
	free(seg.s);
	return 0;
}

static int c_edit(v_cmd *c)
{
	const char *ed = getenv("EDITOR");
	char *prog = ed && *ed ? find_program(ed) : v_find_program("vi"), *h;
	str o;
	if (!prog) { v_msg("EDIT", 'E', "NOEDITOR", "no editor found (define EDITOR, or put vi in UNIX:)"); return 0; }
	if (!(h = v_host_path(v_p(c, 0), 0, "EDIT"))) { free(prog); return 0; }
	sinit(&o);
	v_shq(&o, prog);
	sadd(&o, ' ');
	v_shq(&o, h);
	v_run_msh(o.s);
	free(o.s);
	free(prog);
	free(h);
	return 0;
}

static int c_monitor(v_cmd *c)
{
	char *prog = v_find_program("top");
	(void)c;
	if (!prog) { v_msg("MONITOR", 'E', "NOTOP", "UNIX:TOP is missing"); return 0; }
	v_run_program(prog, 0, 0);
	free(prog);
	return 0;
}

/* the Unix archivers with DCL qualifiers */
static int v_tool_start(str *o, const char *tool, const char *fac)
{
	char *prog = v_find_program(tool);
	if (!prog) { v_msg(fac, 'E', "NOTOOL", "UNIX:%s is missing", tool); return -1; }
	sinit(o);
	v_shq(o, prog);
	free(prog);
	return 0;
}

static void v_tool_arg(str *o, const char *a) { sadd(o, ' '); v_shq(o, a); }

/* the files of parameter k as host paths (wildcards expanded) */
static int v_tool_files(str *o, v_cmd *c, int k, const char *fac)
{
	strlist f;
	int i;
	linit(&f);
	if (v_files_of(c, k, fac, &f) && !f.n) { lfree(&f); return -1; }
	{
		/* files below the current directory as relative names, so the
		 * archive doesn't hold the whole path */
		v_hpath hp;
		char cw[600];
		size_t l;
		v_cwd(&hp);
		v_join_host(&hp, cw, sizeof cw);
		l = strlen(cw);
		for (i = 0; i < f.n; i++) {
			const char *a = f.v[i];
			if (strlen(a) > l && !strncasecmp(a, cw, l)) a += l;
			v_tool_arg(o, a);
		}
	}
	lfree(&f);
	return 0;
}

static int v_tool_path(str *o, const char *spec, const char *fac)
{
	char *h = v_host_path(spec, 0, fac);
	if (!h) return -1;
	v_tool_arg(o, h);
	free(h);
	return 0;
}

static int c_zip(v_cmd *c)
{
	str o;
	const char *lv = v_qval(c, "LEVEL"), *ex = v_qval(c, "EXCLUDE");
	if (v_tool_start(&o, "zip", "ZIP") < 0) return 0;
	if (v_qon(c, "RECURSE")) v_tool_arg(&o, "-r");
	if (v_qon(c, "QUIET")) v_tool_arg(&o, "-q");
	if (v_qon(c, "DELETE")) v_tool_arg(&o, "-d");
	if (v_qon(c, "JUNK")) v_tool_arg(&o, "-j");
	if (lv) { char l[4]; snprintf(l, sizeof l, "-%c", lv[0]); v_tool_arg(&o, l); }
	if (v_tool_path(&o, v_p(c, 0), "ZIP") < 0) { free(o.s); return 0; }
	if (v_qon(c, "DELETE")) { int i; for (i = 0; i < c->p[1].n; i++) v_tool_arg(&o, c->p[1].v[i]); }
	else if (v_tool_files(&o, c, 1, "ZIP") < 0) { free(o.s); return 0; }
	if (ex) { v_tool_arg(&o, "-x"); v_tool_arg(&o, ex); }
	v_run_msh(o.s);
	free(o.s);
	return 0;
}

static int c_unzip(v_cmd *c)
{
	str o;
	const char *dir = v_qval(c, "DIRECTORY"), *ex = v_qval(c, "EXCLUDE");
	int i;
	if (v_tool_start(&o, "unzip", "UNZIP") < 0) return 0;
	if (v_qon(c, "LIST")) v_tool_arg(&o, "-l");
	if (v_qon(c, "FULL")) v_tool_arg(&o, "-v");
	if (v_qon(c, "TEST")) v_tool_arg(&o, "-t");
	if (v_qon(c, "SCREEN")) v_tool_arg(&o, "-p");
	if (v_q(c, "OVERWRITE") == 1) v_tool_arg(&o, "-o");
	if (v_q(c, "OVERWRITE") == 0) v_tool_arg(&o, "-n");
	if (v_qon(c, "JUNK")) v_tool_arg(&o, "-j");
	if (v_qon(c, "QUIET")) v_tool_arg(&o, "-q");
	if (dir) {
		v_spec sp;
		if (v_parse_spec(dir, &sp) < 0) { v_msg("UNZIP", 'E', "BADDIR", "error in directory name %s", dir); free(o.s); return 0; }
		v_tool_arg(&o, "-d");
		v_tool_arg(&o, sp.dir);
	}
	if (v_tool_path(&o, v_p(c, 0), "UNZIP") < 0) { free(o.s); return 0; }
	for (i = 0; i < c->p[1].n; i++) v_tool_arg(&o, c->p[1].v[i]);
	if (ex) { v_tool_arg(&o, "-x"); v_tool_arg(&o, ex); }
	v_run_msh(o.s);
	free(o.s);
	return 0;
}

static int v_gzip(v_cmd *c, int decompress)
{
	str o;
	const char *lv = v_qval(c, "LEVEL"), *out = v_qval(c, "OUTPUT");
	if (v_tool_start(&o, "gzip", decompress ? "GUNZIP" : "GZIP") < 0) return 0;
	if (decompress || v_qon(c, "DECOMPRESS")) v_tool_arg(&o, "-d");
	if (v_qon(c, "KEEP")) v_tool_arg(&o, "-k");
	if (v_qon(c, "FORCE")) v_tool_arg(&o, "-f");
	if (v_qon(c, "TEST")) v_tool_arg(&o, "-t");
	if (v_qon(c, "LIST")) v_tool_arg(&o, "-l");
	if (v_qon(c, "QUIET")) v_tool_arg(&o, "-q");
	if (v_qon(c, "VERBOSE")) v_tool_arg(&o, "-v");
	if (v_qon(c, "BEST")) v_tool_arg(&o, "-9");
	else if (v_qon(c, "FAST")) v_tool_arg(&o, "-1");
	else if (lv) { char l[4]; snprintf(l, sizeof l, "-%c", lv[0]); v_tool_arg(&o, l); }
	if (out) v_tool_arg(&o, "-c");
	if (v_tool_files(&o, c, 0, decompress ? "GUNZIP" : "GZIP") < 0) { free(o.s); return 0; }
	if (out) {
		char *h = v_host_path(out, 0, "GZIP");
		if (!h) { free(o.s); return 0; }
		sadds(&o, " >");
		v_tool_arg(&o, h);
		free(h);
	}
	v_run_msh(o.s);
	free(o.s);
	return 0;
}

static int c_gzip(v_cmd *c) { return v_gzip(c, 0); }
static int c_gunzip(v_cmd *c) { return v_gzip(c, 1); }

static int c_tar(v_cmd *c)
{
	str o;
	const char *arc = v_p(c, 0), *dir = v_qval(c, "DIRECTORY"), *ex = v_qval(c, "EXCLUDE");
	int mode = v_qon(c, "CREATE") ? 'c' : v_qon(c, "EXTRACT") ? 'x' : 't', i;
	int verbose = v_qon(c, "VERBOSE") || (mode != 't' && !v_qon(c, "QUIET"));
	size_t l = strlen(arc);
	char opt[8];
	if (mode == 'c' && c->np < 2) { v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters"); return 0; }
	if (v_tool_start(&o, "tar", "TAR") < 0) return 0;
	sprintf(opt, "-%c%s%s%s", mode, verbose ? "v" : "",
	        (v_qon(c, "GZIP") || (l > 3 && !strcasecmp(arc + l - 3, ".GZ")) || (l > 4 && !strcasecmp(arc + l - 4, ".TGZ"))) ? "z" : "",
	        mode == 'x' && v_qon(c, "KEEP") ? "k" : "");
	v_tool_arg(&o, opt);
	v_tool_arg(&o, "-f");
	if (v_tool_path(&o, arc, "TAR") < 0) { free(o.s); return 0; }
	if (dir) {
		v_spec sp;
		if (v_parse_spec(dir, &sp) < 0) { v_msg("TAR", 'E', "BADDIR", "error in directory name %s", dir); free(o.s); return 0; }
		v_tool_arg(&o, "-C");
		v_tool_arg(&o, sp.dir);
	}
	if (ex && mode == 'c') { char e[200]; snprintf(e, sizeof e, "--exclude=%s", ex); v_tool_arg(&o, e); }
	if (mode == 'c') { if (v_tool_files(&o, c, 1, "TAR") < 0) { free(o.s); return 0; } }
	else for (i = 0; i < c->p[1].n; i++) v_tool_arg(&o, c->p[1].v[i]);
	v_run_msh(o.s);
	free(o.s);
	return 0;
}

/* ---------------------------------------------------------------- */
/* WAIT, STOP, LOGOUT, RECALL, CONTINUE                               */
/* ---------------------------------------------------------------- */
static int c_wait(v_cmd *c)
{
	long s = v_parse_delta(v_p(c, 0));
	while (s-- > 0 && !got_int) sleep(1);
	got_int = 0;
	v_status = V_SUCCESS;
	return 0;
}

static int c_stop(v_cmd *c)
{
	const char *id = v_qval(c, "IDENTIFICATION");
	if (id) {
		long pid = strtol(id, 0, 16);
		if (sh_kill((pid_t)pid, SIGKILL) < 0) { v_msg("SYSTEM", 'W', "NONEXPR", "nonexistent process"); return 0; }
		v_status = V_SUCCESS;
		return 0;
	}
	if (c->np) {
		procinfo *p;
		int n = proc_list(&p), i, done = 0;
		for (i = 0; i < n; i++) {
			char nm[80], *dot;
			snprintf(nm, sizeof nm, "%s", p[i].name);
			if ((dot = strrchr(nm, '.')) != 0) *dot = 0;
			if (!strcasecmp(nm, v_p(c, 0))) { sh_kill(p[i].pid, SIGKILL); done = 1; }
		}
		if (n >= 0) free(p);
		if (!done) { v_msg("SYSTEM", 'W', "NONEXPR", "nonexistent process"); return 0; }
		v_status = V_SUCCESS;
		return 0;
	}
	/* STOP in a procedure: every procedure ends */
	v_stop_all();
	return 0;
}

static int c_logout(v_cmd *c)
{
	v_logout(v_qon(c, "FULL"));
	return 0;
}

static int c_recall(v_cmd *c)
{
	int i;
	if (v_qon(c, "ALL") || !c->np) {
		for (i = hist_n - 1; i >= 0 && i >= hist_n - 20; i--) printf("%3d %s\n", hist_n - i, history[i]);
		v_status = V_SUCCESS;
		return 0;
	}
	{
		const char *a = v_p(c, 0);
		int n = atoi(a);
		if (n > 0 && n <= hist_n) printf("%s\n", history[hist_n - n]);
		else for (i = hist_n - 1; i >= 0; i--) if (!strncasecmp(history[i], a, strlen(a))) { printf("%s\n", history[i]); break; }
	}
	v_status = V_SUCCESS;
	return 0;
}

static int c_continue(v_cmd *c) { (void)c; v_status = V_SUCCESS; return 0; }

/* ---------------------------------------------------------------- */
/* SET                                                                */
/* ---------------------------------------------------------------- */
static int v_set_default(const char *spec)
{
	v_spec sp;
	int r = v_parse_spec(spec, &sp);
	if (r == -2) { v_msg("SYSTEM", 'W', "NOSUCHDEV", "no such device available"); return 0; }
	if (r < 0 || sp.hasname) { v_msg("DCL", 'W', "DIRECT", "invalid directory syntax - check brackets and other delimiters"); return 0; }
	if (!v_is_dir(sp.dir) || chdir(sp.dir) < 0) {
		char vd[500];
		v_host_to_vmsdir(sp.dir, vd, sizeof vd);
		v_msg("SYSTEM", 'W', "NOSUCHFILE", "no such file");
		v_msg_item(vd);
		return 0;
	}
	set_cwd_vars(0);
	{
		v_hpath hp;
		char d[8];
		v_cwd(&hp);
		if (hp.drive) { sprintf(d, "%c:", hp.drive); v_lnm_set("SYS$DISK", d, 0); }
	}
	v_status = V_SUCCESS;
	return 0;
}

typedef struct { const char *name; const char *quals; } v_sub;

/* "SET DEFAULT [x]" and friends: the keyword (with NO), the rest parsed */
static int v_sub_parse(v_cmd *c, const v_sub *subs, const char *fac, char *kw, int *neg, v_cmd *sc)
{
	const char *p = c->rest ? c->rest : "";
	char word[40], list[600] = "";
	int k = 0, i, r;
	v_verb tmp;
	*neg = 0;
	while (*p == ' ') p++;
	while ((isalnum((unsigned char)*p) || *p == '_' || *p == '$') && k < 39) word[k++] = *p++;
	word[k] = 0;
	if (!word[0]) {
		v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters");
		return -1;
	}
	for (i = 0; subs[i].name; i++) {
		if (i) strcat(list, ",");
		strcat(list, subs[i].name);
	}
	r = v_kw(list, word, kw, 0);
	if (r == 0 && !strncasecmp(word, "NO", 2)) { r = v_kw(list, word + 2, kw, 0); *neg = r == 1; }
	if (r <= 0) {
		v_msg("DCL", 'W', r < 0 ? "ABKEYW" : "IVKEYW", r < 0 ? "ambiguous keyword - supply more characters" :
		      "unrecognized keyword - check validity and spelling");
		v_msg_item(word);
		return -1;
	}
	(void)fac;
	for (i = 0; subs[i].name; i++) if (!strcmp(subs[i].name, kw)) break;
	memset(&tmp, 0, sizeof tmp);
	tmp.name = kw;
	tmp.quals = subs[i].quals;
	tmp.maxp = V_MAXP;
	v_cmd_init(sc);
	/* "SET PROMPT=x" */
	if (*p == '=') {
		str o;
		p = v_token(p + 1, &o, 0);
		ladd(&sc->p[0], o.s);
		sc->np = 1;
	}
	/* qualifiers of the verb (SET/x) count too */
	for (i = 0; i < c->nq && sc->nq < V_MAXQ; i++) {
		sc->q[sc->nq] = c->q[i];
		sc->q[sc->nq].value = c->q[i].value ? xstrdup(c->q[i].value) : 0;
		sc->nq++;
	}
	return v_parse_args(p, &tmp, sc);
}

static const v_sub v_set_subs[] = {
	{ "DEFAULT", "" }, { "PROMPT", "" }, { "VERIFY", "" }, { "ON", "" }, { "PROCESS", "NAME=,PRIORITY=,IDENTIFICATION=" },
	{ "TERMINAL", "WIDTH=,PAGE=,DEVICE_TYPE=,INQUIRE,ECHO,BROADCAST,INVERSE" }, { "CONTROL", "" }, { "MESSAGE", "FACILITY,SEVERITY,IDENTIFICATION,TEXT" },
	{ "SYMBOL", "SCOPE=" }, { 0, 0 }
};

static int c_set(v_cmd *c)
{
	char kw[40];
	int neg;
	v_cmd sc;
	if (v_sub_parse(c, v_set_subs, "SET", kw, &neg, &sc) < 0) return 0;
	if (!strcmp(kw, "DEFAULT")) {
		if (!sc.np) v_msg("DCL", 'W', "INSFPRM", "missing command parameters - supply all required parameters");
		else v_set_default(v_p(&sc, 0));
	} else if (!strcmp(kw, "PROMPT")) {
		snprintf(v_prompt_str, sizeof v_prompt_str, "%s", sc.np ? v_p(&sc, 0) : "$ ");
		v_status = V_SUCCESS;
	} else if (!strcmp(kw, "VERIFY")) { v_verify = !neg; v_status = V_SUCCESS; }
	else if (!strcmp(kw, "ON")) { v_set_on(!neg); v_status = V_SUCCESS; }
	else if (!strcmp(kw, "PROCESS")) {
		const char *n = v_qval(&sc, "NAME");
		if (n) snprintf(v_procname, sizeof v_procname, "%s", n);
		v_status = V_SUCCESS;
	} else if (!strcmp(kw, "TERMINAL") && v_q(&sc, "INVERSE") >= 0) {
		/* SET TERMINAL/[NO]INVERSE: MSTerm's inverse colours for this shell */
		if (getenv("MSTERM")) { printf("\033]777;inverse;%s\007", v_qon(&sc, "INVERSE") ? "on" : "off"); fflush(stdout); }
		v_status = V_SUCCESS;
	} else v_status = V_SUCCESS;                 /* TERMINAL, CONTROL, MESSAGE: nothing to do */
	v_cmd_free(&sc);
	return 0;
}

/* ---------------------------------------------------------------- */
/* SHOW                                                               */
/* ---------------------------------------------------------------- */
static void v_show_sym(const v_sym *y)
{
	const char *eq = y->level < 0 ? "==" : "=";
	char nm[80];
	if (y->minlen) snprintf(nm, sizeof nm, "%.*s*%s", y->minlen, y->name, y->name + y->minlen);
	else snprintf(nm, sizeof nm, "%s", y->name);
	if (y->is_int) {
		long n = v_str_int(y->value);
		printf("  %s %s %ld   Hex = %08lX  Octal = %011lo\n", nm, eq, n, (unsigned long)n, (unsigned long)n);
	} else printf("  %s %s \"%s\"\n", nm, eq, y->value);
}

static void v_show_cpu(unsigned long ticks, long hz, char *out)
{
	unsigned long cs = hz > 0 ? ticks * 100 / (unsigned long)hz : 0;
	sprintf(out, "%lu %02lu:%02lu:%02lu.%02lu", cs / 8640000UL, cs / 360000UL % 24, cs / 6000UL % 60, cs / 100UL % 60, cs % 100);
}

static const v_sub v_show_subs[] = {
	{ "DEFAULT", "" }, { "TIME", "" }, { "DAYTIME", "" }, { "SYSTEM", "FULL,PROCESS" }, { "PROCESS", "ALL,ID=" },
	{ "LOGICAL", "ALL,PROCESS,SYSTEM,FULL" }, { "SYMBOL", "ALL,GLOBAL,LOCAL" }, { "USERS", "" }, { "MEMORY", "" },
	{ "DEVICES", "" }, { "TERMINAL", "" }, { "STATUS", "" }, { "QUOTA", "" }, { "CPU", "" }, { 0, 0 }
};

static int c_show(v_cmd *c)
{
	char kw[40], t[40];
	int neg, i;
	v_cmd sc;
	if (v_sub_parse(c, v_show_subs, "SHOW", kw, &neg, &sc) < 0) return 0;
	v_status = V_SUCCESS;
	if (!strcmp(kw, "DEFAULT")) {
		char d[500];
		v_vms_cwd(d, sizeof d);
		printf("  %s\n", d);
	} else if (!strcmp(kw, "TIME") || !strcmp(kw, "DAYTIME")) {
		v_timestr(time(0), t, 0);
		printf("  %s\n", t);
	} else if (!strcmp(kw, "SYSTEM") || !strcmp(kw, "USERS") || !strcmp(kw, "PROCESS")) {
		procinfo *p;
		int n = proc_list(&p);
		long hz = proc_hz();
		sysinfo_t si;
		sys_info(&si);
		v_timestr(time(0), t, 1);
		if (!strcmp(kw, "PROCESS")) {
			char d[500];
			v_vms_cwd(d, sizeof d);
			printf("\n%s   User: %-12s     Process ID:   %08X\n", t, v_user_name(), (unsigned)getpid());
			printf("%26sNode: %-12s     Process name: \"%s\"\n\n", "", v_node_name(), v_procname[0] ? v_procname : v_user_name());
			printf("Terminal:           TTA0:\n");
			printf("User Identifier:    [%s]\n", v_user_name());
			printf("Base priority:      4\n");
			printf("Default file spec:  %s\n", d);
			printf("Number of Kthreads: 1\n\n");
			printf("Devices allocated:  TTA0:\n");
		} else if (!strcmp(kw, "USERS")) {
			printf("      VSH User Processes at %s\n", t);
			printf("    Total number of users = 1,  number of processes = %d\n\n", n > 0 ? n : 1);
			printf(" Username     Interactive  Subprocess   Batch\n");
			printf(" %-12s %8d\n", v_user_name(), 1);
		} else {
			char up[32] = "";
			if (si.uptime >= 0) sprintf(up, "%ld %02ld:%02ld:%02ld", si.uptime / 86400, si.uptime / 3600 % 24, si.uptime / 60 % 60, si.uptime % 60);
			printf("%s on node %s  %s  Uptime  %s\n", v_sys_version(), v_node_name(), t, up);
			printf("  Pid    Process Name    State  Pri      I/O       CPU       Page flts  Pages\n");
			for (i = 0; i < n; i++) {
				char cpu[32], nm[32];
				const char *st = p[i].state == 'R' ? "CUR" : p[i].state == 'S' ? "LEF" : p[i].state == 'T' ? "SUSP" :
				                 p[i].state == 'Z' ? "MUTEX" : "HIB";
				snprintf(nm, sizeof nm, "%s", p[i].name);
				v_upcase(nm);
				v_show_cpu(p[i].have_ticks ? p[i].ticks : 0, hz, cpu);
				printf("%08X %-15.15s %-5s %4d %8d %16s %8d %6ld\n", (unsigned)p[i].pid, nm, st, p[i].pri, 0, cpu, 0,
				       p[i].mem >= 0 ? (p[i].mem + 511) / 512 : 0L);
			}
		}
		if (n >= 0) free(p);
	} else if (!strcmp(kw, "LOGICAL")) {
		if (sc.np) {
			for (i = 0; i < sc.p[0].n; i++) {
				v_lnm *l = v_lnm_find(sc.p[0].v[i]);
				if (!l) { v_msg("SHOW", 'S', "NOTRAN", "no translation for logical name %s", sc.p[0].v[i]); continue; }
				printf("   \"%s\" = \"%s\" (%s)\n", l->name, l->value, l->system ? "LNM$SYSTEM_TABLE" : "LNM$PROCESS_TABLE");
			}
		} else {
			int sys;
			for (sys = 0; sys < 2; sys++) {
				if (sys == 0 && v_qon(&sc, "SYSTEM")) continue;
				if (sys == 1 && v_qon(&sc, "PROCESS")) continue;
				printf("\n(%s)\n\n", sys ? "LNM$SYSTEM_TABLE" : "LNM$PROCESS_TABLE");
				for (i = 0; i < v_nlnm; i++)
					if (v_lnms[i].system == sys) printf("  \"%s\" = \"%s\"\n", v_lnms[i].name, v_lnms[i].value);
			}
		}
	} else if (!strcmp(kw, "SYMBOL")) {
		int global = v_qon(&sc, "GLOBAL"), local = v_qon(&sc, "LOCAL");
		if (v_qon(&sc, "ALL") || !sc.np) {
			for (i = 0; i < v_nsym; i++) {
				if (global && v_syms[i].level >= 0) continue;
				if (local && v_syms[i].level < 0) continue;
				if (!global && !local && v_syms[i].level >= 0 && v_syms[i].level != v_level) continue;
				v_show_sym(&v_syms[i]);
			}
			if (!global && !local) {
				printf("  $STATUS == \"%%X%08lX\"\n  $SEVERITY == \"%ld\"\n", v_status, v_status & 7);
			}
		} else
			for (i = 0; i < sc.p[0].n; i++) {
				v_sym *y = v_sym_find(sc.p[0].v[i], global ? 1 : local ? 2 : 0);
				if (!strcasecmp(sc.p[0].v[i], "$STATUS")) { printf("  $STATUS == \"%%X%08lX\"\n", v_status); continue; }
				if (!strcasecmp(sc.p[0].v[i], "$SEVERITY")) { printf("  $SEVERITY == \"%ld\"\n", v_status & 7); continue; }
				if (!y) {
					v_msg("DCL", 'W', "UNDSYM", "undefined symbol - check validity and spelling");
					v_msg_item(sc.p[0].v[i]);
					break;
				}
				v_show_sym(y);
			}
	} else if (!strcmp(kw, "MEMORY")) {
		sysinfo_t si;
		sys_info(&si);
		v_timestr(time(0), t, 1);
		printf("              System Memory Resources on %s\n\n", t);
		printf("Physical Memory Usage (bytes):     Total        Free      In Use\n");
		printf("  Main Memory                 %10ld  %10ld  %10ld\n", si.mem_total, si.mem_free,
		       si.mem_total >= 0 && si.mem_free >= 0 ? si.mem_total - si.mem_free : -1L);
		if (si.st_free >= 0) printf("  Largest free ST RAM block   %10s  %10ld\n", "", si.st_free);
		if (si.alt_free > 0) printf("  Largest free alternate RAM  %10s  %10ld\n", "", si.alt_free);
	} else if (!strcmp(kw, "DEVICES")) {
		printf("Device                  Device           Error    Volume         Free  Trans Mnt\n");
		printf(" Name                   Status           Count     Label        Blocks Count Cnt\n");
#ifdef __MINT__
		{
			long map = Drvmap();
			for (i = 0; i < 26; i++) {
				if (!(map & (1L << i))) continue;
				if (i < 2) { printf("%c:                      Online               0\n", 'A' + i); continue; }
				{
					_DISKINFO di;
					char lab[40] = "";
					char root[8];
					long fr = -1;
					sprintf(root, "%c:\\", 'A' + i);
					if (Dfree(&di, i + 1) == 0) fr = (long)di.b_free * (long)di.b_clsiz * (long)di.b_secsiz / 512;
					Dreadlabel(root, lab, sizeof lab);
					printf("%c:                      Mounted              0  %-12s %10ld     1   1\n", 'A' + i, lab, fr);
				}
			}
		}
#else
		printf("ROOT:                   Mounted              0  %-12s %10s     1   1\n", "ROOT", "-");
#endif
	} else if (!strcmp(kw, "TERMINAL")) {
		int cols = getenv("COLUMNS") ? atoi(getenv("COLUMNS")) : 80, rows = 25;
		const char *l = getenv("LINES");
		if (l) rows = atoi(l);
		printf("Terminal: _TTA0:      Device_Type: VT52          Owner: %s\n\n", v_user_name());
		printf("   Input:    9600      LFfill:  0      Width: %3d      Parity: None\n", cols);
		printf("   Output:   9600      CRfill:  0      Page:  %3d\n", rows);
	} else if (!strcmp(kw, "STATUS")) {
		v_timestr(time(0), t, 1);
		printf("Status on %s   Elapsed CPU :  0 00:00:00.00\n", t);
		printf("Buff. I/O :        0    Cur. ws. :      0    Open files :  0\n");
		printf("Dir. I/O :         0    Phys. Mem. :    0    Page Faults : 0\n");
	} else if (!strcmp(kw, "QUOTA")) {
		printf("  User [%s] has no disk quota on the TOS and MiNT drives\n", v_user_name());
	} else if (!strcmp(kw, "CPU")) {
		printf("%s, an Atari with a 680x0 processor\n", v_node_name());
	}
	v_cmd_free(&sc);
	return 0;
}

/* TUTORIAL: the safe guided tour (UNIX:TUTORIAL, in a practice folder) */
static int c_tutorial(v_cmd *c)
{
	char u[500], *prog;
	str o;
	snprintf(u, sizeof u, "%sBIN/tutorial", v_base);
	prog = find_program(u);
	if (!prog) prog = find_program("tutorial");
	if (!prog) {
		v_msg("DCL", 'W', "ACTIMAGE", "error activating image TUTORIAL");
		v_msg2("RMS", 'E', "FNF", "file not found");
		return 0;
	}
	sinit(&o);
	v_shq(&o, prog);
	sadds(&o, " vsh");
	if (c->np) { sadd(&o, ' '); v_shq(&o, v_p(c, 0)); }
	v_run_msh(o.s);
	free(o.s);
	free(prog);
	return 0;
}

/* SELFTEST[/ALL][/PERFORMANCE]: MSHELL's selftest with VSH's own tests */
static int c_selftest(v_cmd *c)
{
	char u[500], *prog;
	str o;
	snprintf(u, sizeof u, "%sBIN/selftest", v_base);
	prog = find_program(u);
	if (!prog) prog = find_program("selftest");
	if (!prog) {
		v_msg("DCL", 'W', "ACTIMAGE", "error activating image SELFTEST");
		v_msg2("RMS", 'E', "FNF", "file not found");
		return 0;
	}
	sinit(&o);
	v_shq(&o, prog);
	if (v_qon(c, "PERFORMANCE")) sadds(&o, " -p");
	else if (!v_qon(c, "ALL")) sadds(&o, " vsh");
	v_run_msh(o.s);
	free(o.s);
	free(prog);
	return 0;
}

/* CLEAR[/KEEP]: the screen and (in MSTerm) the scroll-back */
static int c_clear(v_cmd *c)
{
	fflush(stdout);
	put("\033E");
	if (getenv("MSTERM") && !v_qon(c, "KEEP")) put("\033]777;clearsb\007");
	v_status = V_SUCCESS;
	return 0;
}
