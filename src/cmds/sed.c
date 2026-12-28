/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * sed - edit a stream of lines
 *   sed [-nEis] [-e script] [-f file] [script] [file...]
 *
 * Addresses: 5  $  /text/  2,9  /a/,/b/  3,+2  0~4  and ! behind them.
 * Commands: s/a/b/[g][p][i][n][w file]  y/ab/xy/  d p q = { } a i c  n N D P
 * h H g G x  b t : r w l  -i changes the files themselves.
 */
#define CMD_STACK 32768L
#include "common.h"
#include <ctype.h>
#include <regex.h>

typedef struct { char *s; long len, cap; int open; } BUF;      /* open: the file ended without a new line */
typedef struct { enum { NONE, LINE, LAST, TEXT, STEP, PLUS } kind; long n, step; regex_t *re; } ADDR;
typedef struct {
	ADDR a, b;
	int not, on;
	long until;
	char c;
	char *text;             /* a i c, a label, a file name, y's table */
	int to;                 /* { and b, t, T: where it goes on */
	regex_t *re;
	int global, print, nth;
	FILE *out;
} CMD;

static CMD *cmds;
static int ncmds, quiet, ext, separate, inplace, err;
static char *suffix;
static char *script;
static regex_t *last_re;
static BUF pat, hold, spare, after;
static FILE *out, *in;
static char **files;
static int nfiles, nextfile, fresh_file;
static long lineno;
static int ahead_ok, owed;       /* owed: a new line, if anything comes behind it */
static BUF ahead;
static char cur_name[300], tmp_name[300];

static void die(const char *what, const char *s)
{
	fprintf(stderr, "sed: %s%s%s\n", what, s ? ": " : "", s ? s : "");
	exit(2);
}

static void *need(void *p) { if (!p) die("out of memory", 0); return p; }

static void add(BUF *b, const char *s, long n)
{
	if (b->len + n + 1 > b->cap) {
		b->cap = (b->len + n + 1) * 3 / 2 + 80;
		b->s = need(realloc(b->s, b->cap));
	}
	memcpy(b->s + b->len, s, n);
	b->len += n;
	b->s[b->len] = 0;
}

static void set(BUF *b, const char *s, long n) { b->len = 0; add(b, s, n); }

/* ---- the script ---- */
static char *sp;

static void blanks(void) { while (*sp == ' ' || *sp == '\t') sp++; }

/* up to the delimiter d; \d is d itself and \n a new line */
static char *upto(int d, int pattern)
{
	BUF b = { 0, 0, 0 };
	int set_ = 0;

	add(&b, "", 0);
	for (; *sp && (*sp != d || set_); sp++) {
		if (*sp == '\\' && sp[1] && !set_) {
			sp++;
			if (*sp == d && !(pattern && strchr("(){}|+?*.[]^$", d))) { add(&b, sp, 1); continue; }
			if (*sp == 'n' && pattern) { add(&b, "\n", 1); continue; }
			if (*sp == 't' && pattern) { add(&b, "\t", 1); continue; }
			if (*sp == 'r' && pattern) { add(&b, "\r", 1); continue; }
			add(&b, "\\", 1);
		} else if (pattern && *sp == '[' && !set_) {
			set_ = 1;
			add(&b, sp, 1);
			if (sp[1] == '^') add(&b, ++sp, 1);
			if (sp[1] == ']') add(&b, ++sp, 1);
			continue;
		} else if (*sp == ']') set_ = 0;
		else if (*sp == '\n' && pattern) die("a pattern without an end", script);
		add(&b, sp, 1);
	}
	if (!*sp) die("a command without an end", script);
	sp++;
	return b.s;
}

static regex_t *compile(char *s, int icase)
{
	regex_t *r;
	char msg[80];
	int e;

	if (!*s) return 0;                      /* the last one again */
	r = need(malloc(sizeof *r));
	e = regcomp(r, s, (ext ? REG_EXTENDED : 0) | (icase ? REG_ICASE : 0));
	if (e) { regerror(e, r, msg, sizeof msg); die(s, msg); }
	return r;
}

