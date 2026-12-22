/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cpm/cmds.c - the commands of CPM, the CP/M-style shell: the CCP's own
 * (DIR, ERA, REN, TYPE, USER and drive changes), the CP/M 2.2 and 3
 * utilities it has built in (STAT, PIP, SUBMIT, DUMP, SHOW, SETDEF,
 * DATE, ED, HELP), MOUNT and EXIT, programs ("transients") and SUBMIT
 * files, and what msh calls (prompt, title, completion, start-up).
 *
 * Included by msh.c after cpm/ccp.c.
 */

static int c_exec_line(const char *line);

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

/* ---------------------------------------------------------------- */
/* DIR, DIRSYS                                                        */
/* ---------------------------------------------------------------- */
static int c_dir_run(char *t, int sys)
{
	char opts[80], w[200], dn[40], v[16];
	const char *p = t;
	c_fspec f;
	strlist l;
	int nsys = 0, full, size, i, u, per, cols = term_cols();
	c_opts(t, opts, sizeof opts);
	full = c_opt(opts, "FULL", 0, 0);
	size = c_opt(opts, "SIZE", 0, 0);
	if (c_opt(opts, "SYS", 0, 0)) sys = 1;
	c_word(&p, w, sizeof w);
	if (c_parse(w, &f) < 0) { c_bad("DIR", w); return 1; }
	if (!c_need(f.d)) return 1;
	u = f.u;
	if (c_opt(opts, "USER", v, sizeof v)) {
		u = atoi(v);
		if (u < 0 || u > 15) { c_bad("DIR", "USER"); return 1; }
	}
	linit(&l);
	c_files(f.d, u, &f, full ? 2 : sys, &l, &nsys);
	if (!l.n) {
		printf(nsys ? "SYSTEM FILE(S) EXIST\n" : "No File\n");
		lfree(&l);
		return 0;
	}
	if (full) {
		char dir[420];
		long tb = 0, tr = 0;
		c_dir(f.d, u, dir, sizeof dir);
		printf("\nDirectory For Drive %c:  User %2d\n\n", 'A' + f.d, u);
		printf("    Name     Bytes   Recs   Attributes      Name     Bytes   Recs   Attributes\n");
		printf("------------ ------ ------ ------------ ------------ ------ ------ ------------\n");
		for (i = 0; i < l.n && !got_int; i++) {
			char hp[600], at[16];
			long sz;
			snprintf(hp, sizeof hp, "%s%s", dir, l.v[i]);
			sz = c_fsize(hp);
			if (sz < 0) sz = 0;
			c_dirname(l.v[i], dn, sizeof dn);
			snprintf(at, sizeof at, "%s %s", c_is_sys(hp) ? "Sys" : "Dir", c_is_ro(hp) ? "RO" : "RW");
			printf("%-12s %5ldk %6ld %-12s", dn, (sz + 1023) / 1024, (sz + 127) / 128, at);
			printf((i & 1) || i == l.n - 1 ? "\n" : " ");
			tb += (sz + 1023) / 1024;
			tr += (sz + 127) / 128;
		}
		printf("\nTotal Bytes     = %6ldk  Total Records = %7ld  Files Found = %4d\n", tb, tr, l.n);
		printf("Total 1k Blocks = %6ld\n", tb);
		lfree(&l);
		return 0;
	}
	/* CP/M 2.2: "A: NAME     TYP : NAME     TYP : ..." */
	per = size ? 3 : 4;
	while (per > 1 && 3 + per * (size ? 19 : 12) + (per - 1) * 3 > cols) per--;
	for (i = 0; i < l.n && !got_int; i++) {
		if (i % per == 0) { if (i) putchar('\n'); printf("%c: ", 'A' + f.d); }
		else printf(" : ");
		c_dirname(l.v[i], dn, sizeof dn);
		printf("%-12s", dn);
		if (size) {
			char dir[420], hp[600];
			long sz;
			c_dir(f.d, u, dir, sizeof dir);
			snprintf(hp, sizeof hp, "%s%s", dir, l.v[i]);
			sz = c_fsize(hp);
			printf(" %5ldk", sz < 0 ? 0L : (sz + 1023) / 1024);
		}
	}
	putchar('\n');
	if (nsys && sys == 0) printf("SYSTEM FILE(S) EXIST\n");
	lfree(&l);
	return 0;
}

static int cm_dir(char *t) { return c_dir_run(t, 0); }
static int cm_dirsys(char *t) { return c_dir_run(t, 1); }

