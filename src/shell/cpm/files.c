/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cpm/files.c - the CP/M utilities kept as programs of their own in
 * MSHELL\CPM\CMD (as CP/M kept its transient commands on disk), so the
 * shell stays small: PIP, STAT, DUMP, SHOW and HELP.  The CCP's own
 * commands (DIR, ERA, REN, TYPE, USER) stay in the shell.  Built from
 * cpm/ext.c.
 */

static int cm_dump(char *t)
{
	char w[200], dir[420];
	const char *p = t;
	c_fspec f;
	strlist l;
	int i;
	if (!c_word(&p, w, sizeof w) || c_parse(w, &f) < 0 || !f.named) { c_bad("DUMP", w); return 1; }
	if (!c_need(f.d)) return 1;
	linit(&l);
	if (!c_files(f.d, f.u, &f, 2, &l, 0)) {
		printf("No File\n");
		lfree(&l);
		c_rc = 1;
		return 1;
	}
	c_dir(f.d, f.u, dir, sizeof dir);
	for (i = 0; i < l.n && !got_int; i++) {
		char hp[600];
		unsigned char b[16];
		long addr = 0;
		size_t n, k;
		FILE *in;
		snprintf(hp, sizeof hp, "%s%s", dir, l.v[i]);
		if (!(in = fopen(hp, "rb"))) continue;
		while (!got_int && (n = fread(b, 1, 16, in)) > 0) {
			printf("%04lX: ", addr);
			for (k = 0; k < 16; k++) { if (k < n) printf("%02X ", b[k]); else printf("   "); }
			putchar(' ');
			for (k = 0; k < n; k++) putchar(b[k] >= 32 && b[k] < 127 ? b[k] : '.');
			putchar('\n');
			addr += (long)n;
		}
		fclose(in);
	}
	lfree(&l);
	return 0;
}

/* ---------------------------------------------------------------- */
/* STAT and SHOW                                                      */
/* ---------------------------------------------------------------- */
static void c_space_line(int d, int show_style)
{
	long fk, tk;
	char n[24];
	if (c_space(d, &fk, &tk) < 0) fk = 0;
	if (show_style) {
		c_commas(fk, n);
		printf("%c: %s, Space: %9sk\n", 'A' + d, c_ro[d] ? "RO" : "RW", n);
	} else printf("%c: %s, Space: %ldk\n", 'A' + d, c_ro[d] ? "R/O" : "R/W", fk);
}

static void c_dsk(int d)
{
	long fk, tk;
	if (c_space(d, &fk, &tk) < 0) tk = 0;
	printf("    %c: Drive Characteristics\n", 'A' + d);
	printf("%7ld: 128 Byte Record Capacity\n", tk * 8);
	printf("%7ld: Kilobyte Drive  Capacity\n", tk);
	printf("%7d: 32  Byte Directory Entries\n", 512);
	printf("%7d: Checked  Directory Entries\n", 0);
	printf("%7d: Records/ Extent\n", 128);
	printf("%7d: Records/ Block\n", 8);
	printf("%7d: Sectors/ Track\n", 9);
	printf("%7d: Reserved Tracks\n", 0);
	printf("   (%s)\n", c_mnt[d]);
}

/* the user areas of drive d holding files (and how many) */
static int c_users(int d, int *count)
{
	c_fspec all;
	int u, mask = 0;
	memset(&all, 0, sizeof all);
	for (u = 0; u < 16; u++) {
		strlist l;
		linit(&l);
		count[u] = c_files(d, u, &all, 2, &l, 0);
		if (count[u]) mask |= 1 << u;
		lfree(&l);
	}
	return mask;
}

