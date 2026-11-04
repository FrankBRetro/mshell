/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * sort - sort lines of text
 *   sort [-bcdfhmnrsuV] [-k key]... [-t sep] [-o file] [file...]
 *
 * Keys: -k F[.C][opts][,F[.C][opts]]  fields counted from 1; opts are
 * any of b d f h n r.  Without -t, fields are separated by runs of blanks.
 * The sort is stable (-s is accepted); lines equal on all keys are then
 * compared whole, as in GNU sort, unless -s is given.
 */
#include "common.h"
#include <ctype.h>

#define F_BLANK 1
#define F_DICT  2
#define F_FOLD  4
#define F_NUM   8
#define F_REV   16
#define F_HUMAN 32

typedef struct {
	int sf, sc, ef, ec;          /* start/end field and char (ec 0 = end of field) */
	int flags;
} key;

static key keys[16];
static int nkeys;
static int gflags, f_unique, f_check, f_stable, f_merge;
static int sep = -1;
static const char *outfile;

typedef struct { char *s; size_t len; } line;

/* ------------------------------------------------------------------ */
static void field_bounds(const line *l, const key *k, const char **ks, const char **ke)
{
	const char *p = l->s, *end = l->s + l->len, *fs, *fe;
	int f;
	/* start */
	for (f = 1; f < k->sf && p < end; f++) {
		if (sep >= 0) { while (p < end && *p != sep) p++; if (p < end) p++; }
		else { while (p < end && isblank((unsigned char)*p)) p++; while (p < end && !isblank((unsigned char)*p)) p++; }
	}
	fs = p;
	if ((k->flags | gflags) & F_BLANK || sep < 0) {
		if ((k->flags & F_BLANK) || (gflags & F_BLANK)) while (fs < end && isblank((unsigned char)*fs)) fs++;
	}
	if (k->sc > 1) fs = fs + (k->sc - 1) < end ? fs + (k->sc - 1) : end;
	/* end */
	if (k->ef == 0) fe = end;
	else {
		p = l->s;
		for (f = 1; f < k->ef && p < end; f++) {
			if (sep >= 0) { while (p < end && *p != sep) p++; if (p < end) p++; }
			else { while (p < end && isblank((unsigned char)*p)) p++; while (p < end && !isblank((unsigned char)*p)) p++; }
		}
		if (k->ec > 0) {
			if (sep < 0 && (k->flags & F_BLANK)) while (p < end && isblank((unsigned char)*p)) p++;
			fe = p + k->ec < end ? p + k->ec : end;
		} else {
			/* to the end of field ef */
			if (sep >= 0) { while (p < end && *p != sep) p++; }
			else { while (p < end && isblank((unsigned char)*p)) p++; while (p < end && !isblank((unsigned char)*p)) p++; }
			fe = p;
		}
	}
	if (fe < fs) fe = fs;
	*ks = fs;
	*ke = fe;
}

static double numval(const char *s, const char *e, int human)
{
	char buf[64];
	size_t n = e - s < 63 ? (size_t)(e - s) : 63;
	double v;
	char *end;
	memcpy(buf, s, n);
	buf[n] = 0;
	s = buf;
	while (isblank((unsigned char)*s)) s++;
	v = strtod(s, &end);
	if (end == s) return 0;
	if (human) {
		const char *u = "KMGTPE", *q = strchr(u, toupper((unsigned char)*end));
		if (*end && q) { int i; for (i = 0; i <= q - u; i++) v *= 1024; }
	}
	return v;
}

static int cmp_text(const char *a, const char *ae, const char *b, const char *be, int fl)
{
	for (;;) {
		int ca, cb;
		if (fl & F_DICT) {
			while (a < ae && !isalnum((unsigned char)*a) && !isblank((unsigned char)*a)) a++;
			while (b < be && !isalnum((unsigned char)*b) && !isblank((unsigned char)*b)) b++;
		}
		if (a >= ae || b >= be) return (a < ae) - (b < be);
		ca = (unsigned char)*a++;
		cb = (unsigned char)*b++;
		if (fl & F_FOLD) { ca = toupper(ca); cb = toupper(cb); }
		if (ca != cb) return ca < cb ? -1 : 1;
	}
}

