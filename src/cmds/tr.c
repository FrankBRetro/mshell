/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * tr - replace, squeeze or delete characters
 *   tr [-c] [-s] set1 set2
 *   tr [-c] [-s] -d set1 [set2]
 *   tr [-c] -s set1
 *
 * Sets: a-z, \r \n \t \\ \101, [:upper:] [:lower:] [:digit:] [:alpha:]
 * [:alnum:] [:space:] [:punct:].  tr -d '\r' makes a Unix text of an Atari one.
 */
#define CMD_STACK 16384L
#include "common.h"
#include <ctype.h>

static int one(const char **p)
{
	const char *s = *p;
	int c = (unsigned char)*s++, n;

	if (c == '\\' && *s) {
		c = (unsigned char)*s++;
		if (c >= '0' && c <= '7') {
			for (c -= '0', n = 1; n < 3 && *s >= '0' && *s <= '7'; n++) c = c * 8 + *s++ - '0';
			c &= 255;
		} else switch (c) {
		case 'n': c = '\n'; break;
		case 'r': c = '\r'; break;
		case 't': c = '\t'; break;
		case 'f': c = '\f'; break;
		case 'b': c = '\b'; break;
		case 'a': c = 7; break;
		}
	}
	*p = s;
	return c;
}

static int is_in(const char *name, int n, int c)
{
	static const char *const names[] = { "upper", "lower", "digit", "alpha", "alnum", "space", "punct" };
	int k;

	for (k = 0; k < 7; k++) if (n == 5 && !strncmp(name, names[k], 5)) break;
	switch (k) {
	case 0: return isupper(c);
	case 1: return islower(c);
	case 2: return isdigit(c);
	case 3: return isalpha(c);
	case 4: return isalnum(c);
	case 5: return isspace(c);
	case 6: return ispunct(c);
	}
	return -1;
}

/* the characters of a set into out[], their number, or -1 */
static int expand(const char *s, unsigned char *out, int max)
{
	int n = 0, a, b, c;

	while (*s) {
		const char *end = s[0] == '[' && s[1] == ':' ? strstr(s + 2, ":]") : 0;
		if (end) {
			if (is_in(s + 2, (int)(end - s - 2), 0) < 0) return -1;
			for (c = 0; c < 128 && n < max; c++) if (is_in(s + 2, (int)(end - s - 2), c)) out[n++] = (unsigned char)c;
			s = end + 2;
			continue;
		}
		a = b = one(&s);
		if (s[0] == '-' && s[1]) { s++; b = one(&s); }
		if (b < a) return -1;
		for (c = a; c <= b && n < max; c++) out[n++] = (unsigned char)c;
	}
	return n;
}

int main(int argc, char **argv)
{
	static unsigned char s1[512], s2[512], map[256], in1[256], in2[256], buf[4096];
	int i, k, del = 0, squeeze = 0, not = 0, n1, n2 = 0, last = -1;
	long got, j, o;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *a = argv[i] + 1;
		if (!strcmp(a, "-")) { i++; break; }
		for (; *a; a++) {
			if (*a == 'd') del = 1;
			else if (*a == 's') squeeze = 1;
			else if (*a == 'c' || *a == 'C') not = 1;
			else goto usage;
		}
	}
	k = argc - i;
	if (k < 1 || k > 2 || (k == 1 && !del && !squeeze) || (del && !squeeze && k != 1) || (del && squeeze && k != 2)) goto usage;
	n1 = expand(argv[i], s1, sizeof s1);
	if (k == 2) n2 = expand(argv[i + 1], s2, sizeof s2);
	if (n1 < 1 || n2 < 0 || (k == 2 && !n2)) { fprintf(stderr, "tr: bad set\n"); return 2; }
	for (j = 0; j < n1; j++) in1[s1[j]] = 1;
	if (not) {
		for (n1 = 0, j = 0; j < 256; j++) if ((in1[j] = !in1[j])) s1[n1++] = (unsigned char)j;
	}
	for (j = 0; j < 256; j++) map[j] = (unsigned char)j;
	if (k == 2) {
		for (j = 0; j < n2; j++) in2[s2[j]] = 1;
		if (!del) for (j = 0; j < n1; j++) map[s1[j]] = s2[j < n2 ? j : n2 - 1];
	} else memcpy(in2, in1, sizeof in2);

	while ((got = read(0, buf, sizeof buf)) > 0) {
		for (j = o = 0; j < got; j++) {
			int c = buf[j];
			if (del && in1[c]) continue;
			c = map[c];
			if (squeeze && c == last && in2[c]) continue;
			buf[o++] = (unsigned char)(last = c);
		}
		fwrite(buf, 1, o, stdout);
	}
	return 0;
usage:
	fprintf(stderr, "usage: tr [-c] [-s] set1 set2 | tr [-c] -d set1 | tr [-c] -s set1\n");
	return 2;
}