static int cm_stat(char *t)
{
	char w[200], *dollar;
	const char *p;
	c_fspec f;
	int d, cnt[16];
	while (*t == ' ') t++;
	c_upper(t);
	if (!*t) {
		for (d = 0; d < C_NDRV; d++) if (c_mnt[d]) c_space_line(d, 0);
		return 0;
	}
	if (!strcmp(t, "DSK:") || (isalpha((unsigned char)t[0]) && t[1] == ':' && !strcmp(t + 2, "DSK:"))) {
		if (t[0] == 'D' && t[1] == 'S') { for (d = 0; d < C_NDRV; d++) if (c_mnt[d]) c_dsk(d); }
		else if (c_need(t[0] - 'A')) c_dsk(t[0] - 'A');
		return 0;
	}
	if (!strcmp(t, "USR:")) {
		int u, m = c_users(c_drv, cnt);
		printf("Active User : %2d\nActive Files:", c_usr);
		for (u = 0; u < 16; u++) if (m & (1 << u)) printf(" %2d", u);
		putchar('\n');
		return 0;
	}
	if (!strcmp(t, "DEV:")) {
		printf("CON: is TTY:\nRDR: is TTY:\nPUN: is TTY:\nLST: is LPT:\n");
		return 0;
	}
	if (!strcmp(t, "VAL:")) {
		printf("Temp R/O Disk:  d:=R/O\n");
		printf("Set Indicator:  d:filename.typ $R/O $R/W $SYS $DIR\n");
		printf("Disk Status  :  DSK: d:DSK:\n");
		printf("User Status  :  USR:\n");
		printf("Iobyte Assign:  DEV: (shown only)\n");
		return 0;
	}
	if (isalpha((unsigned char)t[0]) && t[1] == ':' && t[2] == '=') {
		d = t[0] - 'A';
		if (!c_need(d)) return 1;
		if (!strcmp(t + 3, "R/O") || !strcmp(t + 3, "RO")) c_ro[d] = 1;
		else if (!strcmp(t + 3, "R/W") || !strcmp(t + 3, "RW")) c_ro[d] = 0;
		else { c_bad("STAT", t); return 1; }
		return 0;
	}
	if (isalpha((unsigned char)t[0]) && t[1] == ':' && !t[2]) {
		long fk, tk;
		d = t[0] - 'A';
		if (!c_need(d)) return 1;
		c_space(d, &fk, &tk);
		printf("Bytes Remaining On %c: %ldk\n", 'A' + d, fk);
		return 0;
	}
	/* files, and maybe $R/O $R/W $SYS $DIR */
	dollar = strchr(t, '$');
	if (dollar) *dollar++ = 0;
	p = t;
	c_word(&p, w, sizeof w);
	if (c_parse(w, &f) < 0 || !f.named) { c_bad("STAT", w); return 1; }
	if (!c_need(f.d)) return 1;
	{
		strlist l;
		char dir[420];
		int i;
		linit(&l);
		if (!c_files(f.d, f.u, &f, 2, &l, 0)) {
			printf("File Not Found\n");
			lfree(&l);
			c_rc = 1;
			return 1;
		}
		c_dir(f.d, f.u, dir, sizeof dir);
		if (dollar) {
			int ro = !strcmp(dollar, "R/O") || !strcmp(dollar, "RO");
			int rw = !strcmp(dollar, "R/W") || !strcmp(dollar, "RW");
			int sy = !strcmp(dollar, "SYS"), di = !strcmp(dollar, "DIR");
			if (!ro && !rw && !sy && !di) { c_bad("STAT", dollar); lfree(&l); return 1; }
			if (!c_rw(f.d)) { lfree(&l); return 1; }
			for (i = 0; i < l.n; i++) {
				char hp[600], cn[40];
				snprintf(hp, sizeof hp, "%s%s", dir, l.v[i]);
				c_cpmname(l.v[i], cn, sizeof cn);
				if (ro || rw) c_set_ro(hp, ro);
				else c_set_sys(hp, sy);
				printf("%s set to %s\n", cn, ro ? "R/O" : rw ? "R/W" : sy ? "SYS" : "DIR");
			}
		} else {
			long fk, tk;
			printf(" Recs  Bytes  Ext Acc\n");
			for (i = 0; i < l.n && !got_int; i++) {
				char hp[600], cn[40];
				long sz, recs;
				int sys;
				snprintf(hp, sizeof hp, "%s%s", dir, l.v[i]);
				sz = c_fsize(hp);
				if (sz < 0) sz = 0;
				recs = (sz + 127) / 128;
				sys = c_is_sys(hp);
				c_cpmname(l.v[i], cn, sizeof cn);
				printf("%5ld %5ldk %4ld %s %c:%s%s%s\n", recs, (sz + 1023) / 1024, recs / 128 + 1,
				       c_is_ro(hp) ? "R/O" : "R/W", 'A' + f.d, sys ? "(" : "", cn, sys ? ")" : "");
			}
			c_space(f.d, &fk, &tk);
			printf("Bytes Remaining On %c: %ldk\n", 'A' + f.d, fk);
		}
		lfree(&l);
	}
	return 0;
}

