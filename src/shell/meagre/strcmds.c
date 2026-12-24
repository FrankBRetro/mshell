/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * strcmds.c - the MeagREDOS commands that stay in the shell for speed,
 * because scripts use them all the time: Cut, Eval, PathPart and Wait.
 * (The file and disk commands are programs of their own in SYS:C.)
 */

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