static int address(ADDR *a, int second)
{
	if (isdigit((unsigned char)*sp)) {
		a->kind = LINE;
		a->n = strtol(sp, &sp, 10);
		if (*sp == '~') { sp++; a->kind = STEP; a->step = strtol(sp, &sp, 10); }
	} else if (*sp == '$') { a->kind = LAST; sp++; }
	else if (second && *sp == '+') { sp++; a->kind = PLUS; a->n = strtol(sp, &sp, 10); }
	else if (*sp == '/' || (*sp == '\\' && sp[1])) {
		int d = *sp++ == '/' ? '/' : *sp++, i = 0;
		char *s = upto(d, 1);
		if (*sp == 'I') { sp++; i = 1; }
		a->kind = TEXT;
		a->re = compile(s, i);
	} else return 0;
	return 1;
}

static FILE *file_named(char *s)
{
	static struct { char *name; FILE *f; } open_[8];
	int i;

	if (!strcmp(s, "/dev/stdout")) return stdout;
	for (i = 0; i < 8 && open_[i].name; i++) if (!strcmp(open_[i].name, s)) return open_[i].f;
	if (i == 8) die("too many files to write", 0);
	open_[i].name = s;
	open_[i].f = fopen(s, "wb");
	if (!open_[i].f) die(s, strerror(errno));
	return open_[i].f;
}

static void parse(void)
{
	int open_[20], depth = 0, i, k;
	CMD *c;

	for (sp = script; ; ) {
		while (*sp == ' ' || *sp == '\t' || *sp == '\n' || *sp == ';' || *sp == '\r') sp++;
		if (!*sp) break;
		if (*sp == '#') { while (*sp && *sp != '\n') sp++; continue; }
		if (!(ncmds & 15)) cmds = need(realloc(cmds, (ncmds + 16) * sizeof(CMD)));
		c = &cmds[ncmds++];
		memset(c, 0, sizeof *c);
		c->to = -1;
		if (address(&c->a, 0)) {
			blanks();
			if (*sp == ',') { sp++; blanks(); if (!address(&c->b, 1)) die("a second address is missing", script); }
		}
		blanks();
		while (*sp == '!') { c->not = 1; sp++; blanks(); }
		c->c = *sp ? *sp++ : 0;
		switch (c->c) {
		case '{':
			if (depth == 20) die("too many {", 0);
			open_[depth++] = ncmds - 1;
			break;
		case '}':
			if (!depth) die("} without {", script);
			cmds[open_[--depth]].to = ncmds - 1;
			break;
		case 'a': case 'i': case 'c': {
			BUF b = { 0, 0, 0 };
			add(&b, "", 0);
			blanks();
			if (*sp == '\\') { sp++; blanks(); if (*sp == '\r') sp++; if (*sp == '\n') sp++; }
			for (; *sp && *sp != '\n'; sp++) {
				if (*sp == '\r' && sp[1] == '\n') continue;
				if (*sp == '\\' && sp[1]) sp++;
				add(&b, sp, 1);
			}
			add(&b, "\n", 1);
			c->text = b.s;
			break; }
		case ':': case 'b': case 't': case 'T': case 'r': case 'w': {
			char *s, *e;
			blanks();
			s = sp;
			while (*sp && *sp != '\n' && *sp != '\r' && (strchr("rw", c->c) || (*sp != ';' && *sp != '}'))) sp++;
			for (e = sp; e > s && (e[-1] == ' ' || e[-1] == '\t'); ) e--;
			c->text = need(malloc(e - s + 1));
			memcpy(c->text, s, e - s);
			c->text[e - s] = 0;
			if (c->c == 'w') c->out = file_named(c->text);
			break; }
		case 's': {
			int d = *sp++, icase = 0;
			char *s;
			if (!d || d == '\n' || d == '\\') die("bad s command", script);
			s = upto(d, 1);
			c->text = upto(d, 0);
			for (;; sp++) {
				if (*sp == 'g') c->global = 1;
				else if (*sp == 'p') c->print = 1;
				else if (*sp == 'i' || *sp == 'I') icase = 1;
				else if (isdigit((unsigned char)*sp)) { c->nth = (int)strtol(sp, &sp, 10); sp--; }
				else if (*sp == 'w') {
					char *f;
					sp++; blanks();
					for (f = sp; *sp && *sp != '\n' && *sp != '\r'; ) sp++;
					{ char *n = need(malloc(sp - f + 1)); memcpy(n, f, sp - f); n[sp - f] = 0; c->out = file_named(n); }
					break;
				} else break;
			}
			c->re = compile(s, icase);
			break; }
		case 'y': {
			int d = *sp++;
			char *a = upto(d, 1), *b = upto(d, 1);
			if (strlen(a) != strlen(b)) die("y: the two sets have not the same length", 0);
			c->text = need(malloc(256));
			for (i = 0; i < 256; i++) c->text[i] = (char)i;
			for (i = 0; a[i]; i++) c->text[(unsigned char)a[i]] = b[i];
			break; }
		case '=': case 'd': case 'D': case 'g': case 'G': case 'h': case 'H': case 'n': case 'N':
		case 'p': case 'P': case 'q': case 'x': case 'l':
			break;
		default:
			die("unknown command", script);
		}
		blanks();
		if (*sp && !strchr(";\n\r}#", *sp) && c->c != '{') die("something behind a command", sp);
	}
	if (depth) die("{ without }", script);
	for (i = 0; i < ncmds; i++) {
		c = &cmds[i];
		if (!strchr("btT", c->c) || !c->c) continue;
		c->to = ncmds;
		if (!*c->text) continue;
		for (k = 0; k < ncmds; k++) if (cmds[k].c == ':' && !strcmp(cmds[k].text, c->text)) break;
		if (k == ncmds) die("no such label", c->text);
		c->to = k;
	}
}