static int cm_show(char *t)
{
	char opts[80], w[20];
	const char *p = t;
	int d = -1, k, cnt[16];
	c_opts(t, opts, sizeof opts);
	if (c_word(&p, w, sizeof w)) {
		c_upper(w);
		if (!isalpha((unsigned char)w[0]) || w[1] != ':' || w[2]) { c_bad("SHOW", w); return 1; }
		d = w[0] - 'A';
		if (!c_need(d)) return 1;
	}
	if (c_opt(opts, "USERS", 0, 0)) {
		int u, m;
		if (d < 0) d = c_drv;
		m = c_users(d, cnt);
		printf("%c: Active User :%3d\n%c: Active Files:", 'A' + d, c_usr, 'A' + d);
		for (u = 0; u < 16; u++) if (m & (1 << u)) printf("%4d", u);
		printf("\n%c: # of files  :", 'A' + d);
		for (u = 0; u < 16; u++) if (m & (1 << u)) printf("%4d", cnt[u]);
		putchar('\n');
		return 0;
	}
	if (c_opt(opts, "DRIVE", 0, 0)) {
		c_dsk(d < 0 ? c_drv : d);
		return 0;
	}
	if (c_opt(opts, "LABEL", 0, 0)) {
		k = d < 0 ? c_drv : d;
		printf("Label for drive %c:\n%s\n", 'A' + k, c_mnt[k]);
		return 0;
	}
	if (d >= 0) c_space_line(d, 1);
	else for (k = 0; k < C_NDRV; k++) if (c_mnt[k]) c_space_line(k, 1);
	return 0;
}

/* ---------------------------------------------------------------- */
/* PIP                                                                */
/* ---------------------------------------------------------------- */
enum { PD_FILE, PD_CON, PD_LST, PD_NUL };

static int c_pip_dev(const char *s)
{
	if (!strcmp(s, "CON:") || !strcmp(s, "TTY:") || !strcmp(s, "CRT:") || !strcmp(s, "RDR:")) return PD_CON;
	if (!strcmp(s, "LST:") || !strcmp(s, "PRN:") || !strcmp(s, "LPT:")) return PD_LST;
	if (!strcmp(s, "NUL:") || !strcmp(s, "PUN:") || !strcmp(s, "EOF:")) return PD_NUL;
	return PD_FILE;
}

/* a PIP option letter, with its number: [G3 V] */
static int c_popt(const char *o, int letter, int *num)
{
	for (; *o; o++) {
		if (*o == 'Q' || *o == 'S') {             /* Q and S take a string up to ^Z */
			while (*o && *o != 26) o++;
			if (!*o) break;
			continue;
		}
		if (*o == letter) {
			if (num) *num = isdigit((unsigned char)o[1]) ? atoi(o + 1) : -1;
			return 1;
		}
	}
	return 0;
}

