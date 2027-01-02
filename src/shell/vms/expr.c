/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vms/expr.c - VSH: apostrophe substitution, DCL expressions
 * (integers and strings, .EQ. .EQS. .AND. ...) and lexical functions
 * (F$LENGTH, F$EXTRACT, F$SEARCH, F$TRNLNM, ...).
 */

static const char *v_current_proc_name(void);

/* 'NAME' outside quotes and ''NAME' inside them become the symbol's
 * value; an undefined symbol gives nothing.  "!" starts a comment. */
static char *v_substitute(const char *line)
{
	str o;
	const char *p = line;
	int inq = 0;
	sinit(&o);
	while (*p) {
		if (*p == '"') {
			if (inq && p[1] == '"') { sadds(&o, "\"\""); p += 2; continue; }
			inq = !inq;
			sadd(&o, *p++);
			continue;
		}
		if (!inq && *p == '!') break;
		if (*p == '\'' && (!inq || p[1] == '\'')) {
			const char *s = p + (inq ? 2 : 1), *e = s;
			while (isalnum((unsigned char)*e) || *e == '_' || *e == '$') e++;
			if (e > s && *e == '\'') {
				char name[64];
				const char *v;
				snprintf(name, sizeof name, "%.*s", (int)(e - s), s);
				v = v_sym_value(name, 0);
				if (v) sadds(&o, v);
				p = e + 1;
				continue;
			}
		}
		sadd(&o, *p++);
	}
	/* trailing blanks */
	while (o.len && (o.s[o.len - 1] == ' ' || o.s[o.len - 1] == '\t')) o.s[--o.len] = 0;
	return o.s;
}

/* ---------------------------------------------------------------- */
/* values                                                             */
/* ---------------------------------------------------------------- */
typedef struct { int is_str; long n; char *s; } v_val;

static void v_val_free(v_val *v) { if (v->is_str) free(v->s); v->s = 0; }
static v_val v_int(long n) { v_val v; v.is_str = 0; v.n = n; v.s = 0; return v; }
static v_val v_str(const char *s) { v_val v; v.is_str = 1; v.n = 0; v.s = xstrdup(s); return v; }

/* a string as an integer: a number, else true for T... and Y... */
static long v_str_int(const char *s)
{
	char *e;
	long n;
	while (*s == ' ') s++;
	if (*s == '%' && (s[1] == 'X' || s[1] == 'x')) return strtol(s + 2, 0, 16);
	if (*s == '%' && (s[1] == 'O' || s[1] == 'o')) return strtol(s + 2, 0, 8);
	n = strtol(s, &e, 10);
	if (e != s) return n;
	return toupper((unsigned char)*s) == 'T' || toupper((unsigned char)*s) == 'Y';
}

static long v_as_int(const v_val *v) { return v->is_str ? v_str_int(v->s) : v->n; }

static char *v_as_str(const v_val *v)
{
	char b[24];
	if (v->is_str) return xstrdup(v->s);
	sprintf(b, "%ld", v->n);
	return xstrdup(b);
}

/* ---------------------------------------------------------------- */
/* the expression parser                                              */
/* ---------------------------------------------------------------- */
typedef struct {
	const char *p;
	int err;
	char errtok[64];
} v_ex;

static v_val v_expr_or(v_ex *x);

static void v_skip(v_ex *x) { while (*x->p == ' ' || *x->p == '\t') x->p++; }

static void v_ex_error(v_ex *x, const char *at)
{
	if (!x->err) {
		x->err = 1;
		snprintf(x->errtok, sizeof x->errtok, "%.20s", at && *at ? at : "");
	}
}

/* ".EQ." etc. at p: the operator's name in op, its length, or 0 */
static int v_dotop(const char *p, char *op)
{
	int k = 0;
	if (*p != '.') return 0;
	p++;
	while (isalpha((unsigned char)p[k]) && k < 7) { op[k] = (char)toupper((unsigned char)p[k]); k++; }
	op[k] = 0;
	if (p[k] != '.' || !k) return 0;
	return k + 2;
}

static int v_lexical(v_ex *x, const char *name, v_val *res);

