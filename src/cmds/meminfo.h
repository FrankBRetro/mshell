/*
 * MSH tools - Copyright (c) 2027 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * meminfo.h - how much memory there is, from U:\KERN\MEMINFO.  In KB: a long ends at 2 GB
 *
 * SpriNTtoMac has two kinds: what 32-bit programs share (MemTotal, MemFree), and what 64-bit ones may take of the
 * Mac's beside it (NativeTotal, NativeFree).  Everywhere else there is one, and the last two are -1.
 */
#ifndef MEMINFO_H
#define MEMINFO_H
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { long all, left, all64, left64; } memkb;

static __attribute__((unused)) long mem_word(const char *b, const char *word)
{
	const char *p = strstr(b, word);

	return p ? (long)strtoul(p + strlen(word), 0, 10) : -1;
}

/* 0: there is no such file */
static __attribute__((unused)) int mem_kb(memkb *m)
{
	char b[1024];
	int n, f;

	m->all = m->left = m->all64 = m->left64 = -1;
#ifdef __MINT__
	f = open("u:\\kern\\meminfo", O_RDONLY);
#else
	f = open(getenv("MEMINFO") ? getenv("MEMINFO") : "/proc/meminfo", O_RDONLY);
#endif
	if (f < 0) return 0;
	n = (int)read(f, b, sizeof b - 1);
	close(f);
	if (n <= 0) return 0;
	b[n] = 0;
	m->all = mem_word(b, "MemTotal:");
	m->left = mem_word(b, "MemFree:");
	m->all64 = mem_word(b, "NativeTotal:");
	m->left64 = mem_word(b, "NativeFree:");
	if (m->all64 <= 0 || m->left64 < 0) m->all64 = m->left64 = -1;
	return m->all > 0;
}

/* what Mxalloc(-1) says, in KB: more than 2 GB looks like a negative number, and an error is a small one */
static __attribute__((unused)) long mem_piece(long n)
{
	return n < 0 && n > -1000 ? -1 : (long)((unsigned long)n >> 10 & 0x3fffffUL);
}
#endif