/* "text[opts]" -> text, opts (upper case) */
static void c_pip_split(const char *in, char *txt, int tmax, char *opts, int omax)
{
	const char *b = strchr(in, '[');
	int n = 0;
	while (*in == ' ') in++;
	if (b) {
		snprintf(txt, tmax, "%.*s", (int)(b - in), in);
		for (b++; *b && *b != ']' && n < omax - 1; b++) if (*b != ' ') opts[n++] = (char)toupper((unsigned char)*b);
	} else snprintf(txt, tmax, "%s", in);
	opts[n] = 0;
	for (n = (int)strlen(txt); n > 0 && txt[n - 1] == ' '; n--) txt[n - 1] = 0;
	c_upper(txt);
}

/* copy one source into an open output; text options as PIP has them */
static int c_pip_copy(FILE *out, FILE *in, const char *opts, long *line)
{
	int echo = c_popt(opts, 'E', 0), num = 0, up = c_popt(opts, 'U', 0), lo = c_popt(opts, 'L', 0);
	int n2 = 0, ch, bol = 1;
	if (c_popt(opts, 'N', &n2)) num = n2 == 2 ? 2 : 1;
	if (!echo && !num && !up && !lo) {
		char buf[4096];
		size_t n;
		while (!got_int && (n = fread(buf, 1, sizeof buf, in)) > 0)
			if (fwrite(buf, 1, n, out) != n) return -1;
		return got_int ? -1 : 0;
	}
	while (!got_int && (ch = getc(in)) != EOF) {
		if (ch == 26) break;
		if (bol && num) {
			++*line;
			if (num == 2) fprintf(out, "%06ld\t", *line);
			else fprintf(out, "%6ld: ", *line);
			if (echo && out != stdout) { if (num == 2) printf("%06ld\t", *line); else printf("%6ld: ", *line); }
		}
		if (up) ch = toupper(ch);
		if (lo) ch = tolower(ch);
		putc(ch, out);
		if (echo && out != stdout) putchar(ch);
		bol = ch == '\n';
	}
	return ferror(out) || got_int ? -1 : 0;
}

/* the terminal as a source: lines up to ^Z (or ^D).  ^Z would stop a
 * program in a Unix terminal: it is switched off meanwhile. */
static int c_pip_con(FILE *out)
{
	char l[512];
#ifdef VSUSP
	struct termios ot, nt;
	int have = isatty(0) && tcgetattr(0, &ot) == 0;
	if (have) {
		nt = ot;
#ifdef _POSIX_VDISABLE
		nt.c_cc[VSUSP] = _POSIX_VDISABLE;
#else
		nt.c_cc[VSUSP] = 0;
#endif
		tcsetattr(0, TCSANOW, &nt);
	}
#endif
	while (!got_int && c_read_tty(l, sizeof l) >= 0) {
		char *z = strchr(l, 26);
		if (z) { *z = 0; fputs(l, out); break; }
		fputs(l, out);
		putc('\n', out);
	}
#ifdef VSUSP
	if (have) tcsetattr(0, TCSANOW, &ot);
#endif
	return 0;
}

static FILE *c_lst_open(void)
{
	const char *p = getenv("CPM_LST");
#ifdef __MINT__
	if (!p || !*p) p = "u:/dev/prn";
#endif
	return p && *p ? fopen(p, "w") : 0;
}

static int c_same_file(const char *a, const char *b)
{
	struct stat x, y;
	if (stat(a, &x) < 0 || stat(b, &y) < 0) return 0;
#ifdef __MINT__
	return !strcasecmp(a, b);
#else
	return x.st_dev == y.st_dev && x.st_ino == y.st_ino;
#endif
}

static int c_verify(const char *a, const char *b)
{
	FILE *x = fopen(a, "rb"), *y = fopen(b, "rb");
	int ca, cb, ok = x && y;
	while (ok) {
		ca = getc(x);
		cb = getc(y);
		if (ca != cb) ok = 0;
		if (ca == EOF) break;
	}
	if (x) fclose(x);
	if (y) fclose(y);
	return ok;
}

