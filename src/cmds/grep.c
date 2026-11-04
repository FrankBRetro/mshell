/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * grep - print lines that match a pattern
 *   grep [-EFivwxcnlLhHqrs] [-e pattern] [-f file] pattern [file...]
 *
 * Patterns are regular expressions:  .  *  ^  $  [abc]  [^a-z]  \x
 * With -E also:  +  ?  |  ( )  and {n,m}; in basic patterns write them
 * as \+ \? \| \( \) \{n,m\}.  Back-references are not supported.
 */
#include "common.h"
#include <ctype.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>

static int f_ext, f_fixed, f_icase, f_invert, f_word, f_line, f_count;
static int f_num, f_list, f_nolist, f_name = -1, f_quiet, f_rec, f_silent;
static int any_match, had_error;

/* ------------------------------------------------------------------ */
/* regular expressions: compiled to a small node tree, matched by     */
/* backtracking                                                        */
/* ------------------------------------------------------------------ */
enum { N_CHAR, N_ANY, N_SET, N_BOL, N_EOL, N_GROUP, N_WORDB };

typedef struct node node;
typedef struct alt alt;

struct node {
	int type;
	int ch;                        /* N_CHAR */
	unsigned char set[32];         /* N_SET */
	alt *group;                    /* N_GROUP: alternatives */
	int min, max;                  /* repetition; max -1 = unlimited */
	node *next;
};

struct alt {                       /* one alternative: a list of nodes */
	node *first;
	alt *next;
};

static const char *rp;             /* parse position */
static int perr;

static void *xcalloc(size_t n)
{
	void *p = calloc(1, n);
	if (!p) { fprintf(stderr, "grep: out of memory\n"); exit(2); }
	return p;
}

static int fold(int c) { return f_icase ? tolower(c) : c; }

static void set_add(unsigned char *set, int c)
{
	set[c >> 3] |= 1 << (c & 7);
	if (f_icase && isalpha(c)) {
		int o = islower(c) ? toupper(c) : tolower(c);
		set[o >> 3] |= 1 << (o & 7);
	}
}

static int in_set(const unsigned char *set, int c) { return set[c >> 3] & (1 << (c & 7)); }

/* is the next part an operator in this syntax? (e.g. '+' in ERE, "\+" in BRE) */
static int op(const char *p, char c)
{
	if (f_ext) return p[0] == c;
	return p[0] == '\\' && p[1] == c;
}
static int oplen(void) { return f_ext ? 1 : 2; }

static alt *parse_alts(int depth);
static int at_alt_end_after(const char *p, int depth);

static void parse_class(node *n)
{
	int neg = 0, first = 1, i;
	rp++;                                   /* [ */
	if (*rp == '^') { neg = 1; rp++; }
	while (*rp && (first || *rp != ']')) {
		int lo = (unsigned char)*rp, hi;
		first = 0;
		if (lo == '[' && rp[1] == ':') {
			/* [:alpha:] and friends */
			const char *e = strstr(rp + 2, ":]");
			if (e) {
				int len = e - (rp + 2), c;
				for (c = 1; c < 256; c++) {
					int ok = 0;
					if (!strncmp(rp + 2, "alpha", len)) ok = isalpha(c);
					else if (!strncmp(rp + 2, "digit", len)) ok = isdigit(c);
					else if (!strncmp(rp + 2, "alnum", len)) ok = isalnum(c);
					else if (!strncmp(rp + 2, "space", len)) ok = isspace(c);
					else if (!strncmp(rp + 2, "upper", len)) ok = isupper(c);
					else if (!strncmp(rp + 2, "lower", len)) ok = islower(c);
					else if (!strncmp(rp + 2, "punct", len)) ok = ispunct(c);
					else if (!strncmp(rp + 2, "xdigit", len)) ok = isxdigit(c);
					if (ok) set_add(n->set, c);
				}
				rp = e + 2;
				continue;
			}
		}
		rp++;
		hi = lo;
		if (rp[0] == '-' && rp[1] && rp[1] != ']') { hi = (unsigned char)rp[1]; rp += 2; }
		for (i = lo; i <= hi; i++) set_add(n->set, i);
	}
	if (*rp != ']') { perr = 1; return; }
	rp++;
	if (neg) for (i = 0; i < 32; i++) n->set[i] = ~n->set[i];
	n->set[0] &= ~1;                        /* never NUL */
}