static int cmp_key(const line *x, const line *y, const key *k)
{
	const char *as, *ae, *bs, *be;
	int fl = k->flags ? k->flags : gflags, r;
	field_bounds(x, k, &as, &ae);
	field_bounds(y, k, &bs, &be);
	if (fl & (F_NUM | F_HUMAN)) {
		double a = numval(as, ae, fl & F_HUMAN), b = numval(bs, be, fl & F_HUMAN);
		r = a < b ? -1 : a > b ? 1 : 0;
	} else r = cmp_text(as, ae, bs, be, fl);
	return (fl & F_REV) ? -r : r;
}

static int compare(const line *a, const line *b)
{
	int i, r;
	key whole;
	if (nkeys) {
		for (i = 0; i < nkeys; i++) if ((r = cmp_key(a, b, &keys[i])) != 0) return r;
		if (f_stable || f_unique) return 0;
		/* last resort: the whole line, byte by byte */
		r = cmp_text(a->s, a->s + a->len, b->s, b->s + b->len, 0);
		return (gflags & F_REV) ? -r : r;
	}
	whole.sf = 1; whole.sc = 0; whole.ef = 0; whole.ec = 0; whole.flags = gflags;
	r = cmp_key(a, b, &whole);
	if (r || f_stable || f_unique || !(gflags & (F_NUM | F_FOLD | F_DICT | F_HUMAN | F_BLANK))) return r;
	r = cmp_text(a->s, a->s + a->len, b->s, b->s + b->len, 0);
	return (gflags & F_REV) ? -r : r;
}

/* stable merge sort */
static void merge_sort(line *v, line *tmp, size_t n)
{
	size_t mid, i, j, k;
	if (n < 2) return;
	mid = n / 2;
	merge_sort(v, tmp, mid);
	merge_sort(v + mid, tmp, n - mid);
	if (compare(&v[mid - 1], &v[mid]) <= 0) return;
	for (i = 0, j = mid, k = 0; i < mid && j < n; )
		tmp[k++] = compare(&v[j], &v[i]) < 0 ? v[j++] : v[i++];
	while (i < mid) tmp[k++] = v[i++];
	while (j < n) tmp[k++] = v[j++];
	memcpy(v, tmp, n * sizeof(line));
}

/* ------------------------------------------------------------------ */
static line *lines;
static size_t nlines, caplines;

static void read_file(FILE *f)
{
	char *buf = 0;
	size_t cap = 0, len;
	int c;
	for (;;) {
		len = 0;
		while ((c = getc(f)) != EOF && c != '\n') {
			if (len + 2 > cap) {
				cap = cap ? cap * 2 : 128;
				buf = realloc(buf, cap);
				if (!buf) { fprintf(stderr, "sort: out of memory\n"); exit(2); }
			}
			buf[len++] = (char)c;
		}
		if (c == EOF && len == 0) break;
		if (len && buf[len - 1] == '\r') len--;
		if (nlines == caplines) {
			caplines = caplines ? caplines * 2 : 1024;
			lines = realloc(lines, caplines * sizeof(line));
			if (!lines) { fprintf(stderr, "sort: out of memory\n"); exit(2); }
		}
		lines[nlines].s = malloc(len + 1);
		if (!lines[nlines].s) { fprintf(stderr, "sort: out of memory\n"); exit(2); }
		if (len) memcpy(lines[nlines].s, buf, len);
		lines[nlines].s[len] = 0;
		lines[nlines].len = len;
		nlines++;
		if (c == EOF) break;
	}
	free(buf);
}

static int parse_flags(const char *p, int *fl)
{
	for (; *p; p++) {
		switch (*p) {
		case 'b': *fl |= F_BLANK; break;
		case 'd': *fl |= F_DICT; break;
		case 'f': *fl |= F_FOLD; break;
		case 'n': *fl |= F_NUM; break;
		case 'g': *fl |= F_NUM; break;
		case 'h': *fl |= F_HUMAN; break;
		case 'r': *fl |= F_REV; break;
		default: return -1;
		}
	}
	return 0;
}