/* write the destination: through NAME.$$$, then renamed as PIP does */
static int c_pip_finish(const char *tmp, const char *dest, const char *dopts)
{
	if (c_fsize(dest) >= 0) {
		if (c_is_ro(dest) && !c_popt(dopts, 'W', 0)) {
			if (!c_yes("DESTINATION IS R/O, DELETE (Y/N)?")) {
				printf("**NOT DELETED**\n");
				unlink(tmp);
				return -1;
			}
		}
		c_set_ro(dest, 0);
		unlink(dest);
	}
	if (rename(tmp, dest) < 0) {
		printf("DISK WRITE ERROR: %s\n", dest);
		unlink(tmp);
		return -1;
	}
	return 0;
}

typedef struct { int dev; c_fspec f; char opts[40], text[200]; } c_psrc;

static int c_pip_one(const char *cmdline)
{
	char cmd[600], dtxt[200], dopts[40], *eq, *s;
	c_psrc src[16];
	c_fspec df;
	int ns = 0, i, j, ddev, dg = -1, du, line_ok = 1;
	long line = 0;
	snprintf(cmd, sizeof cmd, "%s", cmdline);
	eq = strchr(cmd, '=');
	if (!eq) eq = strchr(cmd, '_');
	if (!eq) { printf("INVALID FORMAT\n"); c_rc = 1; return 1; }
	*eq = 0;
	c_pip_split(cmd, dtxt, sizeof dtxt, dopts, sizeof dopts);
	/* the sources, split at commas outside [ ] */
	for (s = eq + 1; *s && ns < 16; ) {
		char part[260];
		int n = 0, br = 0;
		while (*s && (br || *s != ',')) {
			if (*s == '[') br = 1;
			if (*s == ']') br = 0;
			if (n < 259) part[n++] = *s;
			s++;
		}
		part[n] = 0;
		if (*s == ',') s++;
		c_pip_split(part, src[ns].text, sizeof src[ns].text, src[ns].opts, sizeof src[ns].opts);
		if (!src[ns].text[0]) continue;
		src[ns].dev = c_pip_dev(src[ns].text);
		if (src[ns].dev == PD_FILE) {
			int g;
			if (c_parse(src[ns].text, &src[ns].f) < 0 || !src[ns].f.named) { printf("INVALID FORMAT: %s\n", src[ns].text); c_rc = 1; return 1; }
			if (c_popt(src[ns].opts, 'G', &g) && g >= 0 && g < 16) src[ns].f.u = g;
			if (!c_need(src[ns].f.d)) return 1;
		} else if (src[ns].dev == PD_LST) { printf("INVALID SOURCE: %s\n", src[ns].text); c_rc = 1; return 1; }
		ns++;
	}
	if (!ns) { printf("INVALID FORMAT\n"); c_rc = 1; return 1; }
	ddev = c_pip_dev(dtxt);
	memset(&df, 0, sizeof df);
	if (ddev == PD_FILE) {
		if (!dtxt[0] || c_parse(dtxt, &df) < 0 || df.wild) { printf("INVALID FORMAT\n"); c_rc = 1; return 1; }
		if (c_popt(dopts, 'G', &dg) && dg >= 0 && dg < 16) df.u = dg;
		if (!c_need(df.d) || !c_rw(df.d)) return 1;
		c_make_user(df.d, df.u);
	}
	du = df.u;

	/* to a drive (no file name): each file under its own name */
	if (ddev == PD_FILE && !df.named) {
		char ddir[420];
		int many = 0;
		c_dir(df.d, du, ddir, sizeof ddir);
		for (i = 0; i < ns && !got_int; i++) {
			strlist l;
			char sdir[420];
			if (src[i].dev != PD_FILE) { printf("INVALID FORMAT\n"); c_rc = 1; return 1; }
			linit(&l);
			if (!c_files(src[i].f.d, src[i].f.u, &src[i].f, c_popt(src[i].opts, 'R', 0) ? 2 : 0, &l, 0)) {
				printf("NO FILE: %s\n", src[i].text);
				c_rc = 1;
				lfree(&l);
				continue;
			}
			c_dir(src[i].f.d, src[i].f.u, sdir, sizeof sdir);
			if (src[i].f.wild && !many) { printf("COPYING -\n"); many = 1; }
			for (j = 0; j < l.n && !got_int; j++) {
				char sp[600], dp[600], tp[600], cn[40];
				FILE *in, *out;
				c_cpmname(l.v[j], cn, sizeof cn);
				snprintf(sp, sizeof sp, "%s%s", sdir, l.v[j]);
				{
					char *ex = c_find(df.d, du, cn);
					if (ex) { snprintf(dp, sizeof dp, "%s", ex); free(ex); }
					else snprintf(dp, sizeof dp, "%s%s", ddir, cn);
				}
				if (c_same_file(sp, dp)) { printf("CANNOT COPY ONTO ITSELF: %s\n", cn); c_rc = 1; continue; }
				if (many) printf("%s\n", cn);
				snprintf(tp, sizeof tp, "%s%.8s.$$$", ddir, cn);
				if (strchr(tp + strlen(ddir), '.') != strrchr(tp + strlen(ddir), '.')) {
					char *dot = strchr(tp + strlen(ddir), '.');
					strcpy(dot, ".$$$");
				}
				if (!(in = fopen(sp, "rb"))) { printf("NO FILE: %s\n", cn); c_rc = 1; continue; }
				if (!(out = fopen(tp, "wb"))) { fclose(in); printf("NO DIRECTORY SPACE\n"); c_rc = 1; return 1; }
				line = 0;
				line_ok = c_pip_copy(out, in, src[i].opts, &line) == 0;
				fclose(in);
				if (fclose(out) != 0) line_ok = 0;
				if (!line_ok) { unlink(tp); printf(got_int ? "ABORTED\n" : "DISK WRITE ERROR\n"); c_rc = 1; lfree(&l); return 1; }
				if (c_pip_finish(tp, dp, dopts) == 0 && c_popt(src[i].opts, 'V', 0) && !c_verify(sp, dp)) {
					printf("VERIFY ERROR: %s\n", cn);
					c_rc = 1;
				}
			}
			lfree(&l);
		}
		return 0;
	}

	/* to one file or a device: everything, one after another */
	{
		FILE *out = 0;
		char ddir[420], dp[600], tp[600];
		int ok = 1, nfound = 0;
		if (ddev == PD_CON) out = stdout;
		else if (ddev == PD_NUL) out = fopen(
#ifdef __MINT__
		                                    "u:/dev/null"
#else
		                                    "/dev/null"
#endif
		                                    , "w");
		else if (ddev == PD_LST) {
			if (!(out = c_lst_open())) { printf("LST: NOT READY\n"); c_rc = 1; return 1; }
		} else {
			char cn[80], *ex;
			c_dir(df.d, du, ddir, sizeof ddir);
			snprintf(cn, sizeof cn, df.type[0] ? "%s.%s" : "%s", df.name, df.type);
			ex = c_find(df.d, du, cn);
			if (ex) { snprintf(dp, sizeof dp, "%s", ex); free(ex); }
			else snprintf(dp, sizeof dp, "%s%s", ddir, cn);
			snprintf(tp, sizeof tp, "%s%.8s.$$$", ddir, df.name);
			if (!(out = fopen(tp, "wb"))) { printf("NO DIRECTORY SPACE\n"); c_rc = 1; return 1; }
		}
		if (!out) { c_rc = 1; return 1; }
		for (i = 0; i < ns && ok && !got_int; i++) {
			if (src[i].dev == PD_CON) { c_pip_con(out); nfound++; continue; }
			if (src[i].dev == PD_NUL) continue;
			{
				strlist l;
				char sdir[420];
				linit(&l);
				if (!c_files(src[i].f.d, src[i].f.u, &src[i].f, c_popt(src[i].opts, 'R', 0) ? 2 : 0, &l, 0)) {
					printf("NO FILE: %s\n", src[i].text);
					c_rc = 1;
					lfree(&l);
					ok = 0;
					break;
				}
				c_dir(src[i].f.d, src[i].f.u, sdir, sizeof sdir);
				for (j = 0; j < l.n && ok && !got_int; j++) {
					char sp[600];
					FILE *in;
					snprintf(sp, sizeof sp, "%s%s", sdir, l.v[j]);
					if (ddev == PD_FILE && c_same_file(sp, dp)) { printf("CANNOT COPY ONTO ITSELF\n"); ok = 0; break; }
					if (!(in = fopen(sp, "rb"))) continue;
					if (c_pip_copy(out, in, src[i].opts, &line) < 0) ok = 0;
					fclose(in);
					nfound++;
				}
				lfree(&l);
			}
		}
		if (out == stdout) fflush(stdout);
		else if (fclose(out) != 0) ok = 0;
		if (ddev == PD_FILE) {
			if (!ok || !nfound) { unlink(tp); if (ok) printf("NO FILE\n"); else if (got_int) printf("ABORTED\n"); c_rc = 1; return 1; }
			if (c_pip_finish(tp, dp, dopts) == 0 && ns == 1 && src[0].dev == PD_FILE && !src[0].f.wild &&
			    c_popt(src[0].opts, 'V', 0)) {
				char *sp = c_find(src[0].f.d, src[0].f.u, src[0].text + (src[0].f.drive_given ? 2 : 0));
				if (sp && !c_verify(sp, dp)) { printf("VERIFY ERROR\n"); c_rc = 1; }
				free(sp);
			}
		}
		if (!ok) c_rc = 1;
	}
	return 0;
}

