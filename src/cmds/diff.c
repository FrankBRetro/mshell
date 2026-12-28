/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * diff - the lines in which two texts differ
 *   diff [-u] [-q] [-b] file1 file2
 *
 * Myers's method ("An O(ND) Difference Algorithm", 1986) in its version that needs
 * memory only for the lines: two paths, one from each end, meet in the middle.
 */
#define CMD_STACK 32768L
#include "common.h"
#include <time.h>

typedef struct { const char *s; long len; unsigned long hash; } LINE;
typedef struct { char *text; LINE *line; char *mark; long n; int no_end; const char *name; } TEXT;

static TEXT A, B;
static int blanks;
static long *fwd, *bwd;         /* the furthest line of A on each diagonal, from the start and from the end */

static int blank(int c) { return c == ' ' || c == '\t' || c == '\r'; }

static int same(long a, long b)
{
	const LINE *x = &A.line[a], *y = &B.line[b];
	long i = 0, j = 0;

	if (x->hash != y->hash) return 0;
	if (!blanks) return x->len == y->len && !memcmp(x->s, y->s, x->len);
	for (;;) {              /* any blanks are like one, and those at the end like none */
		int bi = i < x->len && blank(x->s[i]), bj = j < y->len && blank(y->s[j]);
		while (i < x->len && blank(x->s[i])) i++;
		while (j < y->len && blank(y->s[j])) j++;
		if (i == x->len || j == y->len) return i == x->len && j == y->len;
		if (bi != bj || x->s[i] != y->s[j]) return 0;
		i++; j++;
	}
}

static int load(TEXT *t, const char *name)
{
	long cap = 8192, len = 0, got, i, from;
	FILE *f = strcmp(name, "-") ? fopen(name, "rb") : stdin;
	char *p;

	t->name = name;
	if (!f) { fprintf(stderr, "diff: %s: %s\n", name, strerror(errno)); return 0; }
	if (f != stdin && fseek(f, 0, SEEK_END) == 0) { cap = ftell(f) + 2; fseek(f, 0, SEEK_SET); }
	t->text = malloc(cap);
	while (t->text && (got = fread(t->text + len, 1, cap - len, f)) > 0) {
		len += got;
		if (len < cap) continue;
		p = realloc(t->text, cap * 2);
		if (!p) free(t->text);
		t->text = p; cap *= 2;
	}
	if (f != stdin) fclose(f);
	if (!t->text) goto full;
	for (i = t->n = 0; i < len; i++) if (t->text[i] == '\n') t->n++;
	if (len && t->text[len - 1] != '\n') { t->n++; t->no_end = 1; }
	t->line = malloc((t->n + 1) * sizeof(LINE));
	t->mark = calloc(t->n + 2, 1);
	if (!t->line || !t->mark) goto full;
	for (i = from = got = 0; from < len; got++) {
		LINE *l = &t->line[got];
		unsigned long h = 0;
		int c, gap = 0;
		for (i = from; i < len && t->text[i] != '\n'; i++) {
			c = (unsigned char)t->text[i];
			if (blanks) {
				if (blank(c)) { gap = 1; continue; }
				if (gap) { h = (h << 5) + h + ' '; gap = 0; }
			}
			h = (h << 5) + h + c;
		}
		l->s = t->text + from; l->len = i - from; l->hash = h;
		from = i + 1;
	}
	return 1;
full:
	fprintf(stderr, "diff: %s: not enough memory\n", name);
	return 0;
}

/* marks the lines a..ae of A and b..be of B that the other one doesn't have */
static void compare(long a, long ae, long b, long be)
{
	for (;;) {
		long d, k, x, y, delta, mx = 0, my = 0;

		while (a < ae && b < be && same(a, b)) { a++; b++; }
		while (a < ae && b < be && same(ae - 1, be - 1)) { ae--; be--; }
		if (a == ae) { while (b < be) B.mark[b++] = 1; return; }
		if (b == be) { while (a < ae) A.mark[a++] = 1; return; }

		/* diagonal k is x - y; the arrays have room for -(lines of B) - 1 to lines of A + 1 */
		delta = ae - be;
		fwd[a - b + 1] = a;
		bwd[delta - 1] = ae;
		for (d = 0; ; d++) {
			for (k = d; k >= -d; k -= 2) {
				long g = a - b + k;
				if (g < a - be || g > ae - b) continue;
				if (k == -d || (k != d && fwd[g - 1] < fwd[g + 1])) x = fwd[g + 1];
				else x = fwd[g - 1] + 1;
				if (x > ae) x = ae;
				y = x - g;
				while (x < ae && y < be && x >= a && y >= b && same(x, y)) { x++; y++; }
				fwd[g] = x;
				if (((ae - a - be + b) & 1) && g >= delta - (d - 1) && g <= delta + (d - 1) && bwd[g] <= x) { mx = x; my = y; goto met; }
			}
			for (k = d; k >= -d; k -= 2) {
				long g = delta + k;
				if (g < a - be || g > ae - b) continue;
				if (k == d || (k != -d && bwd[g - 1] < bwd[g + 1])) x = bwd[g - 1];
				else x = bwd[g + 1] - 1;
				if (x < a) x = a;
				y = x - g;
				while (x > a && y > b && x <= ae && y <= be && same(x - 1, y - 1)) { x--; y--; }
				bwd[g] = x;
				if (!((ae - a - be + b) & 1) && g >= a - b - d && g <= a - b + d && fwd[g] >= x) { mx = x; my = y; goto met; }
			}
		}
met:
		if ((mx == a && my == b) || (mx == ae && my == be)) {   /* no progress: one line by itself */
			A.mark[a++] = 1;
			continue;
		}
		compare(a, mx, b, my);
		a = mx; b = my;
	}
}