static node *parse_atom(int depth)
{
	node *n;
	if (op(rp, '(')) {
		rp += oplen();
		n = xcalloc(sizeof *n);
		n->type = N_GROUP;
		n->group = parse_alts(depth + 1);
		if (!op(rp, ')')) { perr = 1; return n; }
		rp += oplen();
		return n;
	}
	n = xcalloc(sizeof *n);
	if (*rp == '.') { n->type = N_ANY; rp++; }
	else if (*rp == '[') { n->type = N_SET; parse_class(n); }
	else if (*rp == '\\' && rp[1]) {
		rp++;
		if (*rp == '<' || *rp == '>' || *rp == 'b') { n->type = N_WORDB; rp++; }
		else if (strchr("wWsSdD", *rp)) {
			int c, low = islower((unsigned char)*rp), kind = tolower((unsigned char)*rp);
			n->type = N_SET;
			for (c = 1; c < 256; c++) {
				int is = kind == 'w' ? (isalnum(c) || c == '_') : kind == 'd' ? isdigit(c) : isspace(c);
				if (low ? is : !is) set_add(n->set, c);
			}
			rp++;
		} else { n->type = N_CHAR; n->ch = (unsigned char)*rp++; }
	} else { n->type = N_CHAR; n->ch = (unsigned char)*rp++; }
	return n;
}

static int at_alt_end(int depth)
{
	if (!*rp) return 1;
	if (op(rp, '|')) return 1;
	if (depth > 0 && op(rp, ')')) return 1;
	return 0;
}

static alt *parse_seq(int depth)
{
	alt *a = xcalloc(sizeof *a);
	node **tail = &a->first;
	int start = 1;
	while (!at_alt_end(depth) && !perr) {
		node *n;
		if (*rp == '^' && (start || f_ext)) {
			n = xcalloc(sizeof *n); n->type = N_BOL; rp++;
		} else if (*rp == '$' && (f_ext || at_alt_end_after(rp + 1, depth))) {
			n = xcalloc(sizeof *n); n->type = N_EOL; rp++;
		} else if (*rp == '*' && start) {
			n = xcalloc(sizeof *n); n->type = N_CHAR; n->ch = '*'; rp++;   /* leading * is literal */
		} else n = parse_atom(depth);
		n->min = n->max = 1;
		/* quantifiers */
		for (;;) {
			if (*rp == '*') { n->min = 0; n->max = -1; rp++; }
			else if (op(rp, '+')) { n->min = n->min ? 1 : 0; n->max = -1; rp += oplen(); }
			else if (op(rp, '?')) { n->min = 0; rp += oplen(); }
			else if (op(rp, '{') && (isdigit((unsigned char)rp[oplen()]) || rp[oplen()] == ',')) {
				char *e;
				rp += oplen();
				n->min = (int)strtol(rp, &e, 10);
				rp = e;
				if (*rp == ',') {
					rp++;
					if (isdigit((unsigned char)*rp)) { n->max = (int)strtol(rp, &e, 10); rp = e; }
					else n->max = -1;
				} else n->max = n->min;
				if (!op(rp, '}')) { perr = 1; break; }
				rp += oplen();
			} else break;
		}
		*tail = n;
		tail = &n->next;
		start = 0;
	}
	return a;
}

/* "$" is an anchor only at the end of the pattern (or of an alternative) */
static int at_alt_end_after(const char *p, int depth)
{
	if (!*p) return 1;
	if (op(p, '|')) return 1;
	if (depth > 0 && op(p, ')')) return 1;
	return 0;
}

static alt *parse_alts(int depth)
{
	alt *first = parse_seq(depth), *a = first;
	while (op(rp, '|') && !perr) {
		rp += oplen();
		a->next = parse_seq(depth);
		a = a->next;
	}
	return first;
}

/* ---- matching ---- */
static const char *line_start;

static int is_word(int c) { return isalnum(c) || c == '_'; }

/* what to match after the current node list ends: either more nodes,
 * or (for a group) the point where the group may repeat */
typedef struct cont {
	node *n;                      /* nodes to continue with */
	node *grp;                    /* or: group that just completed a pass */
	int count;                    /* passes done so far */
	const char *start;            /* where this pass began */
	struct cont *up;
} cont;

static const char *match_nodes(node *n, const char *s, cont *k);

static int one(node *n, const char *s)
{
	int c = (unsigned char)*s;
	if (!c) return 0;
	switch (n->type) {
	case N_CHAR: return fold(c) == fold(n->ch);
	case N_ANY:  return 1;
	case N_SET:  return in_set(n->set, c);
	}
	return 0;
}