/* ---- the lines ---- */
static void close_out(void)
{
	char keep[310];

	if (!inplace || out == stdout) return;
	owed = 0;
	fclose(out);
	out = stdout;
	if (*suffix) {
		snprintf(keep, sizeof keep, "%s%s", cur_name, suffix);
		remove(keep);
		if (rename(cur_name, keep) < 0) { fprintf(stderr, "sed: %s: %s\n", keep, strerror(errno)); err = 1; }
	} else remove(cur_name);
	if (rename(tmp_name, cur_name) < 0) { fprintf(stderr, "sed: %s: %s\n", cur_name, strerror(errno)); err = 1; }
}

/* the next line into b; 0: there is none (in this file, with -i or -s) */
static int raw(BUF *b, int cross)
{
	char s[256];
	int any = 0, c;
	long n;

	for (;;) {
		if (!in) {
			if (nextfile >= nfiles || (!cross && (inplace || separate) && fresh_file)) return 0;
			strncpy(cur_name, files[nextfile], sizeof cur_name - 1);
			in = strcmp(files[nextfile], "-") ? fopen(files[nextfile], "rb") : stdin;
			nextfile++;
			if (!in) { fprintf(stderr, "sed: %s: %s\n", cur_name, strerror(errno)); err = 1; continue; }
			fresh_file = 1;
			if (inplace) {
				char *p;
				strcpy(tmp_name, cur_name);
				p = (char *)base_name(tmp_name);
				strcpy(p, "SED.TMP");
				out = fopen(tmp_name, "wb");
				if (!out) die(tmp_name, strerror(errno));
			}
			if (inplace || separate) lineno = 0;
		}
		b->len = 0;
		for (n = 0; (c = getc(in)) != EOF && c != '\n'; ) {
			any = 1;
			s[n++] = (char)c;
			if (n == sizeof s) { add(b, s, n); n = 0; }
		}
		if (any || c == '\n') {
			add(b, s, n);
			b->open = c == EOF;
			return 1;
		}
		if (in != stdin) fclose(in);
		in = 0;
		if (inplace || separate) return 0;
	}
}

/* b gets the next line: one is always read ahead, so that $ is known */
static int next_line(BUF *b, int join)
{
	if (!ahead_ok) return 0;
	if (join) { add(b, "\n", 1); add(b, ahead.s, ahead.len); }
	else set(b, ahead.s, ahead.len);
	b->open = ahead.open;
	lineno++;
	ahead_ok = raw(&ahead, 0);
	return 1;
}

/* what goes out goes through here */
static FILE *o(void)
{
	if (owed) { putc('\n', out); owed = 0; }
	return out;
}

static void put(const char *s, long n)          /* a line */
{
	fwrite(s, 1, n, o());
	if (pat.open) owed = 1;
	else putc('\n', out);
}

static void flush_after(void)
{
	if (after.len) fwrite(after.s, 1, after.len, o());
	after.len = 0;
}

static int found(regex_t *r, const char *s, regmatch_t *m, int bol)
{
	if (r) last_re = r;
	if (!last_re) die("no pattern before this one", 0);
	return regexec(last_re, s, m ? 10 : 0, m, bol ? 0 : REG_NOTBOL) == 0;
}