static v_val v_primary(v_ex *x)
{
	v_skip(x);
	if (*x->p == '(') {
		v_val v;
		x->p++;
		v = v_expr_or(x);
		v_skip(x);
		if (*x->p == ')') x->p++;
		else v_ex_error(x, x->p);
		return v;
	}
	if (*x->p == '"') {
		str o;
		v_val v;
		x->p++;
		sinit(&o);
		while (*x->p) {
			if (*x->p == '"') {
				if (x->p[1] == '"') { sadd(&o, '"'); x->p += 2; continue; }
				x->p++;
				break;
			}
			sadd(&o, *x->p++);
		}
		v.is_str = 1; v.n = 0; v.s = o.s;
		return v;
	}
	if (*x->p == '%' && strchr("XxOoDd", x->p[1])) {
		int base = toupper((unsigned char)x->p[1]) == 'X' ? 16 : toupper((unsigned char)x->p[1]) == 'O' ? 8 : 10;
		char *e;
		long n = strtol(x->p + 2, &e, base);
		x->p = e;
		return v_int(n);
	}
	if (isdigit((unsigned char)*x->p)) {
		char *e;
		long n = strtol(x->p, &e, 10);
		x->p = e;
		return v_int(n);
	}
	if (isalpha((unsigned char)*x->p) || *x->p == '$' || *x->p == '_') {
		char name[64];
		int k = 0;
		const char *start = x->p, *v;
		int is_int;
		while ((isalnum((unsigned char)*x->p) || *x->p == '$' || *x->p == '_') && k < 63) name[k++] = *x->p++;
		name[k] = 0;
		v_skip(x);
		if (*x->p == '(') {
			v_val r;
			x->p++;
			if (v_lexical(x, name, &r) < 0) {
				v_ex_error(x, start);
				return v_int(0);
			}
			v_skip(x);
			if (*x->p == ')') x->p++;
			else v_ex_error(x, x->p);
			return r;
		}
		v = v_sym_value(name, &is_int);
		if (!v) {
			if (!x->err) {
				x->err = 2;                     /* undefined symbol */
				snprintf(x->errtok, sizeof x->errtok, "%s", name);
			}
			return v_int(0);
		}
		if (is_int) return v_int(v_str_int(v));
		return v_str(v);
	}
	v_ex_error(x, x->p);
	return v_int(0);
}

static v_val v_unary(v_ex *x)
{
	v_skip(x);
	if (*x->p == '-' || *x->p == '+') {
		int neg = *x->p == '-';
		v_val v;
		x->p++;
		v = v_unary(x);
		if (neg) { long n = v_as_int(&v); v_val_free(&v); return v_int(-n); }
		return v;
	}
	return v_primary(x);
}

static v_val v_mul(v_ex *x)
{
	v_val a = v_unary(x);
	for (;;) {
		char op;
		v_val b;
		long l, r;
		v_skip(x);
		op = *x->p;
		if (op != '*' && op != '/') return a;
		x->p++;
		b = v_unary(x);
		l = v_as_int(&a); r = v_as_int(&b);
		v_val_free(&a); v_val_free(&b);
		if (op == '/' && r == 0) { v_ex_error(x, "/0"); a = v_int(0); }
		else a = v_int(op == '*' ? l * r : l / r);
	}
}

static v_val v_add(v_ex *x)
{
	v_val a = v_mul(x);
	for (;;) {
		char op;
		v_val b;
		v_skip(x);
		op = *x->p;
		if (op != '+' && op != '-') return a;
		x->p++;
		b = v_mul(x);
		if (a.is_str && b.is_str) {
			str o;
			sinit(&o);
			if (op == '+') { sadds(&o, a.s); sadds(&o, b.s); }
			else {
				/* "-": the first occurrence of b taken out of a */
				char *f = *b.s ? strstr(a.s, b.s) : 0;
				if (f) { sadds(&o, ""); o.len = 0; }
				if (f) {
					int i;
					for (i = 0; a.s + i < f; i++) sadd(&o, a.s[i]);
					sadds(&o, f + strlen(b.s));
				} else sadds(&o, a.s);
			}
			v_val_free(&a); v_val_free(&b);
			a.is_str = 1; a.n = 0; a.s = o.s;
		} else {
			long l = v_as_int(&a), r = v_as_int(&b);
			v_val_free(&a); v_val_free(&b);
			a = v_int(op == '+' ? l + r : l - r);
		}
	}
}

