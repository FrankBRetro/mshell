/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cut - print selected parts of lines
 *   cut -b list [-n] [file...]
 *   cut -c list [file...]
 *   cut -f list [-d delim] [-s] [--output-delimiter=str] [file...]
 *
 * list: comma-separated numbers and ranges, e.g. 1,3-5,7-  (-3 = 1-3)
 */
#include "common.h"

#define MAXPOS 4096

static unsigned char sel[MAXPOS + 2];   /* sel[n] = position n selected */
static int open_end;                     /* "N-": everything from N on */
static int mode;                         /* 'b', 'c', 'f' */
static int delim = '\t', f_only_delim, f_complement;
static const char *outdelim;

static int selected(int n)
{
	int s;
	if (n <= 0) return 0;
	s = n > MAXPOS ? (open_end && n >= open_end) : (sel[n] || (open_end && n >= open_end));
	return f_complement ? !s : s;
}

static void parse_list(const char *s)
{
	while (*s) {
		int a = 0, b = 0;
		char *e;
		if (*s == '-') { a = 1; s++; b = (int)strtol(s, &e, 10); if (e == s) goto bad; s = e; }
		else {
			a = (int)strtol(s, &e, 10);
			if (e == s || a < 1) goto bad;
			s = e;
			if (*s == '-') {
				s++;
				if (*s == ',' || !*s) b = -1;
				else { b = (int)strtol(s, &e, 10); if (e == s) goto bad; s = e; }
			} else b = a;
		}
		if (b == -1) { if (!open_end || a < open_end) open_end = a; }
		else {
			int k;
			if (b < a) goto bad;
			for (k = a; k <= b && k <= MAXPOS; k++) sel[k] = 1;
		}
		if (*s == ',') s++;
		else if (*s) goto bad;
	}
	return;
bad:
	fprintf(stderr, "cut: invalid list\n");
	exit(1);
}

static void cut_line(const char *s, size_t len, FILE *out)
{
	if (mode == 'b' || mode == 'c') {
		size_t i;
		for (i = 0; i < len; i++) if (selected((int)i + 1)) putc(s[i], out);
		putc('\n', out);
		return;
	}
	{
		const char *p = s, *end = s + len;
		int f = 1, first = 1;
		if (!memchr(s, delim, len)) {
			if (!f_only_delim) { fwrite(s, 1, len, out); putc('\n', out); }
			return;
		}
		while (p <= end) {
			const char *q = memchr(p, delim, end - p);
			if (!q) q = end;
			if (selected(f)) {
				if (!first) {
					if (outdelim) fputs(outdelim, out);
					else putc(delim, out);
				}
				fwrite(p, 1, q - p, out);
				first = 0;
			}
			f++;
			p = q + 1;
		}
		putc('\n', out);
	}
}

static void cut_file(FILE *f)
{
	char *buf = 0;
	size_t cap = 0, n;
	int c;
	for (;;) {
		n = 0;
		while ((c = getc(f)) != EOF && c != '\n') {
			if (n + 2 > cap) { cap = cap ? cap * 2 : 256; buf = realloc(buf, cap); if (!buf) exit(1); }
			buf[n++] = (char)c;
		}
		if (c == EOF && n == 0) break;
		if (n && buf[n - 1] == '\r') n--;
		cut_line(buf ? buf : "", n, stdout);
		if (c == EOF) break;
	}
	free(buf);
}

int main(int argc, char **argv)
{
	int i, r = 0;
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (!strncmp(argv[i], "--output-delimiter=", 19)) { outdelim = argv[i] + 19; continue; }
		if (!strcmp(argv[i], "--complement")) { f_complement = 1; continue; }
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'b': case 'c': case 'f': case 'd': {
				const char *v = o[1] ? o + 1 : (i + 1 < argc ? argv[++i] : 0);
				if (!v) goto usage;
				if (*o == 'd') {
					if (strlen(v) != 1) { fprintf(stderr, "cut: the delimiter must be one character\n"); return 1; }
					delim = (unsigned char)v[0];
				} else {
					if (mode) { fprintf(stderr, "cut: only one of -b, -c, -f\n"); return 1; }
					mode = *o;
					parse_list(v);
				}
				o += strlen(o) - 1;
				break;
			}
			case 's': f_only_delim = 1; break;
			case 'n': break;
			default: goto usage;
			}
		}
	}
	if (!mode) goto usage;
	if (i >= argc) cut_file(stdin);
	for (; i < argc; i++) {
		FILE *f = strcmp(argv[i], "-") ? fopen(argv[i], "r") : stdin;
		if (!f) { fprintf(stderr, "cut: %s: %s\n", argv[i], strerror(errno)); r = 1; continue; }
		cut_file(f);
		if (f != stdin) fclose(f);
	}
	return r;
usage:
	fprintf(stderr, "usage: cut -b list | -c list | -f list [-d delim] [-s] [file...]\n");
	return 1;
}