static int here(ADDR *a)
{
	switch (a->kind) {
	case LINE: return lineno == a->n;
	case LAST: return !ahead_ok && (inplace || separate || nextfile >= nfiles);
	case TEXT: return found(a->re, pat.s, 0, 1);
	case STEP: return a->step > 0 ? lineno >= a->n && (lineno - a->n) % a->step == 0 : lineno == a->n;
	default:   return 1;
	}
}

static int chosen(CMD *c)
{
	if (c->a.kind == NONE) return !c->not;
	if (c->b.kind == NONE) return here(&c->a) != c->not;
	if (!c->on) {
		if (!here(&c->a)) return c->not;
		c->on = 1;
		if (c->b.kind == PLUS) { c->until = lineno + c->b.n; if (!c->b.n) c->on = 0; }
		else if (c->b.kind == LINE && c->b.n <= lineno) c->on = 0;
		else if (c->b.kind == LAST && here(&c->b)) c->on = 0;
	} else if (c->b.kind == PLUS) { if (lineno >= c->until) c->on = 0; }
	else if (c->b.kind == LINE) { if (lineno >= c->b.n) { c->on = 0; if (lineno > c->b.n) return c->not; } }
	else if (here(&c->b)) c->on = 0;
	return !c->not;
}

static int replace(CMD *c)
{
	regmatch_t m[10];
	long at = 0;
	int count = 0, done = 0, last_empty_ok = 1;
	const char *t;

	spare.len = 0;
	add(&spare, "", 0);
	while (at <= pat.len && found(c->re, pat.s + at, m, at == 0)) {
		int empty = m[0].rm_so == m[0].rm_eo;
		add(&spare, pat.s + at, m[0].rm_so);
		if (empty && !last_empty_ok && m[0].rm_so == 0) ;       /* right behind the last one: none */
		else if (++count < c->nth || (!c->global && done)) add(&spare, pat.s + at + m[0].rm_so, m[0].rm_eo - m[0].rm_so);
		else {
			done = 1;
			for (t = c->text; *t; t++) {
				int k = -1;
				if (*t == '&') k = 0;
				else if (*t == '\\' && t[1]) {
					t++;
					if (*t >= '0' && *t <= '9') k = *t - '0';
					else if (*t == 'n') { add(&spare, "\n", 1); continue; }
					else if (*t == 't') { add(&spare, "\t", 1); continue; }
					else if (*t == 'r') { add(&spare, "\r", 1); continue; }
				}
				if (k < 0) add(&spare, t, 1);
				else if (m[k].rm_so >= 0) add(&spare, pat.s + at + m[k].rm_so, m[k].rm_eo - m[k].rm_so);
			}
		}
		at += m[0].rm_eo;
		last_empty_ok = 0;
		if (empty) {
			if (at < pat.len) add(&spare, pat.s + at, 1);
			at++;
			last_empty_ok = 1;
		}
		if (done && !c->global) break;
	}
	if (!done) return 0;
	if (at < pat.len) add(&spare, pat.s + at, pat.len - at);
	{ BUF b = pat; pat = spare; spare = b; pat.open = b.open; }
	return 1;
}

static void show(void)          /* l */
{
	long i;

	o();
	for (i = 0; i < pat.len; i++) {
		int c = (unsigned char)pat.s[i];
		if (c == '\\') fputs("\\\\", out);
		else if (c == '\t') fputs("\\t", out);
		else if (c == '\r') fputs("\\r", out);
		else if (c == '\n') fputs("\\n", out);
		else if (c < 32 || c > 126) fprintf(out, "\\%03o", c);
		else putc(c, out);
	}
	fputs("$\n", out);
}

