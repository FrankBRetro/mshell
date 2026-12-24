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
		printf("The date is set by the system (MShell's Atari clock), not here\n");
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

/* ---------------------------------------------------------------- */
/* the utilities kept as programs in MSHELL\CPM\CMD                   */
/* ---------------------------------------------------------------- */
/* what they need of the shell's state, in the environment: the drives'
 * folders (CPM_A ...), the read-only ones (CPM_RO), the current drive and
 * user area (CPM_DU), and where CPM and its drives are */
static void c_export_state(void)
{
	char k[8], v[24];
	int d, ro = 0;
	for (d = 0; d < C_NDRV; d++) {
		sprintf(k, "CPM_%c", 'A' + d);
		if (c_mnt[d]) setenv(k, c_mnt[d], 1);
		else unsetenv(k);
		if (c_ro[d]) ro |= 1 << d;
	}
	sprintf(v, "%d", ro);
	setenv("CPM_RO", v, 1);
	sprintf(v, "%d %d", c_drv, c_usr);
	setenv("CPM_DU", v, 1);
	setenv("CPM_BASE", c_base, 1);
	setenv("CPM_ROOT", c_root, 1);
}

/* run one: the tail goes to it in CPM_ARGS, as typed */
static int c_run_ext(const char *name, const char *tail)
{
	char prog[500];
	str o;
	int rc;
	snprintf(prog, sizeof prog, "%sCPM/CMD/%.8s.TTP", c_base, name);
	c_export_state();
	sinit(&o);
	sadds(&o, "CPM_ARGS=");
	c_shq(&o, tail);
	sadd(&o, ' ');
	c_shq(&o, prog);
	fflush(stdout);
	rc = run_line(o.s);
	free(o.s);
	if (rc == 127 || rc == 126) { printf("Can't run %s (is MSHELL\\CPM\\CMD there?)\n", prog); rc = 1; }
	return rc;
}

/* STAT d:=R/O and d:=R/W change the shell's state, so the shell does them */
static int c_stat_ro(const char *tail, int *rc)
{
	char t[40];
	int d, n = 0;
	while (*tail == ' ') tail++;
	while (tail[n] && n < 39) { t[n] = (char)toupper((unsigned char)tail[n]); n++; }
	t[n] = 0;
	while (n > 0 && t[n - 1] == ' ') t[--n] = 0;
	if (!(isalpha((unsigned char)t[0]) && t[1] == ':' && t[2] == '=')) return 0;
	d = t[0] - 'A';
	*rc = 0;
	if (d >= C_NDRV || !c_need(d)) { *rc = 1; return 1; }
	if (!strcmp(t + 3, "R/O") || !strcmp(t + 3, "RO")) c_ro[d] = 1;
	else if (!strcmp(t + 3, "R/W") || !strcmp(t + 3, "RW")) c_ro[d] = 0;
	else { c_bad("STAT", t); *rc = 1; }
	return 1;
}

typedef struct {
	const char *name;
	int (*fn)(char *tail);        /* 0: the program MSHELL\CPM\CMD\<name>.TTP */
} c_cmd;


#define CCMDI(n, f, u, h) { n, f },
#define CCMDX(n, f, u, h) { n, 0 },
static const c_cmd c_cmds[] = {
#include "cmdtab.h"
	{ 0, 0 }
};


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
			if (c_cmds[i].fn) rc = c_cmds[i].fn(s);
			else if (!strcmp(uw, "STAT") && c_stat_ro(s, &rc)) ;   /* d:=R/O: the shell's */
			else rc = c_run_ext(c_cmds[i].name, s);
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