/* ---------------------------------------------------------------- */
/* ERA, REN, TYPE, USER, DUMP                                         */
/* ---------------------------------------------------------------- */
static int cm_era(char *t)
{
	char opts[80], w[200], dir[420];
	const char *p = t;
	c_fspec f;
	strlist l;
	int i, confirm, all;
	c_opts(t, opts, sizeof opts);
	confirm = c_opt(opts, "CONFIRM", 0, 0) || c_opt(opts, "C", 0, 0);
	if (!c_word(&p, w, sizeof w)) { c_bad("ERA", 0); return 1; }
	if (c_parse(w, &f) < 0) { c_bad("ERA", w); return 1; }
	if (!c_need(f.d) || !c_rw(f.d)) return 1;
	all = !f.named || (c_allwild(f.name) && (!f.dot || c_allwild(f.type)));
	if (all && !confirm && !c_yes("ALL (Y/N)?")) return 0;
	linit(&l);
	if (!c_files(f.d, f.u, &f, 2, &l, 0)) {
		printf("No File\n");
		lfree(&l);
		c_rc = 1;
		return 1;
	}
	c_dir(f.d, f.u, dir, sizeof dir);
	for (i = 0; i < l.n && !got_int; i++) {
		char hp[600], cn[40], q[80];
		snprintf(hp, sizeof hp, "%s%s", dir, l.v[i]);
		c_cpmname(l.v[i], cn, sizeof cn);
		if (confirm) {
			snprintf(q, sizeof q, "%c:%s (Y/N)? ", 'A' + f.d, cn);
			if (!c_yes(q)) continue;
		}
		if (c_is_ro(hp)) { printf("Bdos Err On %c: File R/O: %s\n", 'A' + f.d, cn); c_rc = 1; continue; }
		if (unlink(hp) < 0) { printf("Can't erase %s\n", cn); c_rc = 1; }
	}
	lfree(&l);
	return 0;
}

static int cm_ren(char *t)
{
	char a[200], b[200], dir[420];
	const char *p = t, *eq = strchr(t, '=');
	c_fspec nf, of;
	strlist l;
	int i;
	if (eq) {
		snprintf(a, sizeof a, "%.*s", (int)(eq - t), t);
		p = eq + 1;
		c_word(&p, b, sizeof b);
		{ const char *q = a; char x[200]; c_word(&q, x, sizeof x); strcpy(a, x); }
	} else {
		/* "REN old new" too */
		c_word(&p, b, sizeof b);
		c_word(&p, a, sizeof a);
	}
	if (!a[0] || !b[0] || c_parse(a, &nf) < 0 || c_parse(b, &of) < 0 || !nf.named || !of.named) {
		c_bad("REN", 0);
		return 1;
	}
	if (nf.drive_given && !of.drive_given) of.d = nf.d;
	if (of.drive_given && !nf.drive_given) nf.d = of.d;
	if (nf.d != of.d || (nf.wild && !of.wild)) { c_bad("REN", 0); return 1; }
	if (!c_need(of.d) || !c_rw(of.d)) return 1;
	linit(&l);
	if (!c_files(of.d, of.u, &of, 2, &l, 0)) {
		printf("No File\n");
		lfree(&l);
		c_rc = 1;
		return 1;
	}
	c_dir(of.d, of.u, dir, sizeof dir);
	for (i = 0; i < l.n && !got_int; i++) {
		char nn[80], oldp[600], newp[600], *ex;
		c_newname(&nf, l.v[i], nn, sizeof nn);
		snprintf(oldp, sizeof oldp, "%s%s", dir, l.v[i]);
		snprintf(newp, sizeof newp, "%s%s", dir, nn);
		ex = c_find(of.d, of.u, nn);
		if (ex && strcasecmp(ex, oldp)) {
			printf("File exists: %s\n", nn);
			free(ex);
			c_rc = 1;
			continue;
		}
		free(ex);
		if (rename(oldp, newp) < 0) { printf("Can't rename %s\n", l.v[i]); c_rc = 1; }
	}
	lfree(&l);
	return 0;
}

/* "Press RETURN to Continue": 0 to go on, -1 to stop */
static int c_more(void)
{
	char a[8];
	printf("Press RETURN to Continue ");
	if (c_read_tty(a, sizeof a) < 0 || got_int) { putchar('\n'); return -1; }
	return toupper((unsigned char)a[0]) == 'Q' ? -1 : 0;
}

static int cm_type(char *t)
{
	char opts[80], w[200], dir[420];
	const char *p = t;
	c_fspec f;
	strlist l;
	int i, page = c_page, lines = 0, rows = c_rows();
	c_opts(t, opts, sizeof opts);
	if (c_opt(opts, "PAGE", 0, 0)) page = 1;
	if (c_opt(opts, "NOPAGE", 0, 0)) page = 0;
	if (!c_word(&p, w, sizeof w)) { c_bad("TYPE", 0); return 1; }
	if (c_parse(w, &f) < 0 || !f.named) { c_bad("TYPE", w); return 1; }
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
		char hp[600], cn[40];
		FILE *in;
		int ch, stop = 0;
		snprintf(hp, sizeof hp, "%s%s", dir, l.v[i]);
		if (!(in = fopen(hp, "rb"))) continue;
		if (f.wild) {
			c_cpmname(l.v[i], cn, sizeof cn);
			printf("\n%c:%s\n", 'A' + f.d, cn);
			lines += 2;
		}
		while (!got_int && (ch = getc(in)) != EOF && ch != 26) {
			if (ch == '\r') continue;
			putchar(ch);
			if (ch == '\n' && page && ++lines >= rows - 1) {
				lines = 0;
				if (c_more() < 0) { stop = 1; break; }
			}
		}
		fclose(in);
		if (stop) break;
	}
	fflush(stdout);
	lfree(&l);
	return 0;
}