static void run(void)
{
	int pc, t = 0, keep = 0, quit = 0;
	CMD *c;
	char *p;

	for (;;) {
		if (!keep) {
			while (!ahead_ok) {                     /* the next file, with -i or -s */
				flush_after();
				close_out();
				fresh_file = 0;
				if (inplace || separate) { set(&hold, "", 0); hold.open = 0; }
				if (!(ahead_ok = raw(&ahead, 1)) && nextfile >= nfiles && !in) return;
			}
			next_line(&pat, 0);
			t = 0;
		}
		keep = 0;
		for (pc = 0; pc < ncmds; pc++) {
			c = &cmds[pc];
			if (c->c == '}' || c->c == ':') continue;
			if (!chosen(c)) { if (c->c == '{') pc = c->to; continue; }
			switch (c->c) {
			case '=': fprintf(o(), "%ld\n", lineno); break;
			case 'a': add(&after, c->text, strlen(c->text)); break;
			case 'i': fputs(c->text, o()); break;
			case 'c': if (c->b.kind == NONE || !c->on || c->not) fputs(c->text, o()); goto no_print;
			case 'd': goto no_print;
			case 'D':
				p = strchr(pat.s, '\n');
				if (!p) goto no_print;
				set(&spare, p + 1, pat.len - (p + 1 - pat.s));
				set(&pat, spare.s, spare.len);
				keep = 1;
				goto no_print;
			case 'g': set(&pat, hold.s, hold.len); pat.open = hold.open; break;
			case 'G': add(&pat, "\n", 1); add(&pat, hold.s, hold.len); pat.open = hold.open; break;
			case 'h': set(&hold, pat.s, pat.len); hold.open = pat.open; break;
			case 'H': add(&hold, "\n", 1); add(&hold, pat.s, pat.len); hold.open = pat.open; break;
			case 'x': { BUF b = pat; pat = hold; hold = b; } break;
			case 'l': show(); break;
			case 'n':
				if (!ahead_ok) { if (!quiet) put(pat.s, pat.len); goto no_print; }
				if (!quiet) put(pat.s, pat.len);
				flush_after();
				next_line(&pat, 0);
				break;
			case 'N':
				if (!ahead_ok) goto print;
				flush_after();
				next_line(&pat, 1);
				break;
			case 'p': put(pat.s, pat.len); break;
			case 'P': p = strchr(pat.s, '\n'); fwrite(pat.s, 1, p ? p - pat.s : pat.len, o()); putc('\n', out); break;
			case 'q': quit = 1; goto print;
			case 'r': {
				FILE *f = fopen(c->text, "rb");
				char s[256];
				long n;
				if (!f) break;
				while ((n = fread(s, 1, sizeof s, f)) > 0) add(&after, s, n);
				fclose(f);
				break; }
			case 'w': fwrite(pat.s, 1, pat.len, c->out); putc('\n', c->out); break;
			case 's':
				if (!replace(c)) break;
				t = 1;
				if (c->print) put(pat.s, pat.len);
				if (c->out) { fwrite(pat.s, 1, pat.len, c->out); putc('\n', c->out); }
				break;
			case 'y': { long i; for (i = 0; i < pat.len; i++) pat.s[i] = c->text[(unsigned char)pat.s[i]]; break; }
			case 'b': pc = c->to; break;
			case 't': if (t) { t = 0; pc = c->to; } break;
			case 'T': if (!t) pc = c->to; else t = 0; break;
			}
		}
print:
		if (!quiet) put(pat.s, pat.len);
no_print:
		flush_after();
		if (quit) {
			close_out();
			return;
		}
	}
}

static void more(const char *s)
{
	size_t old = script ? strlen(script) + 1 : 0;

	script = need(realloc(script, old + strlen(s) + 1));
	if (old) script[old - 1] = '\n';
	strcpy(script + old, s);
}

int main(int argc, char **argv)
{
	static char *input[] = { "-", 0 };
	int i;
	char *a;

	out = stdout;
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (a = argv[i] + 1; *a; a++) {
			if (*a == 'n') quiet = 1;
			else if (*a == 'E' || *a == 'r') ext = 1;
			else if (*a == 's') separate = 1;
			else if (*a == 'i') { inplace = 1; suffix = a + 1; break; }
			else if (*a == 'e' || *a == 'f') {
				char *s = a[1] ? a + 1 : i + 1 < argc ? argv[++i] : 0;
				if (!s) goto usage;
				if (*a == 'e') more(s);
				else {
					BUF b = { 0, 0, 0 };
					char s1[256];
					long n;
					FILE *f = fopen(s, "rb");
					if (!f) die(s, strerror(errno));
					add(&b, "", 0);
					while ((n = fread(s1, 1, sizeof s1, f)) > 0) add(&b, s1, n);
					fclose(f);
					more(b.s);
					free(b.s);
				}
				break;
			} else goto usage;
		}
	}
	if (!script) { if (i >= argc) goto usage; more(argv[i++]); }
	parse();
	files = i < argc ? argv + i : input;
	nfiles = i < argc ? argc - i : 1;
	if (inplace && i >= argc) die("-i needs a file", 0);
	add(&hold, "", 0);
	run();
	return err;
usage:
	fprintf(stderr, "usage: sed [-nEs] [-i[suffix]] [-e script] [-f file] [script] [file...]\n");
	return 2;
}