static void parse_key(const char *s)
{
	key *k = &keys[nkeys];
	char *e;
	if (nkeys >= 16) { fprintf(stderr, "sort: too many keys\n"); exit(2); }
	memset(k, 0, sizeof *k);
	k->sf = (int)strtol(s, &e, 10);
	if (k->sf < 1) goto bad;
	if (*e == '.') { k->sc = (int)strtol(e + 1, &e, 10); if (k->sc < 1) goto bad; }
	{
		char opts[16];
		int n = 0;
		while (*e && *e != ',' && n < 15) opts[n++] = *e++;
		opts[n] = 0;
		if (parse_flags(opts, &k->flags) < 0) goto bad;
	}
	if (*e == ',') {
		char opts[16];
		int n = 0;
		k->ef = (int)strtol(e + 1, &e, 10);
		if (k->ef < 1) goto bad;
		if (*e == '.') k->ec = (int)strtol(e + 1, &e, 10);
		while (*e && n < 15) opts[n++] = *e++;
		opts[n] = 0;
		if (parse_flags(opts, &k->flags) < 0) goto bad;
	}
	nkeys++;
	return;
bad:
	fprintf(stderr, "sort: invalid key: %s\n", s);
	exit(2);
}

static void usage(void)
{
	fprintf(stderr, "usage: sort [-bcdfhmnrsu] [-k key]... [-t sep] [-o file] [file...]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	int i;
	size_t k;
	FILE *out;
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'b': gflags |= F_BLANK; break;
			case 'd': gflags |= F_DICT; break;
			case 'f': gflags |= F_FOLD; break;
			case 'n': case 'g': gflags |= F_NUM; break;
			case 'h': gflags |= F_HUMAN; break;
			case 'r': gflags |= F_REV; break;
			case 'u': f_unique = 1; break;
			case 'c': f_check = 1; break;
			case 's': f_stable = 1; break;
			case 'm': f_merge = 1; break;
			case 'k': case 't': case 'o': {
				const char *v = o[1] ? o + 1 : (i + 1 < argc ? argv[++i] : 0);
				if (!v) usage();
				if (*o == 'k') parse_key(v);
				else if (*o == 'o') outfile = v;
				else {
					if (v[0] == '\\' && v[1] == 't') sep = '\t';
					else if (strlen(v) != 1) { fprintf(stderr, "sort: separator must be one character\n"); return 2; }
					else sep = (unsigned char)v[0];
				}
				o += strlen(o) - 1;
				break;
			}
			default: fprintf(stderr, "sort: unknown option -%c\n", *o); usage();
			}
		}
	}
	/* a key without its own flags uses the global ones (as in POSIX) */
	if (i >= argc) read_file(stdin);
	for (; i < argc; i++) {
		FILE *f = strcmp(argv[i], "-") ? fopen(argv[i], "r") : stdin;
		if (!f) { fprintf(stderr, "sort: %s: %s\n", argv[i], strerror(errno)); return 2; }
		read_file(f);
		if (f != stdin) fclose(f);
	}
	if (f_check) {
		for (k = 1; k < nlines; k++) {
			int r = compare(&lines[k - 1], &lines[k]);
			if (r > 0 || (f_unique && r == 0)) {
				fprintf(stderr, "sort: disorder at line %lu: %s\n", (unsigned long)k + 1, lines[k].s);
				return 1;
			}
		}
		return 0;
	}
	{
		line *tmp = malloc((nlines + 1) * sizeof(line));
		if (!tmp) { fprintf(stderr, "sort: out of memory\n"); return 2; }
		merge_sort(lines, tmp, nlines);
		free(tmp);
	}
	out = outfile ? fopen(outfile, "w") : stdout;   /* after reading: -o may name an input */
	if (!out) { fprintf(stderr, "sort: %s: %s\n", outfile, strerror(errno)); return 2; }
	for (k = 0; k < nlines; k++) {
		if (f_unique && k > 0 && compare(&lines[k - 1], &lines[k]) == 0) continue;
		fwrite(lines[k].s, 1, lines[k].len, out);
		putc('\n', out);
	}
	if (fclose(out) != 0) { fprintf(stderr, "sort: write error\n"); return 2; }
	return 0;
}
