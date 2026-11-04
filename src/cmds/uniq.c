/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * uniq - report or omit repeated lines
 *   uniq [-cdDiu] [-f fields] [-s chars] [-w chars] [input [output]]
 */
#include "common.h"
#include <ctype.h>

static int f_count, f_dup, f_alldup, f_icase, f_uniq;
static int skip_fields, skip_chars, check_chars = -1;

static const char *key_of(const char *s, size_t *len)
{
	const char *p = s;
	int f;
	for (f = 0; f < skip_fields; f++) {
		while (*p && isblank((unsigned char)*p)) p++;
		while (*p && !isblank((unsigned char)*p)) p++;
	}
	for (f = 0; f < skip_chars && *p; f++) p++;
	*len = strlen(p);
	if (check_chars >= 0 && *len > (size_t)check_chars) *len = check_chars;
	return p;
}

static int same(const char *a, const char *b)
{
	size_t la, lb;
	const char *ka = key_of(a, &la), *kb = key_of(b, &lb);
	if (la != lb) return 0;
	return f_icase ? !strncasecmp(ka, kb, la) : !strncmp(ka, kb, la);
}

static char *get_line(FILE *f)
{
	size_t cap = 128, n = 0;
	char *s = malloc(cap);
	int c;
	if (!s) exit(2);
	while ((c = getc(f)) != EOF && c != '\n') {
		if (n + 2 > cap) { s = realloc(s, cap *= 2); if (!s) exit(2); }
		s[n++] = (char)c;
	}
	if (c == EOF && n == 0) { free(s); return 0; }
	if (n && s[n - 1] == '\r') n--;
	s[n] = 0;
	return s;
}

int main(int argc, char **argv)
{
	FILE *in = stdin, *out = stdout;
	char *prev = 0, *cur, **group = 0;
	long count = 0;
	int i, ngroup = 0, capgroup = 0;

	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'c': f_count = 1; break;
			case 'd': f_dup = 1; break;
			case 'D': f_alldup = 1; break;
			case 'i': f_icase = 1; break;
			case 'u': f_uniq = 1; break;
			case 'f': case 's': case 'w': {
				const char *v = o[1] ? o + 1 : (i + 1 < argc ? argv[++i] : 0);
				if (!v) goto usage;
				if (*o == 'f') skip_fields = atoi(v);
				else if (*o == 's') skip_chars = atoi(v);
				else check_chars = atoi(v);
				o += strlen(o) - 1;
				break;
			}
			default: goto usage;
			}
		}
	}
	if (i < argc && strcmp(argv[i], "-")) {
		in = fopen(argv[i], "r");
		if (!in) { fprintf(stderr, "uniq: %s: %s\n", argv[i], strerror(errno)); return 1; }
	}
	if (i < argc) i++;
	if (i < argc) {
		out = fopen(argv[i], "w");
		if (!out) { fprintf(stderr, "uniq: %s: %s\n", argv[i], strerror(errno)); return 1; }
	}

	for (;;) {
		cur = get_line(in);
		if (prev && cur && same(prev, cur)) {
			count++;
			if (f_alldup) {
				if (ngroup == capgroup) { capgroup = capgroup ? capgroup * 2 : 16; group = realloc(group, capgroup * sizeof(char *)); }
				group[ngroup++] = cur;
			} else free(cur);
			continue;
		}
		if (prev) {
			int show = (!f_dup && !f_uniq && !f_alldup) || (f_dup && count > 1) || (f_uniq && count == 1) ||
			           (f_alldup && count > 1);
			if (show) {
				if (f_alldup) {
					int k;
					fprintf(out, "%s\n", prev);
					for (k = 0; k < ngroup; k++) fprintf(out, "%s\n", group[k]);
				} else if (f_count) fprintf(out, "%7ld %s\n", count, prev);
				else fprintf(out, "%s\n", prev);
			}
			{
				int k;
				for (k = 0; k < ngroup; k++) free(group[k]);
				ngroup = 0;
			}
			free(prev);
		}
		if (!cur) break;
		prev = cur;
		count = 1;
	}
	if (fclose(out) != 0) { fprintf(stderr, "uniq: write error\n"); return 1; }
	return 0;
usage:
	fprintf(stderr, "usage: uniq [-cdDiu] [-f fields] [-s chars] [-w chars] [input [output]]\n");
	return 1;
}