static int cm_user(char *t)
{
	char w[20];
	const char *p = t;
	int u;
	if (!c_word(&p, w, sizeof w)) { printf("User %d\n", c_usr); return 0; }
	u = atoi(w);
	if (!isdigit((unsigned char)w[0]) || u < 0 || u > 15) { c_bad("USER", w); return 1; }
	c_usr = u;
	c_go();
	return 0;
}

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

/* ---------------------------------------------------------------- */
/* SUBMIT                                                             */
/* ---------------------------------------------------------------- */
static const char *meagre_prompt(void);

/* run a SUBMIT file: $1 to $9 its parameters ($0 the file), $$ a '$',
 * ^x a control character; each line is shown after the prompt */
static int c_run_sub(const char *host, int argc, char **argv)
{
	FILE *f;
	strlist lines;
	char buf[LINEMAX];
	int i;
	if (c_subdepth >= C_MAXSUB) { printf("SUBMIT: too many nested\n"); c_rc = 1; return 1; }
	if (!(f = fopen(host, "r"))) { printf("No 'SUB' File Present\n"); c_rc = 1; return 1; }
	linit(&lines);
	while (fgets(buf, sizeof buf, f)) {
		char *e = buf + strlen(buf);
		while (e > buf && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == 26)) *--e = 0;
		ladd(&lines, xstrdup(buf));
	}
	fclose(f);
	c_subdepth++;
	for (i = 0; i < lines.n && !got_int; i++) {
		str o;
		const char *p;
		sinit(&o);
		for (p = lines.v[i]; *p; p++) {
			if (*p == '$' && p[1] == '$') { sadd(&o, '$'); p++; }
			else if (*p == '$' && isdigit((unsigned char)p[1])) {
				int k = p[1] - '0';
				if (k == 0) sadds(&o, host);
				else if (k <= argc) sadds(&o, argv[k - 1]);
				p++;
			} else if (*p == '^' && isalpha((unsigned char)p[1])) { sadd(&o, toupper((unsigned char)p[1]) & 0x1f); p++; }
			else sadd(&o, *p);
		}
		if (o.s[0] != '<') {                    /* "<input for a program" lines: not here */
			printf("%s%s\n", meagre_prompt(), o.s);
			fflush(stdout);
			if (o.s[0] != ';') c_exec_line(o.s);
		}
		free(o.s);
	}
	c_subdepth--;
	lfree(&lines);
	return 0;
}

/* a SUBMIT file by its CP/M name: the drive given, else the current one,
 * else A: user 0, as CP/M 3 looks */
static char *c_find_sub(const char *name)
{
	c_fspec f;
	char n[80], *h;
	if (c_parse(name, &f) < 0 || f.wild || !f.named) return 0;
	snprintf(n, sizeof n, "%s.%s", f.name, f.type[0] ? f.type : "SUB");
	if (!c_mnt[f.d]) return 0;
	if ((h = c_find(f.d, f.u, n)) != 0) return h;
	if (!f.drive_given && f.u) if ((h = c_find(f.d, 0, n)) != 0) return h;
	if (!f.drive_given && f.d != 0) return c_find(0, 0, n);
	return 0;
}

/* split a tail into words (for SUBMIT's $1 ...) */
static int c_split_words(const char *t, char **v, int max, str *store)
{
	int n = 0;
	const char *p = t;
	char w[200];
	(void)store;
	while (n < max && c_word(&p, w, sizeof w)) v[n++] = xstrdup(w);
	return n;
}

static int cm_submit(char *t)
{
	char w[200], *host, *v[9];
	const char *p = t;
	int n, i, rc;
	if (!c_word(&p, w, sizeof w)) { c_bad("SUBMIT", 0); return 1; }
	if (!(host = c_find_sub(w))) { printf("No 'SUB' File Present\n"); c_rc = 1; return 1; }
	n = c_split_words(p, v, 9, 0);
	rc = c_run_sub(host, n, v);
	for (i = 0; i < n; i++) free(v[i]);
	free(host);
	return rc;
}

/* ---------------------------------------------------------------- */
/* SETDEF, DATE, ED, MOUNT, HELP, EXIT                                */
/* ---------------------------------------------------------------- */
static const char *c_nth[4] = { "1st", "2nd", "3rd", "4th" };