/* group g has been matched `count` times; try another pass, else go on */
static const char *group_more(node *g, const char *s, int count, cont *k)
{
	const char *r;
	if (g->max < 0 || count < g->max) {
		alt *a;
		for (a = g->group; a; a = a->next) {
			cont kk;
			kk.n = 0; kk.grp = g; kk.count = count + 1; kk.start = s; kk.up = k;
			r = match_nodes(a->first, s, &kk);
			if (r) return r;
		}
	}
	if (count >= g->min) return match_nodes(g->next, s, k);
	return 0;
}

static const char *match_nodes(node *n, const char *s, cont *k)
{
	if (!n) {
		if (!k) return s;
		if (k->grp) {
			/* a pass of the group is complete; an empty pass may not repeat */
			if (s == k->start) return k->count >= k->grp->min ? match_nodes(k->grp->next, s, k->up) : 0;
			return group_more(k->grp, s, k->count, k->up);
		}
		return match_nodes(k->n, s, k->up);
	}
	switch (n->type) {
	case N_BOL:   return s == line_start ? match_nodes(n->next, s, k) : 0;
	case N_EOL:   return *s == 0 ? match_nodes(n->next, s, k) : 0;
	case N_WORDB: {
		int before = s > line_start && is_word((unsigned char)s[-1]);
		int after = is_word((unsigned char)*s);
		return before != after ? match_nodes(n->next, s, k) : 0;
	}
	case N_GROUP:
		return group_more(n, s, 0, k);
	}
	{
		/* simple atom: take as many as allowed, then back off (greedy) */
		int max = n->max, cnt = 0;
		const char *p = s, *r;
		while ((max < 0 || cnt < max) && one(n, p)) { p++; cnt++; }
		for (; cnt >= n->min; cnt--, p--) {
			r = match_nodes(n->next, p, k);
			if (r) return r;
			if (cnt == 0) break;
		}
	}
	return 0;
}