static v_val v_cmp(v_ex *x)
{
	v_val a = v_add(x);
	for (;;) {
		char op[8];
		int len, res = 0;
		v_val b;
		v_skip(x);
		len = v_dotop(x->p, op);
		if (!len) return a;
		if (strcmp(op, "EQ") && strcmp(op, "NE") && strcmp(op, "LT") && strcmp(op, "LE") &&
		    strcmp(op, "GT") && strcmp(op, "GE") && strcmp(op, "EQS") && strcmp(op, "NES") &&
		    strcmp(op, "LTS") && strcmp(op, "LES") && strcmp(op, "GTS") && strcmp(op, "GES")) return a;
		x->p += len;
		b = v_add(x);
		if (op[2] == 'S') {
			char *l = v_as_str(&a), *r = v_as_str(&b);
			int c = strcmp(l, r);
			res = !strncmp(op, "EQ", 2) ? c == 0 : !strncmp(op, "NE", 2) ? c != 0 : !strncmp(op, "LT", 2) ? c < 0 :
			      !strncmp(op, "LE", 2) ? c <= 0 : !strncmp(op, "GT", 2) ? c > 0 : c >= 0;
			free(l); free(r);
		} else {
			long l = v_as_int(&a), r = v_as_int(&b);
			res = !strcmp(op, "EQ") ? l == r : !strcmp(op, "NE") ? l != r : !strcmp(op, "LT") ? l < r :
			      !strcmp(op, "LE") ? l <= r : !strcmp(op, "GT") ? l > r : l >= r;
		}
		v_val_free(&a); v_val_free(&b);
		a = v_int(res);
	}
}

static v_val v_not(v_ex *x)
{
	char op[8];
	int len;
	v_skip(x);
	len = v_dotop(x->p, op);
	if (len && !strcmp(op, "NOT")) {
		v_val v;
		long n;
		x->p += len;
		v = v_not(x);
		n = v_as_int(&v);
		v_val_free(&v);
		return v_int(~n);
	}
	return v_cmp(x);
}

static v_val v_and(v_ex *x)
{
	v_val a = v_not(x);
	for (;;) {
		char op[8];
		int len;
		v_val b;
		long l, r;
		v_skip(x);
		len = v_dotop(x->p, op);
		if (!len || strcmp(op, "AND")) return a;
		x->p += len;
		b = v_not(x);
		l = v_as_int(&a); r = v_as_int(&b);
		v_val_free(&a); v_val_free(&b);
		a = v_int(l & r);
	}
}

static v_val v_expr_or(v_ex *x)
{
	v_val a = v_and(x);
	for (;;) {
		char op[8];
		int len;
		v_val b;
		long l, r;
		v_skip(x);
		len = v_dotop(x->p, op);
		if (!len || strcmp(op, "OR")) return a;
		x->p += len;
		b = v_and(x);
		l = v_as_int(&a); r = v_as_int(&b);
		v_val_free(&a); v_val_free(&b);
		a = v_int(l | r);
	}
}

/* evaluate text as an expression; the DCL message on an error */
static int v_eval(const char *text, v_val *out)
{
	v_ex x;
	x.p = text;
	x.err = 0;
	x.errtok[0] = 0;
	*out = v_expr_or(&x);
	v_skip(&x);
	if (!x.err && *x.p) v_ex_error(&x, x.p);
	if (x.err == 2) {
		v_msg("DCL", 'W', "UNDSYM", "undefined symbol - check validity and spelling");
		v_msg_item(x.errtok);
		v_val_free(out);
		return -1;
	}
	if (x.err) {
		v_msg("DCL", 'W', "IVEXPR", "invalid expression - check operators and operands");
		v_msg_item(x.errtok);
		v_val_free(out);
		return -1;
	}
	return 0;
}

/* is an expression true (an odd number)? -1 on an error */
static int v_eval_true(const char *text)
{
	v_val v;
	long n;
	if (v_eval(text, &v) < 0) return -1;
	n = v_as_int(&v);
	v_val_free(&v);
	return (n & 1) != 0;
}

/* ---------------------------------------------------------------- */
/* lexical functions                                                  */
/* ---------------------------------------------------------------- */
/* the arguments of F$xxx( ... ): expressions separated by commas; an
 * empty argument gives an empty string */