static int cm_setdef(char *t)
{
	char opts[120], v[20], w[200];
	const char *p = t;
	int i;
	c_opts(t, opts, sizeof opts);
	if (c_opt(opts, "PAGE", 0, 0)) c_page = 1;
	if (c_opt(opts, "NOPAGE", 0, 0)) c_page = 0;
	if (c_opt(opts, "DISPLAY", 0, 0)) c_display = 1;
	if (c_opt(opts, "NODISPLAY", 0, 0)) c_display = 0;
	if (c_opt(opts, "TEMPORARY", v, sizeof v)) {
		c_upper(v);
		if (v[0] == '*' || !v[0]) c_tmpdrv = 16;
		else if (isalpha((unsigned char)v[0]) && v[0] - 'A' < C_NDRV) c_tmpdrv = v[0] - 'A';
	}
	if (c_word(&p, w, sizeof w)) {
		/* "A:,B:,*" (up to four; * = the current drive) */
		char *s = w, *tok;
		int n = 0, np[4];
		c_upper(w);
		while ((tok = strtok(s, ",")) != 0 && n < 4) {
			s = 0;
			if (!strcmp(tok, "*")) np[n++] = 16;
			else if (isalpha((unsigned char)tok[0]) && tok[1] == ':' && !tok[2] && tok[0] - 'A' < C_NDRV) np[n++] = tok[0] - 'A';
			else { c_bad("SETDEF", tok); return 1; }
		}
		for (i = 0; i < 4; i++) c_path[i] = i < n ? np[i] : -1;
		return 0;
	}
	if (opts[0]) return 0;
	printf("\nDrive Search Path:\n");
	for (i = 0; i < 4 && c_path[i] >= 0; i++) {
		if (c_path[i] == 16) printf("%s Drive            - Default\n", c_nth[i]);
		else printf("%s Drive            - %c:\n", c_nth[i], 'A' + c_path[i]);
	}
	printf("\nSearch Order         - COM, SUB\n");
	if (c_tmpdrv == 16) printf("Temporary Drive      - Default\n");
	else printf("Temporary Drive      - %c:\n", 'A' + c_tmpdrv);
	printf("Console Page Mode    - %s\n", c_page ? "On" : "Off");
	printf("Program Name Display - %s\n\n", c_display ? "On" : "Off");
	return 0;
}