static void lines(TEXT *t, long from, long to, const char *pre)
{
	for (; from < to; from++) {
		fputs(pre, stdout);
		fwrite(t->line[from].s, 1, t->line[from].len, stdout);
		putchar('\n');
		if (from == t->n - 1 && t->no_end) puts("\\ No newline at end of file");
	}
}

static void range(long from, long to)
{
	if (to - from == 1) printf("%ld", from + 1);
	else if (to == from) printf("%ld", from);
	else printf("%ld,%ld", from + 1, to);
}

static void normal(void)
{
	long a = 0, b = 0, a1, b1;

	while (a < A.n || b < B.n) {
		if (!(a < A.n && A.mark[a]) && !(b < B.n && B.mark[b])) { a++; b++; continue; }
		for (a1 = a; a1 < A.n && A.mark[a1]; ) a1++;
		for (b1 = b; b1 < B.n && B.mark[b1]; ) b1++;
		range(a, a1);
		putchar(a1 == a ? 'a' : b1 == b ? 'd' : 'c');
		range(b, b1);
		putchar('\n');
		lines(&A, a, a1, "< ");
		if (a1 > a && b1 > b) puts("---");
		lines(&B, b, b1, "> ");
		a = a1; b = b1;
	}
}

static void head_of(const char *sign, const char *name)
{
	struct stat st;
	char when[32] = "";
	struct tm *tm;

	if (stat(name, &st) == 0 && (tm = localtime(&st.st_mtime)) != 0) strftime(when, sizeof when, "\t%Y-%m-%d %H:%M:%S", tm);
	printf("%s %s%s\n", sign, name, when);
}

static void unified(void)
{
	long a = 0, b = 0, from_a, from_b, x, y, end_a, end_b, quiet;

	head_of("---", A.name);
	head_of("+++", B.name);
	for (;;) {
		while (a < A.n && b < B.n && !A.mark[a] && !B.mark[b]) { a++; b++; }
		if (a >= A.n && b >= B.n) break;
		if (!(a < A.n && A.mark[a]) && !(b < B.n && B.mark[b])) break;
		x = a < 3 ? a : 3;
		if (x > b) x = b;
		from_a = a - x; from_b = b - x;
		x = end_a = a; y = end_b = b; quiet = 0;
		while (x < A.n || y < B.n) {            /* how far it goes: until 7 lines are the same */
			if (x < A.n && A.mark[x]) { x++; end_a = x; end_b = y; quiet = 0; }
			else if (y < B.n && B.mark[y]) { y++; end_a = x; end_b = y; quiet = 0; }
			else { if (++quiet > 6) break; x++; y++; }
		}
		x = A.n - end_a < 3 ? A.n - end_a : 3;
		if (x > B.n - end_b) x = B.n - end_b;
		end_a += x; end_b += x;
		printf("@@ -%ld,%ld +%ld,%ld @@\n", end_a > from_a ? from_a + 1 : from_a, end_a - from_a,
		       end_b > from_b ? from_b + 1 : from_b, end_b - from_b);
		for (a = from_a, b = from_b; a < end_a || b < end_b; ) {
			if (a < end_a && A.mark[a]) { lines(&A, a, a + 1, "-"); a++; }
			else if (b < end_b && B.mark[b]) { lines(&B, b, b + 1, "+"); b++; }
			else { lines(&A, a, a + 1, " "); a++; b++; }
		}
	}
}

int main(int argc, char **argv)
{
	int i, uni = 0, quiet = 0;
	long k, *room;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *a;
		for (a = argv[i] + 1; *a; a++) {
			if (*a == 'u') uni = 1;
			else if (*a == 'q') quiet = 1;
			else if (*a == 'b') blanks = 1;
			else argc = 0;
		}
	}
	if (argc - i != 2) { fprintf(stderr, "usage: diff [-u] [-q] [-b] file1 file2\n"); return 2; }
	if (!load(&A, argv[i]) || !load(&B, argv[i + 1])) return 2;
	room = malloc((A.n + B.n + 3) * 2 * sizeof(long));
	if (!room) { fprintf(stderr, "diff: not enough memory\n"); return 2; }
	fwd = room + B.n + 1;
	bwd = fwd + A.n + B.n + 3;
	/* a line without an end is another one than the same with an end */
	if (!blanks) {
		if (A.no_end) A.line[A.n - 1].hash ^= 0x5a5a5a5aUL;
		if (B.no_end) B.line[B.n - 1].hash ^= 0x5a5a5a5aUL;
	}
	compare(0, A.n, 0, B.n);
	for (k = 0; k < A.n && !A.mark[k]; ) k++;
	if (k == A.n) {
		for (k = 0; k < B.n && !B.mark[k]; ) k++;
		if (k == B.n) return 0;
	}
	if (quiet) printf("Files %s and %s differ\n", argv[i], argv[i + 1]);
	else if (uni) unified();
	else normal();
	return 1;
}