static int cm_pip(char *t)
{
	char l[400];
	while (*t == ' ') t++;
	if (*t) return c_pip_one(t);
	/* PIP alone: a "*" prompt, until an empty line */
	for (;;) {
		printf("*");
		if (c_read_tty(l, sizeof l) <= 0 || got_int) break;
		c_pip_one(l);
	}
	return 0;
}

/* HELP: the list of commands, or the usage and help of one */
static int cm_help(char *t)
{
	char w[40];
	const char *p = t;
	int i;
	if (c_word(&p, w, sizeof w)) {
		c_upper(w);
		for (i = 0; c_cmds[i].name; i++)
			if (!strcmp(c_cmds[i].name, w)) {
				const char *h = c_cmds[i].help;
				printf("\n%s\n\n", c_cmds[i].use);
				while (*h) {
					/* lines of up to 74 characters, broken at blanks */
					int n = (int)strlen(h), k = n;
					if (n > 74) { for (k = 74; k > 0 && h[k] != ' '; k--) ; if (!k) k = 74; }
					printf("  %.*s\n", k, h);
					h += k;
					while (*h == ' ') h++;
				}
				putchar('\n');
				return 0;
			}
		if (!strcmp(w, "DRIVES") || !strcmp(w, "USERS")) {
			printf("\nDrives A: to P: are Atari folders (MOUNT lists them); user area 0 is the\n"
			       "folder itself, user areas 1 to 15 its sub-folders 1 to 15.  d: alone\n"
			       "changes drive.  In a program's arguments B:FILE.TXT is that file's Atari path.\n\n");
			return 0;
		}
		printf("No help for %s\n", w);
		return 1;
	}
	printf("\nCommands (HELP command for more; HELP DRIVES about drives):\n\n");
	for (i = 0; c_cmds[i].name; i++) printf("  %-8s%s\n", c_cmds[i].name, c_cmds[i].use + strlen(c_cmds[i].name));
	printf("\n  d:      changes drive\n");
	printf("  name    runs a program (or name.SUB) from the drive, user 0, the SETDEF\n"
	       "          drives, then the Atari PATH\n\n");
	return 0;
}