static int v_lex_args(v_ex *x, v_val *a, int max)
{
	int n = 0;
	v_skip(x);
	if (*x->p == ')') return 0;
	for (;;) {
		v_skip(x);
		if (n < max) {
			if (*x->p == ',' || *x->p == ')') a[n] = v_str("");
			else a[n] = v_expr_or(x);
			n++;
		} else {
			v_val t = v_expr_or(x);
			v_val_free(&t);
		}
		v_skip(x);
		if (*x->p == ',') { x->p++; continue; }
		break;
	}
	return n;
}

static void v_edit_string(char *s, const char *how)
{
	char h[128], *tok, *ctx = 0;
	snprintf(h, sizeof h, "%s", how);
	v_upcase(h);
	for (tok = strtok_r(h, ",", &ctx); tok; tok = strtok_r(0, ",", &ctx)) {
		char *r, *w;
		while (*tok == ' ') tok++;
		if (!strcmp(tok, "UPCASE")) v_upcase(s);
		else if (!strcmp(tok, "LOWERCASE")) { for (r = s; *r; r++) *r = (char)tolower((unsigned char)*r); }
		else if (!strcmp(tok, "COLLAPSE")) { for (r = w = s; *r; r++) if (*r != ' ' && *r != '\t') *w++ = *r; *w = 0; }
		else if (!strcmp(tok, "COMPRESS")) {
			int sp = 0;
			for (r = w = s; *r; r++) {
				if (*r == ' ' || *r == '\t') { if (!sp) *w++ = ' '; sp = 1; }
				else { *w++ = *r; sp = 0; }
			}
			*w = 0;
		} else if (!strcmp(tok, "TRIM")) {
			size_t l;
			for (r = s; *r == ' ' || *r == '\t'; r++) ;
			memmove(s, r, strlen(r) + 1);
			l = strlen(s);
			while (l && (s[l - 1] == ' ' || s[l - 1] == '\t')) s[--l] = 0;
		} else if (!strcmp(tok, "TRIM_COMMENT") || !strcmp(tok, "UNCOMMENT")) {
			if ((r = strchr(s, '!')) != 0) *r = 0;
		}
	}
}

static const char *v_sys_version(void)
{
#ifdef __MINT__
#ifndef HOST_KERNEL
	return is_magic() ? "MagiC" : "MiNT";
#else /* HOST_KERNEL */
	static char name[24];

	if (!*name) {
		char b[80];

		strcpy(name, is_magic() ? "MagiC" : "MiNT");
		if (read_text("u:\\kern\\version", b, sizeof b) > 0 && !strncasecmp(b, "sprint", 6)) {
			char *v = b + 6 + strcspn(b + 6, "0123456789\n");

			v[strspn(v, "0123456789.")] = 0;
			snprintf(name, sizeof name, *v ? "SpriNT V%.10s" : "SpriNT", v);
		}
	}
	return name;
#endif /* HOST_KERNEL */
#else
	return "Unix";
#endif
}

/* F$SEARCH contexts: the list of matches of the last spec */
static strlist v_search_list;
static char v_search_spec[300];
static int v_search_pos, v_search_init;

