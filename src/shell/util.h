/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/* util.h - the shells' small utilities, also used by the commands the
 * shells keep as programs of their own (the C: commands): included once,
 * into one source file */
#ifndef MSH_UTIL_H
#define MSH_UTIL_H

/* ------------------------------------------------------------------ */
/* small utilities                                                     */
/* ------------------------------------------------------------------ */
static void *xmalloc(size_t n)
{
	void *p = malloc(n);
	if (!p) { write(2, "msh: out of memory\n", 19); exit(2); }
	return p;
}

static char *xstrdup(const char *s)
{
	char *p = xmalloc(strlen(s) + 1);
	strcpy(p, s);
	return p;
}

static void put(const char *s) { write(1, s, strlen(s)); }

/* growable string */
typedef struct { char *s; int len, cap; } str;
static void sinit(str *b) { b->cap = 64; b->len = 0; b->s = xmalloc(b->cap); b->s[0] = 0; }
static void sadd(str *b, int c)
{
	if (b->len + 2 > b->cap) {
		char *n = xmalloc(b->cap * 2);
		memcpy(n, b->s, b->len + 1);
		free(b->s);
		b->s = n;
		b->cap *= 2;
	}
	b->s[b->len++] = (char)c;
	b->s[b->len] = 0;
}
static void sadds(str *b, const char *s) { while (*s) sadd(b, *s++); }

/* list of strings */
typedef struct { char **v; int n, cap; } strlist;
static void linit(strlist *l) { l->cap = 16; l->n = 0; l->v = xmalloc(l->cap * sizeof(char *)); l->v[0] = 0; }
static void ladd(strlist *l, char *s)
{
	if (l->n + 2 > l->cap) {
		char **n = xmalloc(l->cap * 2 * sizeof(char *));
		memcpy(n, l->v, l->n * sizeof(char *));
		free(l->v);
		l->v = n;
		l->cap *= 2;
	}
	l->v[l->n++] = s;
	l->v[l->n] = 0;
}
static void lfree(strlist *l)
{
	int i;
	for (i = 0; i < l->n; i++) free(l->v[i]);
	free(l->v);
}

static int lcmp(const void *a, const void *b)
{
	return strcmp(*(char * const *)a, *(char * const *)b);
}

/* ------------------------------------------------------------------ */
/* PATH handling (accepts "a:b", "c:\x;d:\y" and "c:\x,d:\y")          */
/* ------------------------------------------------------------------ */
static int path_next(const char **pp, char *out, int max)
{
	const char *p = *pp, *path_sep;
	int n = 0, semi;
	if (!p || !*p) return 0;
	semi = strchr(p, ';') || strchr(p, ',');
	path_sep = semi ? ";," : ":";
	/* drive letter "c:\" or "c:/" at segment start is not a separator */
	if (!semi && isalpha((unsigned char)p[0]) && p[1] == ':' && (p[2] == '\\' || p[2] == '/')) {
		if (n < max - 2) { out[n++] = p[0]; out[n++] = p[1]; }
		p += 2;
	}
	while (*p && !strchr(path_sep, *p)) { if (n < max - 1) out[n++] = *p; p++; }
	if (*p) p++;
	out[n] = 0;
	if (n == 0) strcpy(out, ".");
	*pp = p;
	return 1;
}

/* "d-mon-y" (the month a word or a number): 1 if s starts so.  (Not
 * sscanf with a %[ scan set: libcmini's sscanf has none.) */
static __attribute__((unused)) int parse_dmy(const char *s, int *d, char *mon, int mmax, int *y)
{
	const char *p = s;
	int n = 0, neg = 0;
	if (!isdigit((unsigned char)*p)) return 0;
	*d = 0;
	while (isdigit((unsigned char)*p)) *d = *d * 10 + (*p++ - '0');
	if (*p++ != '-') return 0;
	while (*p && *p != '-' && n < mmax - 1) mon[n++] = *p++;
	mon[n] = 0;
	if (!n || *p++ != '-') return 0;
	if (*p == '-') { neg = 1; p++; }
	if (!isdigit((unsigned char)*p)) return 0;
	*y = 0;
	while (isdigit((unsigned char)*p)) *y = *y * 10 + (*p++ - '0');
	if (neg) *y = -*y;
	return 1;
}

#endif
