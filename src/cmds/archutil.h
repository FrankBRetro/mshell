/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/* archutil.h - helpers shared by tar, zip/unzip and gzip */
#ifndef ARCHUTIL_H
#define ARCHUTIL_H

#include <ctype.h>
#include <fcntl.h>
#include <time.h>
#include <dirent.h>
#include <utime.h>
#ifdef __MINT__
#include <osbind.h>
#include <mintbind.h>
#endif

/* does the file system holding dir only take 8.3 names (TOS/FAT)? */
static __attribute__((unused)) int fs_is_83(const char *dir)
{
#ifdef __MINT__
	long n = Dpathconf(dir && *dir ? dir : ".", 3);   /* DP_NAMEMAX */
	return n > 0 && n <= 12;
#else
	(void)dir;
	return getenv("MSH_TEST_83") != 0;               /* lets the host build test it */
#endif
}

/* make a single name fit 8.3: "longname.text.c" -> "longname.c" ... */
static __attribute__((unused)) void name_83(const char *in, char *out)
{
	const char *dot = strrchr(in, '.');
	int n = 0, i;
	if (dot == in) dot = 0;                          /* ".profile" */
	for (i = 0; in[i] && (!dot || in + i < dot) && n < 8; i++) {
		char c = in[i];
		if (c == '.' || c == ' ') c = '_';
		out[n++] = c;
	}
	if (n == 0) out[n++] = '_';
	if (dot && dot[1]) {
		out[n++] = '.';
		for (i = 1; dot[i] && i <= 3; i++) out[n++] = dot[i] == ' ' ? '_' : dot[i];
	}
	out[n] = 0;
}

static __attribute__((unused)) int fits_83(const char *s)
{
	const char *dot = strchr(s, '.');
	if (!dot) return strlen(s) <= 8 && !strchr(s, ' ');
	if (strchr(dot + 1, '.')) return 0;
	return dot - s <= 8 && dot > s && strlen(dot + 1) <= 3 && !strchr(s, ' ');
}

/*
 * Turn an archive member name ("a/b/c.txt") into a safe local path:
 * no drive, no leading '/', no ".." components; each component shortened
 * to 8.3 where the file system needs it.  Returns -1 if the name must be
 * skipped (it tries to climb out with ..).  *renamed is set when a name
 * had to be shortened.
 */
static __attribute__((unused)) int safe_path(const char *name, char *out, size_t max, int *renamed)
{
	char comp[256], parent[1024];
	const char *p = name;
	size_t n = 0;
	*renamed = 0;
	if (isalpha((unsigned char)p[0]) && p[1] == ':') p += 2;
	while (*p == '/' || *p == '\\') p++;
	out[0] = 0;
	while (*p) {
		size_t l = 0;
		while (*p && *p != '/' && *p != '\\') { if (l < sizeof comp - 1) comp[l++] = *p; p++; }
		comp[l] = 0;
		while (*p == '/' || *p == '\\') p++;
		if (!l || !strcmp(comp, ".")) continue;
		if (!strcmp(comp, "..")) return -1;
		snprintf(parent, sizeof parent, "%s", n ? out : ".");
		if (fs_is_83(parent) && !fits_83(comp)) {
			char s[16];
			name_83(comp, s);
			strcpy(comp, s);
			*renamed = 1;
		}
		if (n + strlen(comp) + 2 >= max) return -1;
		if (n) out[n++] = '/';
		strcpy(out + n, comp);
		n += strlen(comp);
	}
	return n ? 0 : -1;
}

/* create every directory leading up to path (not path itself) */
static __attribute__((unused)) void make_parents(const char *path)
{
	char buf[1024];
	size_t i;
	snprintf(buf, sizeof buf, "%s", path);
	for (i = 1; buf[i]; i++) {
		if (buf[i] != '/' && buf[i] != '\\') continue;
		if (i == 2 && buf[1] == ':') continue;
		buf[i] = 0;
		mkdir(buf, 0777);
		buf[i] = '/';
	}
}

/* write all of a buffer */
static __attribute__((unused)) int write_full(int fd, const void *buf, long n)
{
	const char *p = buf;
	while (n > 0) {
		long w = write(fd, p, n);
		if (w <= 0) return -1;
		p += w;
		n -= w;
	}
	return 0;
}

/* simple glob match, '/' not special (for member names) */
static __attribute__((unused)) int wild_match(const char *p, const char *s)
{
	for (; *p; p++, s++) {
		if (*p == '*') {
			while (p[1] == '*') p++;
			if (!p[1]) return 1;
			for (; *s; s++) if (wild_match(p + 1, s)) return 1;
			return 0;
		}
		if (!*s) return 0;
		if (*p == '?') continue;
		if (*p == '[') {
			const char *q = p + 1;
			int neg = 0, ok = 0;
			if (*q == '!' || *q == '^') { neg = 1; q++; }
			for (; *q && *q != ']'; q++) {
				if (q[1] == '-' && q[2] && q[2] != ']') { if (*s >= *q && *s <= q[2]) ok = 1; q += 2; }
				else if (*q == *s) ok = 1;
			}
			if (!*q || ok == neg) return 0;
			p = q;
			continue;
		}
		if (*p == '\\' && p[1]) p++;
		if (*p != *s) return 0;
	}
	return !*s;
}

#endif