static int v_lexical(v_ex *x, const char *fname, v_val *res)
{
	v_val a[6];
	int n, i;
	char name[32];
	snprintf(name, sizeof name, "%s", fname);
	v_upcase(name);
	n = v_lex_args(x, a, 6);
	*res = v_str("");
#define ARGS(k) (n > (k) ? (a[k].is_str ? a[k].s : "") : "")
#define ARGI(k) (n > (k) ? v_as_int(&a[k]) : 0)
	if (!strcmp(name, "F$LENGTH")) {
		char *s = n ? v_as_str(&a[0]) : xstrdup("");
		v_val_free(res);
		*res = v_int((long)strlen(s));
		free(s);
	} else if (!strcmp(name, "F$EXTRACT")) {
		long st = ARGI(0), ln = ARGI(1);
		char *s = n > 2 ? v_as_str(&a[2]) : xstrdup("");
		long l = (long)strlen(s);
		v_val_free(res);
		if (st < 0) st = 0;
		if (st > l) st = l;
		if (ln < 0) ln = 0;
		if (st + ln > l) ln = l - st;
		s[st + ln] = 0;
		*res = v_str(s + st);
		free(s);
	} else if (!strcmp(name, "F$LOCATE")) {
		char *sub = n ? v_as_str(&a[0]) : xstrdup(""), *s = n > 1 ? v_as_str(&a[1]) : xstrdup(""), *f = strstr(s, sub);
		v_val_free(res);
		*res = v_int(f ? (long)(f - s) : (long)strlen(s));
		free(sub); free(s);
	} else if (!strcmp(name, "F$ELEMENT")) {
		long k = ARGI(0);
		char *d = n > 1 ? v_as_str(&a[1]) : xstrdup(","), *s = n > 2 ? v_as_str(&a[2]) : xstrdup(""), *p = s, *q;
		char dc = d[0] ? d[0] : ',';
		v_val_free(res);
		for (; k > 0 && p; k--) { q = strchr(p, dc); p = q ? q + 1 : 0; }
		if (!p) *res = v_str(d);
		else {
			if ((q = strchr(p, dc)) != 0) *q = 0;
			*res = v_str(p);
		}
		free(d); free(s);
	} else if (!strcmp(name, "F$EDIT")) {
		char *s = n ? v_as_str(&a[0]) : xstrdup("");
		v_edit_string(s, ARGS(1));
		v_val_free(res);
		*res = v_str(s);
		free(s);
	} else if (!strcmp(name, "F$INTEGER")) {
		v_val_free(res);
		*res = v_int(n ? v_as_int(&a[0]) : 0);
	} else if (!strcmp(name, "F$STRING")) {
		char *s = n ? v_as_str(&a[0]) : xstrdup("");
		v_val_free(res);
		*res = v_str(s);
		free(s);
	} else if (!strcmp(name, "F$CVUI") || !strcmp(name, "F$CVSI")) {
		v_val_free(res);
		*res = v_int(ARGI(2));
	} else if (!strcmp(name, "F$TIME")) {
		char t[32];
		v_timestr(time(0), t, 1);
		v_val_free(res);
		*res = v_str(t);
	} else if (!strcmp(name, "F$CVTIME")) {
		time_t t = n && *ARGS(0) ? v_parse_time(ARGS(0)) : time(0);
		char out[40], fld[16];
		struct tm *tm;
		snprintf(fld, sizeof fld, "%s", n > 2 ? ARGS(2) : "DATETIME");
		v_upcase(fld);
		if (t == (time_t)-1) t = time(0);
		tm = localtime(&t);
		if (!strcmp(fld, "YEAR")) sprintf(out, "%04d", tm->tm_year + 1900);
		else if (!strcmp(fld, "MONTH")) sprintf(out, "%02d", tm->tm_mon + 1);
		else if (!strcmp(fld, "DAY")) sprintf(out, "%02d", tm->tm_mday);
		else if (!strcmp(fld, "HOUR")) sprintf(out, "%02d", tm->tm_hour);
		else if (!strcmp(fld, "MINUTE")) sprintf(out, "%02d", tm->tm_min);
		else if (!strcmp(fld, "SECOND")) sprintf(out, "%02d", tm->tm_sec);
		else if (!strcmp(fld, "WEEKDAY")) {
			static const char *wd[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
			strcpy(out, wd[tm->tm_wday]);
		} else if (!strcmp(fld, "DATE")) sprintf(out, "%04d-%02d-%02d", tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
		else if (!strcmp(fld, "TIME")) sprintf(out, "%02d:%02d:%02d.00", tm->tm_hour, tm->tm_min, tm->tm_sec);
		else sprintf(out, "%04d-%02d-%02d %02d:%02d:%02d.00", tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
		             tm->tm_hour, tm->tm_min, tm->tm_sec);
		v_val_free(res);
		*res = v_str(out);
	} else if (!strcmp(name, "F$TRNLNM") || !strcmp(name, "F$LOGICAL")) {
		const char *v = v_lnm_get(ARGS(0));
		v_val_free(res);
		*res = v_str(v ? v : "");
	} else if (!strcmp(name, "F$TYPE")) {
		int is_int;
		const char *v = v_sym_value(ARGS(0), &is_int);
		v_val_free(res);
		*res = v_str(!v ? "" : is_int ? "INTEGER" : "STRING");
	} else if (!strcmp(name, "F$MODE")) {
		v_val_free(res);
		*res = v_str(interactive ? "INTERACTIVE" : "OTHER");
	} else if (!strcmp(name, "F$DIRECTORY")) {
		char d[400], *b;
		v_vms_cwd(d, sizeof d);
		b = strchr(d, '[');
		v_val_free(res);
		*res = v_str(b ? b : d);
	} else if (!strcmp(name, "F$ENVIRONMENT")) {
		char item[32], out[400];
		snprintf(item, sizeof item, "%s", ARGS(0));
		v_upcase(item);
		out[0] = 0;
		if (!strcmp(item, "DEFAULT")) v_vms_cwd(out, sizeof out);
		else if (!strcmp(item, "PROMPT")) snprintf(out, sizeof out, "%s", v_prompt_str);
		else if (!strcmp(item, "DEPTH")) sprintf(out, "%d", v_level);
		else if (!strcmp(item, "VERIFY_PROCEDURE")) strcpy(out, v_verify ? "TRUE" : "FALSE");
		else if (!strcmp(item, "INTERACTIVE")) strcpy(out, interactive ? "TRUE" : "FALSE");
		else if (!strcmp(item, "PROCEDURE")) snprintf(out, sizeof out, "%s", v_current_proc_name());
		v_val_free(res);
		if (!strcmp(item, "DEPTH")) *res = v_int(v_level);
		else *res = v_str(out);
	} else if (!strcmp(name, "F$GETSYI")) {
		char item[32], out[64];
		snprintf(item, sizeof item, "%s", ARGS(0));
		v_upcase(item);
		out[0] = 0;
		if (!strcmp(item, "NODENAME")) snprintf(out, sizeof out, "%s", v_node_name());
		else if (!strcmp(item, "VERSION")) snprintf(out, sizeof out, "%s", v_sys_version());
		else if (!strcmp(item, "HW_NAME")) strcpy(out, "Atari");
		else if (!strcmp(item, "ARCH_NAME")) strcpy(out, "m68k");
		v_val_free(res);
		*res = v_str(out);
	} else if (!strcmp(name, "F$GETJPI")) {
		char item[32], out[64];
		snprintf(item, sizeof item, "%s", ARGS(1));
		v_upcase(item);
		out[0] = 0;
		if (!strcmp(item, "PID")) sprintf(out, "%08X", (unsigned)getpid());
		else if (!strcmp(item, "USERNAME")) snprintf(out, sizeof out, "%-12s", v_user_name());
		else if (!strcmp(item, "PRCNAM")) snprintf(out, sizeof out, "%s", v_procname[0] ? v_procname : v_user_name());
		else if (!strcmp(item, "NODENAME")) snprintf(out, sizeof out, "%s", v_node_name());
		v_val_free(res);
		*res = v_str(out);
	} else if (!strcmp(name, "F$USER")) {
		char out[48];
		snprintf(out, sizeof out, "[%s]", v_user_name());
		v_val_free(res);
		*res = v_str(out);
	} else if (!strcmp(name, "F$PID")) {
		char out[16];
		sprintf(out, "%08X", (unsigned)getpid());
		v_val_free(res);
		*res = v_str(out);
	} else if (!strcmp(name, "F$MESSAGE")) {
		long c = ARGI(0);
		char out[80];
		int sv = (int)(c & 7);
		if (sv > 4) sv = 1;
		sprintf(out, "%%SYSTEM-%c-STATUS, status %%X%08lX", "WSEIF"[sv], c);
		v_val_free(res);
		*res = v_str(out);
	} else if (!strcmp(name, "F$SEARCH")) {
		/* the next file matching the spec; "" at the end */
		const char *spec = ARGS(0);
		v_val_free(res);
		if (!v_search_init || strcasecmp(spec, v_search_spec)) {
			if (v_search_init) lfree(&v_search_list);
			linit(&v_search_list);
			v_search_init = 1;
			v_search_pos = 0;
			snprintf(v_search_spec, sizeof v_search_spec, "%s", spec);
			if (v_has_wild(spec) || strstr(spec, "...")) v_expand(spec, 0, 0, &v_search_list);
			else {
				strlist t;
				linit(&t);
				v_expand(spec, 0, 0, &t);
				if (t.n && v_exists(t.v[0])) ladd(&v_search_list, xstrdup(t.v[0]));
				lfree(&t);
			}
		}
		if (v_search_pos < v_search_list.n) {
			char vs[500];
			v_vms_spec(v_search_list.v[v_search_pos++], vs, sizeof vs);
			*res = v_str(vs);
		} else {
			v_search_init = 0;
			lfree(&v_search_list);
			*res = v_str("");
		}
	} else if (!strcmp(name, "F$PARSE")) {
		/* the full spec (FIELD: DEVICE, DIRECTORY, NAME, TYPE, VERSION) */
		v_spec sp;
		char spec[400], field[16], out[500];
		snprintf(spec, sizeof spec, "%s", ARGS(0));
		snprintf(field, sizeof field, "%s", n > 3 ? ARGS(3) : "");
		v_upcase(field);
		v_val_free(res);
		if (v_parse_spec(spec, &sp) < 0) { *res = v_str(""); goto done; }
		if (n > 1 && *ARGS(1)) {
			v_spec d;
			if (v_parse_spec(ARGS(1), &d) == 0 && d.hasname) {
				if (!sp.hasname) { snprintf(sp.name, sizeof sp.name, "%s", d.name); sp.hasname = 1; sp.hastype = d.hastype; }
				else if (!sp.hastype && strchr(d.name, '.')) {
					char nm[140];
					snprintf(nm, sizeof nm, "%s%s", sp.name, strchr(d.name, '.'));
					snprintf(sp.name, sizeof sp.name, "%s", nm);
				}
			}
		}
		{
			char dir[400], nm[140], *dot;
			v_host_to_vmsdir(sp.dir, dir, sizeof dir);
			snprintf(nm, sizeof nm, "%s", sp.name);
			v_upcase(nm);
			dot = strchr(nm, '.');
			if (!strcmp(field, "DEVICE")) { char *c = strchr(dir, ':'); if (c) c[1] = 0; snprintf(out, sizeof out, "%s", dir); }
			else if (!strcmp(field, "DIRECTORY")) { char *b = strchr(dir, '['); snprintf(out, sizeof out, "%s", b ? b : dir); }
			else if (!strcmp(field, "NAME")) { if (dot) *dot = 0; snprintf(out, sizeof out, "%s", nm); }
			else if (!strcmp(field, "TYPE")) snprintf(out, sizeof out, "%s", dot ? dot : ".");
			else if (!strcmp(field, "VERSION")) strcpy(out, ";");
			else snprintf(out, sizeof out, "%s%s%s;", dir, nm, dot ? "" : ".");
		}
		*res = v_str(out);
	} else if (!strcmp(name, "F$FILE_ATTRIBUTES") || !strcmp(name, "F$FILE")) {
		strlist t;
		char item[16], out[64];
		struct stat st;
		linit(&t);
		snprintf(item, sizeof item, "%s", ARGS(1));
		v_upcase(item);
		v_val_free(res);
		out[0] = 0;
		if (v_expand(ARGS(0), 0, 0, &t) > 0 && stat(t.v[0], &st) == 0) {
			if (!strcmp(item, "EOF") || !strcmp(item, "ALQ")) sprintf(out, "%ld", (long)((st.st_size + 511) / 512));
			else if (!strcmp(item, "FSZ") || !strcmp(item, "SIZE")) sprintf(out, "%ld", (long)st.st_size);
			else if (!strcmp(item, "CDT") || !strcmp(item, "RDT")) v_timestr(st.st_mtime, out, 1);
			else if (!strcmp(item, "DIRECTORY")) strcpy(out, S_ISDIR(st.st_mode) ? "TRUE" : "FALSE");
			else if (!strcmp(item, "RFM")) strcpy(out, "STMLF");
			else if (!strcmp(item, "ORG")) strcpy(out, "SEQ");
		}
		lfree(&t);
		if (!strcmp(item, "EOF") || !strcmp(item, "ALQ") || !strcmp(item, "FSZ") || !strcmp(item, "SIZE"))
			*res = v_int(atol(out));
		else *res = v_str(out);
	} else {
		for (i = 0; i < n; i++) v_val_free(&a[i]);
		v_val_free(res);
		v_msg("DCL", 'W', "IVKEYW", "unrecognized keyword - check validity and spelling");
		x->err = 3;
		return -1;
	}
done:
	for (i = 0; i < n; i++) v_val_free(&a[i]);
	return 0;
#undef ARGS
#undef ARGI
}