static int cm_date(char *t)
{
	static const char *wd[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
	time_t now = time(0);
	struct tm *tm = localtime(&now);
	while (*t == ' ') t++;
	if (*t && toupper((unsigned char)*t) != 'C') {
		printf("The date is set by the system (MSTerm's Atari clock), not here\n");
		return 0;
	}
	printf("%s %02d/%02d/%02d %02d:%02d:%02d\n", wd[tm->tm_wday], tm->tm_mon + 1, tm->tm_mday,
	       tm->tm_year % 100, tm->tm_hour, tm->tm_min, tm->tm_sec);
	return 0;
}

static int cm_ed(char *t)
{
	char *prog = c_unix_prog("vi");
	int rc;
	if (!prog) { printf("ED: vi isn't there (it lives in MSHELL's BIN folder)\n"); c_rc = 1; return 1; }
	rc = c_run_prog(prog, t);
	free(prog);
	return rc;
}

static int cm_mount(char *t)
{
	char w[20];
	const char *p = t;
	int d;
	if (!c_word(&p, w, sizeof w)) {
		for (d = 0; d < C_NDRV; d++)
			if (c_mnt[d]) printf("%c: %s%s\n", 'A' + d, c_mnt[d], c_ro[d] ? "  (R/O)" : "");
		return 0;
	}
	c_upper(w);
	if (!isalpha((unsigned char)w[0]) || w[1] != ':' || w[2] || w[0] - 'A' >= C_NDRV) { c_bad("MOUNT", w); return 1; }
	d = w[0] - 'A';
	while (*p == ' ' || *p == '\t') p++;
	if (!*p) {
		if (c_mnt[d]) printf("%c: %s\n", 'A' + d, c_mnt[d]);
		else printf("%c: is not mounted\n", 'A' + d);
		return 0;
	}
	if (!strcasecmp(p, "OFF") || !strcmp(p, "-")) {
		if (d == c_drv) { printf("%c: is the current drive\n", 'A' + d); c_rc = 1; return 1; }
		c_mount_set(d, 0);
		return 0;
	}
	{
		char h[420];
		int i, n;
		snprintf(h, sizeof h, "%s", p);
		for (n = (int)strlen(h); n > 0 && (h[n - 1] == ' ' || h[n - 1] == '\t'); n--) h[n - 1] = 0;
		for (i = 0; h[i]; i++) if (h[i] == '\\') h[i] = '/';
		if (!c_isdir(h) && !(n == 2 && h[1] == ':') && !(n == 3 && h[1] == ':')) {
			printf("No such folder: %s\n", p);
			c_rc = 1;
			return 1;
		}
		c_mount_set(d, h);
		if (d == c_drv) c_go();
	}
	return 0;
}

static int cm_exit(char *t);

static int cm_cls(char *t)
{
	char opts[40];
	c_opts(t, opts, sizeof opts);
	fflush(stdout);
	put("\033E");
	if (getenv("MSTERM") && !c_opt(opts, "KEEP", 0, 0) && !strstr(t, "KEEP") && !strstr(t, "keep"))
		put("\033]777;clearsb\007");
	return 0;
}

static int cm_tutorial(char *t)
{
	char *prog = c_unix_prog("tutorial");
	str a;
	int rc;
	if (!prog) { printf("TUTORIAL: tutorial isn't there (it lives in MSHELL's BIN folder)\n"); c_rc = 1; return 1; }
	sinit(&a);
	sadds(&a, "cpm ");
	sadds(&a, t);
	rc = c_run_prog(prog, a.s);
	free(a.s);
	free(prog);
	return rc;
}

/* RX script [arguments]: a STREX script */
static int cm_rx(char *t)
{
	char *prog = find_rx();
	int rc;
	while (*t == ' ') t++;
	if (!*t) { printf("RX: which script?\n"); c_rc = 1; return 1; }
	if (!prog) { printf("RX: STREX's RX isn't on the PATH\n"); c_rc = 1; return 1; }
	rc = c_run_prog(prog, t);
	free(prog);
	return rc;
}

/* SELFTEST [ALL] [PERF]: MSHELL's selftest, CPM's own tests (ALL: all of
 * them; PERF: the speed checks) */
static int cm_selftest(char *t)
{
	char *prog = c_unix_prog("selftest");
	int rc;
	if (!prog) { printf("SELFTEST: selftest isn't there (it lives in MSHELL's BIN folder)\n"); c_rc = 1; return 1; }
	if (strstr(t, "PERF") || strstr(t, "perf")) rc = c_run_prog(prog, "-p");
	else if (strstr(t, "ALL") || strstr(t, "all")) rc = c_run_prog(prog, "");
	else rc = c_run_prog(prog, "cpm");
	free(prog);
	return rc;
}

typedef struct {
	const char *name;
	int (*fn)(char *tail);
	const char *use, *help;
} c_cmd;

static int cm_help(char *t);

static const c_cmd c_cmds[] = {
	{ "CLS", cm_cls, "CLS [KEEP]", "Not CP/M: clears the screen and MSTerm's scroll-back ([KEEP] keeps the scroll-back)." },
	{ "CLEAR", cm_cls, "CLEAR [KEEP]", "The same as CLS." },
	{ "DIR", cm_dir, "DIR [d:][afn] [FULL|SIZE|SYS|USER=n]",
	  "Lists files: CP/M 2.2 style, four to a line; [SIZE] with their sizes, [FULL] with sizes, records and attributes, [SYS] only system files." },
	{ "DIRSYS", cm_dirsys, "DIRSYS [d:][afn]", "Lists the system ($SYS) files." },
	{ "ERA", cm_era, "ERA [d:]afn [CONFIRM]", "Erases files; ERA *.* asks first, [CONFIRM] asks for each file." },
	{ "ERASE", cm_era, "ERASE [d:]afn [CONFIRM]", "The same as ERA." },
	{ "REN", cm_ren, "REN [d:]new=old", "Renames a file: REN NEW.TXT=OLD.TXT, or with wildcards REN *.BAK=*.TXT." },
	{ "RENAME", cm_ren, "RENAME [d:]new=old", "The same as REN." },
	{ "TYPE", cm_type, "TYPE [d:]afn [PAGE|NOPAGE]", "Shows text files, up to a ^Z; [PAGE] stops after each screen." },
	{ "USER", cm_user, "USER [n]", "Changes the user area (0 to 15): a sub-folder 1 to 15 of the drive's folder." },
	{ "STAT", cm_stat, "STAT [d:|afn|d:=R/O|afn $R/O|$R/W|$SYS|$DIR|DSK:|USR:|DEV:|VAL:]",
	  "Free space, file sizes and attributes, read-only drives, drive and user statistics." },
	{ "SHOW", cm_show, "SHOW [d:] [USERS|DRIVE|LABEL]", "Free space of the drives (CP/M 3), the user areas in use, a drive's details, its folder." },
	{ "PIP", cm_pip, "PIP dest=src[,src...] [opts]",
	  "Copies and joins files: PIP B:=A:*.TXT, PIP ALL.TXT=A.TXT,B.TXT, PIP CON:=F.TXT, PIP LST:=F.TXT, PIP F.TXT=CON: (end with ^Z). Options: V verify, E echo, N numbers, U/L case, Gn from user n, R system files, W over R/O files. PIP alone gives a * prompt." },
	{ "SUBMIT", cm_submit, "SUBMIT [d:]file [params]",
	  "Runs the commands in file.SUB, with $1 to $9 for its parameters, $$ for a $ and ^x for a control character. Lines starting ; are comments. A .SUB file also runs by its name alone." },
	{ "DUMP", cm_dump, "DUMP [d:]afn", "Shows a file in hex and ASCII." },
	{ "SETDEF", cm_setdef, "SETDEF [d:,d:...] [PAGE|NO PAGE|DISPLAY|NO DISPLAY|TEMPORARY=d:]",
	  "Where programs are looked for (up to four drives, * for the current one), paging for TYPE, showing where programs come from." },
	{ "DATE", cm_date, "DATE", "Shows the date and time." },
	{ "ED", cm_ed, "ED [d:]file", "Edits a file (with MSHELL's vi)." },
	{ "MOUNT", cm_mount, "MOUNT [d: [folder|OFF]]",
	  "Not CP/M: which Atari folder is a drive. MOUNT C: C:\\WORK makes C: that folder; MOUNT C: OFF removes it; MOUNT alone lists them." },
	{ "HELP", cm_help, "HELP [command]", "This list, or more about one command." },
	{ "TUTORIAL", cm_tutorial, "TUTORIAL [step]",
	  "A step-by-step tour of CPM that is safe to try: it works in a practice folder of its own, removed at the end, and runs only the commands it asks for." },
	{ "RX", cm_rx, "RX script [arguments]",
	  "Not CP/M: runs a STREX (ARexx-style) script with STREX's RX (on the PATH, or in the folder STREX names)." },
	{ "SELFTEST", cm_selftest, "SELFTEST [ALL] [PERF]",
	  "Not CP/M: checks that CPM works (MSHELL's selftest, CPM's tests; ALL every shell and command, PERF the speed checks). The results go to SELFTEST.LOG here too." },
	{ "EXIT", cm_exit, "EXIT", "Not CP/M: leaves the shell (^D does too)." },
	{ "BYE", cm_exit, "BYE", "The same as EXIT." },
	{ 0, 0, 0, 0 }
};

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

/* ---------------------------------------------------------------- */
/* programs                                                           */
/* ---------------------------------------------------------------- */
static const char *c_exe_types[] = { "PRG", "TTP", "TOS", "APP", "GTP", "SUB", "COM", "", 0 };

/* name (and type) in drive d, user u: a program, a .SUB or a .COM */
static char *c_find_cmd(int d, int u, const c_fspec *f, int *kind)
{
	char dir[420];
	DIR *dp;
	struct dirent *e;
	char *best = 0;
	int bestk = 99;
	if (!c_dir(d, u, dir, sizeof dir) || !(dp = opendir(dir))) return 0;
	while ((e = readdir(dp)) != 0) {
		char nm[64], ty[16], hp[600];
		int k;
		if (e->d_name[0] == '.') continue;
		c_split(e->d_name, nm, sizeof nm, ty, sizeof ty);
		if (strcmp(nm, f->name)) continue;
		if (f->dot && strcmp(ty, f->type)) continue;
		for (k = 0; c_exe_types[k] && strcmp(c_exe_types[k], ty); k++) ;
		if (!c_exe_types[k] || k >= bestk) continue;
		snprintf(hp, sizeof hp, "%s%s", dir, e->d_name);
		if (!ty[0] && !is_runnable(hp)) continue;
		{
			struct stat st;
			if (stat(hp, &st) < 0 || !S_ISREG(st.st_mode)) continue;
		}
		free(best);
		best = xstrdup(hp);
		bestk = k;
	}
	closedir(dp);
	if (best) *kind = !strcmp(c_exe_types[bestk], "SUB") ? 1 : !strcmp(c_exe_types[bestk], "COM") ? 2 : 0;
	return best;
}

static int c_transient(const char *word, const char *tail)
{
	c_fspec f;
	char *found = 0;
	int kind = 0, i, fd = 0;
	if (c_parse(word, &f) < 0 || f.wild || !f.name[0]) { c_bad(word, word); return 1; }
	if (f.drive_given) {
		if (!c_need(f.d)) return 1;
		found = c_find_cmd(f.d, c_usr, &f, &kind);
		if (!found && c_usr) found = c_find_cmd(f.d, 0, &f, &kind);
		fd = f.d;
	} else {
		for (i = 0; i < 4 && c_path[i] >= 0 && !found; i++) {
			fd = c_path[i] == 16 ? c_drv : c_path[i];
			if (!c_mnt[fd]) continue;
			found = c_find_cmd(fd, c_usr, &f, &kind);
			if (!found && c_usr) found = c_find_cmd(fd, 0, &f, &kind);
		}
		if (!found) {
			/* the Atari's own programs, on the PATH */
			char n[80];
			snprintf(n, sizeof n, f.dot ? "%s.%s" : "%s", f.name, f.type);
			found = find_program(n);
			if (!found) {
				for (i = 0; n[i]; i++) n[i] = (char)tolower((unsigned char)n[i]);
				found = find_program(n);
			}
			fd = -1;
			kind = 0;
		}
	}
	if (!found) { c_bad(word, word); return 1; }
	if (c_display && fd >= 0) {
		char cn[40];
		c_cpmname(found, cn, sizeof cn);
		printf("%c:%s\n", 'A' + fd, cn);
	}
	if (kind == 1) {
		char *v[9];
		int n = c_split_words(tail, v, 9, 0), rc;
		rc = c_run_sub(found, n, v);
		for (i = 0; i < n; i++) free(v[i]);
		free(found);
		return rc;
	}
	if (kind == 2) {
		char cn[40];
		c_cpmname(found, cn, sizeof cn);
		printf("%s is a CP/M-80 program (8080/Z80 code): it can't run on the Atari\n", cn);
		free(found);
		c_rc = 1;
		return 1;
	}
	c_run_prog(found, tail);
	free(found);
	return c_rc;
}

/* ---------------------------------------------------------------- */
/* a command line                                                     */
/* ---------------------------------------------------------------- */
static int c_exec_one(char *s)
{
	char word[80], uw[80];
	int i, n = 0;
	while (*s == ' ' || *s == '\t') s++;
	if (!*s || *s == ';') return 0;
	while (s[n] && s[n] != ' ' && s[n] != '\t' && n < 79) { word[n] = s[n]; n++; }
	word[n] = 0;
	s += n;
	while (*s == ' ' || *s == '\t') s++;
	snprintf(uw, sizeof uw, "%s", word);
	c_upper(uw);
	c_rc = 0;
	/* "B:": change drive */
	if (isalpha((unsigned char)uw[0]) && uw[1] == ':' && !uw[2]) {
		int d = uw[0] - 'A';
		if (d >= C_NDRV) { c_bad(uw, uw); return 1; }
		if (!c_need(d)) return 1;
		c_drv = d;
		c_go();
		return 0;
	}
	for (i = 0; c_cmds[i].name; i++)
		if (!strcmp(c_cmds[i].name, uw)) {
			int rc;
			got_int = 0;
			rc = c_cmds[i].fn(s);
			if (rc) c_rc = 1;
			fflush(stdout);
			return rc;
		}
	return c_transient(uw, s);
}

/* a line: CP/M 3 lets "!" separate commands */
static int c_exec_line(const char *line)
{
	char *copy = xstrdup(line), *s = copy, *bang;
	int inq = 0;
	for (;;) {
		for (bang = s; *bang; bang++) {
			if (*bang == '"') inq = !inq;
			if (*bang == '!' && !inq) break;
		}
		if (*bang) *bang++ = 0;
		else bang = 0;
		c_exec_one(s);
		if (!bang || got_int) break;
		s = bang;
	}
	free(copy);
	return c_rc;
}

/* ---------------------------------------------------------------- */
/* what msh calls                                                     */
/* ---------------------------------------------------------------- */
static const char *meagre_prompt(void)
{
	static char pr[8];
	if (c_usr) sprintf(pr, "%d%c>", c_usr, 'A' + c_drv);
	else sprintf(pr, "%c>", 'A' + c_drv);
	return pr;
}

static void meagre_title(void)
{
	char t[40];
	if (c_usr) snprintf(t, sizeof t, "%c: user %d", 'A' + c_drv, c_usr);
	else snprintf(t, sizeof t, "%c:", 'A' + c_drv);
	set_title(t);
}

/* Tab completion of "B:": that drive's folder, in the current user area */
static int meagre_complete_dir(const char *dir, char *host, int max, char *sep)
{
	int d;
	if (!isalpha((unsigned char)dir[0]) || dir[1] != ':' || dir[2]) return 0;
	d = toupper((unsigned char)dir[0]) - 'A';
	if (!c_dir(d, c_usr, host, max)) return 0;
	*sep = 0;
	return 1;
}

static void meagre_complete_cmds(const char *base, strlist *out)
{
	int i, k;
	size_t n = strlen(base);
	for (i = 0; c_cmds[i].name; i++)
		if (!strncasecmp(c_cmds[i].name, base, n)) {
			char w[16];
			for (k = 0; c_cmds[i].name[k] && k < 15; k++)
				w[k] = (char)(n && islower((unsigned char)base[0]) ? tolower((unsigned char)c_cmds[i].name[k]) : c_cmds[i].name[k]);
			w[k] = 0;
			ladd(out, xstrdup(w));
		}
}

/* to the current drive and user area's folder */
static void c_go(void)
{
	char h[420];
	size_t n;
	if (!c_dir(c_drv, c_usr, h, sizeof h)) return;
	if (c_usr) c_make_user(c_drv, c_usr);
	n = strlen(h);
	if (n > 3 && h[n - 1] == '/') h[n - 1] = 0;
	if (chdir(h) < 0) printf("Bdos Err On %c: Select (%s)\n", 'A' + c_drv, h);
	set_cwd_vars(0);
	if (title_ok) meagre_title();
}

static int cm_exit(char *t)
{
	(void)t;
	if (interactive) save_history_file();
	leave(0);
	return 0;
}

/* the drives: CPM_ROOT (else CPM next to CPM.TTP) holds A, B ...; CPM_x
 * gives one drive a folder of its own */
static void cpm_init(const char *argv0)
{
	const char *b, *p, *r = getenv("CPM_ROOT");
	char t[440];
	int d;
	if (self_path) argv0 = self_path;
	for (b = p = argv0; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
	if (b != argv0) snprintf(c_base, sizeof c_base, "%.*s", (int)(b - argv0), argv0);
	else if (getcwd(c_base, sizeof c_base - 1)) strcat(c_base, "/");
	for (p = c_base; *p; p++) if (*p == '\\') *(char *)p = '/';
	if (c_base[0] != '/' && !(isalpha((unsigned char)c_base[0]) && c_base[1] == ':')) {
		/* "./cpm": from the folder we started in */
		char cwd[300];
		if (getcwd(cwd, sizeof cwd)) {
			char rel[400];
			size_t n = strlen(cwd);
			const char *r0 = c_base;
			if (r0[0] == '.' && r0[1] == '/') r0 += 2;
			snprintf(rel, sizeof rel, "%s", r0);
			for (d = 0; cwd[d]; d++) if (cwd[d] == '\\') cwd[d] = '/';
			snprintf(c_base, sizeof c_base, "%s%s%s", cwd, n && cwd[n - 1] == '/' ? "" : "/", rel);
		}
	}
	if (r && *r) {
		size_t n;
		snprintf(c_root, sizeof c_root - 1, "%s", r);
		for (d = 0; c_root[d]; d++) if (c_root[d] == '\\') c_root[d] = '/';
		n = strlen(c_root);
		if (n && c_root[n - 1] != '/') strcat(c_root, "/");
	} else snprintf(c_root, sizeof c_root, "%sCPM/", c_base);
	{
		/* the drive folders: one look at CPM's folder (rather than
		 * asking for A to P, mostly missing, one at a time: slow on a
		 * 68000), making A and B the first time */
		char found[C_NDRV];
		DIR *dp;
		struct dirent *e;
		memset(found, 0, sizeof found);
		snprintf(t, sizeof t, "%.*s", (int)strlen(c_root) - 1, c_root);
		if (!(dp = opendir(t))) {
			mkdir(t, 0777);
			dp = opendir(t);
		}
		if (dp) {
			while ((e = readdir(dp)) != 0) {
				int l = toupper((unsigned char)e->d_name[0]);
				if (l >= 'A' && l < 'A' + C_NDRV && !e->d_name[1]) {
					snprintf(t, sizeof t, "%s%s", c_root, e->d_name);
					if (c_isdir(t)) {
						found[l - 'A'] = 1;
						c_mount_set(l - 'A', t);
					}
				}
			}
			closedir(dp);
		}
		for (d = 0; d < 2; d++)
			if (!found[d]) {
				/* two floppies to start with */
				snprintf(t, sizeof t, "%s%c", c_root, 'A' + d);
				if (mkdir(t, 0777) == 0 || c_isdir(t)) c_mount_set(d, t);
			}
	}
	for (d = 0; d < C_NDRV; d++) {
		char k[8];
		const char *e;
		sprintf(k, "CPM_%c", 'A' + d);
		e = getenv(k);
		if (e && *e) c_mount_set(d, e);
	}
	if (!c_mnt[0]) {
		/* no A: folder (a read-only disk?): A: is where we started */
		if (getcwd(t, sizeof t - 1)) c_mount_set(0, t);
	}
	c_unix_path_init();
	c_drv = 0;
	c_usr = 0;
	c_go();
}

/* A:PROFILE.SUB, as CP/M 3 runs at a cold start */
static void cpm_startup(void)
{
	char *h = c_find(0, 0, "PROFILE.SUB");
	if (h) {
		c_run_sub(h, 0, 0);
		free(h);
	}
}

/* cpm -c "command" or cpm file.SUB p1 ... */
static int cpm_run_args(const char *cmd, int argc, char **argv)
{
	if (cmd) return c_exec_line(cmd);
	c_run_sub(argv[0], argc - 1, argv + 1);
	return c_rc;
}

static long c_tpa_k(void)
{
#ifdef __MINT__
	long m = (long)Malloc(-1L);
	return m > 0 ? m / 1024 : 0;
#else
	return 61;
#endif
}