static const char *match_alts(alt *a, const char *s)
{
	for (; a; a = a->next) {
		const char *r = match_nodes(a->first, s, 0);
		if (r) return r;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* patterns                                                            */
/* ------------------------------------------------------------------ */
typedef struct pat { char *text; alt *re; struct pat *next; } pat;
static pat *patterns;

static void add_pattern(const char *p)
{
	/* a pattern with new lines is several patterns */
	const char *nl;
	do {
		pat *n = xcalloc(sizeof *n), **t;
		nl = strchr(p, '\n');
		n->text = xcalloc(nl ? (size_t)(nl - p + 1) : strlen(p) + 1);
		memcpy(n->text, p, nl ? (size_t)(nl - p) : strlen(p));
		for (t = &patterns; *t; t = &(*t)->next) ;
		*t = n;
		if (nl) p = nl + 1;
	} while (nl);
}

static void compile_all(void)
{
	pat *p;
	for (p = patterns; p; p = p->next) {
		if (f_fixed) continue;
		rp = p->text;
		perr = 0;
		p->re = parse_alts(0);
		if (perr || *rp) {
			fprintf(stderr, "grep: invalid pattern: %s\n", p->text);
			exit(2);
		}
	}
}

/* find a match of p in line: from *ms to *me */
static int find_in(pat *p, const char *line, const char **ms, const char **me)
{
	const char *s;
	line_start = line;
	for (s = line; ; s++) {
		const char *e = 0;
		if (f_fixed) {
			size_t n = strlen(p->text);
			if (f_icase ? !strncasecmp(s, p->text, n) : !strncmp(s, p->text, n)) e = s + n;
		} else e = match_alts(p->re, s);
		if (e) {
			int ok = 1;
			if (f_line && (s != line || *e)) ok = 0;
			if (f_word && ((s > line && is_word((unsigned char)s[-1])) || is_word((unsigned char)*e) || e == s))
				ok = 0;
			if (ok) { *ms = s; *me = e; return 1; }
		}
		if (!*s || f_line) break;
	}
	return 0;
}

static int line_matches(const char *line)
{
	pat *p;
	const char *a, *b;
	for (p = patterns; p; p = p->next) if (find_in(p, line, &a, &b)) return 1;
	return 0;
}

/* ------------------------------------------------------------------ */
/* files                                                               */
/* ------------------------------------------------------------------ */
static int show_names;

static void grep_stream(FILE *f, const char *name)
{
	char *line = 0;
	size_t cap = 0;
	long lineno = 0, count = 0;
	int binary = 0, c;

	for (;;) {
		size_t len = 0;
		int got = 0;
		while ((c = getc(f)) != EOF) {
			got = 1;
			if (len + 2 > cap) {
				char *n = realloc(line, cap ? cap * 2 : 256);
				if (!n) { fprintf(stderr, "grep: out of memory\n"); exit(2); }
				line = n;
				cap = cap ? cap * 2 : 256;
			}
			if (c == '\n') break;
			if (c == 0) binary = 1;
			line[len++] = (char)c;
		}
		if (!got) break;
		if (len && line[len - 1] == '\r') len--;      /* TOS line ends */
		line[len] = 0;
		lineno++;
		if (line_matches(line) != f_invert) {
			count++;
			any_match = 1;
			if (f_quiet) exit(0);
			if (f_list || f_nolist) break;
			if (f_count) continue;
			if (binary) {
				printf("Binary file %s matches\n", name);
				break;
			}
			if (show_names) printf("%s:", name);
			if (f_num) printf("%ld:", lineno);
			puts(line);
		}
		if (c == EOF) break;
	}
	if (f_count) {
		if (show_names) printf("%s:", name);
		printf("%ld\n", count);
	}
	if (f_list && count) puts(name);
	if (f_nolist && !count) puts(name);
	free(line);
}

static void grep_path(const char *path, int top)
{
	struct stat st;
	FILE *f;
	if (!strcmp(path, "-")) { grep_stream(stdin, "(standard input)"); return; }
	if (stat(path, &st) < 0) {
		if (!f_silent) fprintf(stderr, "grep: %s: %s\n", path, strerror(errno));
		had_error = 1;
		return;
	}
	if (S_ISDIR(st.st_mode)) {
		DIR *d;
		struct dirent *e;
		if (!f_rec) {
			if (!f_silent) fprintf(stderr, "grep: %s: Is a directory\n", path);
			return;
		}
		d = opendir(path);
		if (!d) { if (!f_silent) fprintf(stderr, "grep: %s: %s\n", path, strerror(errno)); had_error = 1; return; }
		while ((e = readdir(d)) != 0) {
			char sub[1024];
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			path_join(sub, sizeof sub, path, e->d_name);
			grep_path(sub, 0);
		}
		closedir(d);
		return;
	}
	(void)top;
	f = fopen(path, "rb");
	if (!f) {
		if (!f_silent) fprintf(stderr, "grep: %s: %s\n", path, strerror(errno));
		had_error = 1;
		return;
	}
	grep_stream(f, path);
	fclose(f);
}

static void usage(void)
{
	fprintf(stderr, "usage: grep [-EFivwxcnlLhHqrs] [-e pattern] [-f file] pattern [file...]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	int i, have_pat = 0, nfiles;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (!strcmp(argv[i], "--help")) usage();
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'E': f_ext = 1; break;
			case 'F': f_fixed = 1; break;
			case 'G': f_ext = 0; break;
			case 'i': case 'y': f_icase = 1; break;
			case 'v': f_invert = 1; break;
			case 'w': f_word = 1; break;
			case 'x': f_line = 1; break;
			case 'c': f_count = 1; break;
			case 'n': f_num = 1; break;
			case 'l': f_list = 1; break;
			case 'L': f_nolist = 1; break;
			case 'h': f_name = 0; break;
			case 'H': f_name = 1; break;
			case 'q': f_quiet = 1; break;
			case 'r': case 'R': f_rec = 1; break;
			case 's': f_silent = 1; break;
			case 'e': case 'f': {
				const char *arg = o[1] ? o + 1 : (i + 1 < argc ? argv[++i] : 0);
				if (!arg) usage();
				if (*o == 'e') add_pattern(arg);
				else {
					FILE *pf = strcmp(arg, "-") ? fopen(arg, "r") : stdin;
					char buf[1024];
					if (!pf) { fprintf(stderr, "grep: %s: %s\n", arg, strerror(errno)); return 2; }
					while (fgets(buf, sizeof buf, pf)) {
						size_t l = strlen(buf);
						while (l && (buf[l - 1] == '\n' || buf[l - 1] == '\r')) buf[--l] = 0;
						add_pattern(buf);
					}
					if (pf != stdin) fclose(pf);
				}
				have_pat = 1;
				o += strlen(o) - 1;
				break;
			}
			default:
				fprintf(stderr, "grep: unknown option -%c\n", *o);
				usage();
			}
		}
	}
	if (!have_pat) {
		if (i >= argc) usage();
		add_pattern(argv[i++]);
	}
	compile_all();
	nfiles = argc - i;
	show_names = f_name >= 0 ? f_name : (nfiles > 1 || f_rec);
	if (nfiles == 0) {
		if (f_rec) grep_path(".", 1);
		else grep_stream(stdin, "(standard input)");
	}
	for (; i < argc; i++) grep_path(argv[i], 1);
	fflush(stdout);
	if (had_error && !f_quiet) return 2;
	return any_match ? 0 : 1;
}
