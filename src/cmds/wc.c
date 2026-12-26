/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * wc - count lines, words and bytes
 *   wc [-clLmw] [file ...]
 */
#include "common.h"
#include <ctype.h>
#include <fcntl.h>
#include <unistd.h>

typedef struct { unsigned long lines, words, bytes, widest; } counts;

static int f_lines, f_words, f_bytes, f_widest;
static char buf[8192];

static int count(int fd, counts *c)
{
	unsigned long width = 0;
	int n, i, inside = 0;

	memset(c, 0, sizeof *c);
	while ((n = read(fd, buf, sizeof buf)) > 0) {
		c->bytes += n;
		for (i = 0; i < n; i++) {
			unsigned char ch = buf[i];
			if (ch == '\n') c->lines++;
			if (ch == '\n' || ch == '\r' || ch == '\f') {
				if (width > c->widest) c->widest = width;
				width = 0;
			} else if (ch == '\t') width = (width | 7) + 1;
			else if (ch >= ' ') width++;
			if (ch == ' ' || (ch >= '\t' && ch <= '\r')) inside = 0;
			else if (!inside) { inside = 1; c->words++; }
		}
	}
	if (width > c->widest) c->widest = width;
	return n < 0 ? -1 : 0;
}

static void show(const counts *c, const char *name, int alone)
{
	const char *f = alone ? "%lu" : "%7lu";       /* one number needs no columns */
	int any = 0;

	if (f_lines)  { printf(f, c->lines); any = 1; }
	if (f_words)  { if (any) putchar(' '); printf(f, c->words); any = 1; }
	if (f_bytes)  { if (any) putchar(' '); printf(f, c->bytes); any = 1; }
	if (f_widest) { if (any) putchar(' '); printf(f, c->widest); }
	if (name) printf(" %s", name);
	putchar('\n');
}

int main(int argc, char **argv)
{
	counts c, total;
	int i, files, bad = 0, alone;

	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	memset(&total, 0, sizeof total);
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'l': f_lines = 1; break;
			case 'w': f_words = 1; break;
			case 'c': case 'm': f_bytes = 1; break;    /* a character is a byte here */
			case 'L': f_widest = 1; break;
			default:
				fprintf(stderr, "usage: wc [-clLmw] [file ...]\n");
				return 1;
			}
		}
	}
	if (!f_lines && !f_words && !f_bytes && !f_widest) f_lines = f_words = f_bytes = 1;
	files = argc - i;
	alone = files < 2 && f_lines + f_words + f_bytes + f_widest == 1;
	if (!files) {
		if (count(0, &c) < 0) { fprintf(stderr, "wc: %s\n", strerror(errno)); return 1; }
		show(&c, 0, alone);
	}
	for (; i < argc; i++) {
		int fd = strcmp(argv[i], "-") ? open(argv[i], O_RDONLY) : 0;
		int r = fd < 0 ? -1 : count(fd, &c);

		if (r < 0) {
			fprintf(stderr, "wc: %s: %s\n", argv[i], strerror(errno));
			bad = 1;
		}
		if (fd > 0) close(fd);
		if (r < 0) continue;
		show(&c, argv[i], alone);
		total.lines += c.lines;
		total.words += c.words;
		total.bytes += c.bytes;
		if (c.widest > total.widest) total.widest = c.widest;
	}
	if (files > 1) show(&total, "total", 0);
	if (fflush(stdout) != 0) { fprintf(stderr, "wc: write error\n"); return 1; }
	return bad;
}
