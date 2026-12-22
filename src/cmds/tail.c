/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * tail - the last part of files
 *   tail [-n N | -N | -n +N | +N] [-c N | -c +N] [-f] [-q | -v] [file...]
 *
 * Lines are counted backwards from the end of a file by reading blocks
 * from the end, so a big file is not read through; a pipe is read
 * through, keeping the last N lines.  -f keeps reading what is added.
 */
#include "common.h"
#include <fcntl.h>
#include <signal.h>

static long count = 10;
static int from_start, bytes, follow, headers = -1;
static volatile int stop;

static void on_int(int sig) { (void)sig; stop = 1; }

static void copy_out(int fd)
{
	char buf[4096];
	long n;
	while ((n = read(fd, buf, sizeof buf)) > 0) fwrite(buf, 1, n, stdout);
}

/* skip the first count-1 lines (or count-1 bytes) and copy the rest */
static void tail_from_start(int fd)
{
	char buf[4096];
	long n, skip = count > 0 ? count - 1 : 0, i;
	while (skip > 0 && (n = read(fd, buf, sizeof buf)) > 0) {
		for (i = 0; i < n && skip > 0; i++)
			if (bytes || buf[i] == '\n') skip--;
		if (skip == 0 && i < n) fwrite(buf + i, 1, n - i, stdout);
	}
	copy_out(fd);
}

/* a seekable file: find the start of the last count lines from the end */
static int tail_seek(int fd)
{
	char buf[4096];
	off_t end = lseek(fd, 0, SEEK_END), pos = end, start = 0;
	long lines = 0;
	if (end < 0) return -1;
	if (bytes) {
		start = end > count ? end - count : 0;
	} else {
		int first = 1;
		while (pos > 0) {
			long n = pos > (off_t)sizeof buf ? (long)sizeof buf : (long)pos, i;
			pos -= n;
			if (lseek(fd, pos, SEEK_SET) < 0 || read(fd, buf, n) != n) return -1;
			for (i = n - 1; i >= 0; i--) {
				if (buf[i] != '\n') continue;
				if (first && pos + i == end - 1) { first = 0; continue; }  /* the last line's own newline */
				first = 0;
				if (++lines >= count) { start = pos + i + 1; goto found; }
			}
		}
		start = 0;
	}
found:
	if (lseek(fd, start, SEEK_SET) < 0) return -1;
	copy_out(fd);
	return 0;
}

/* a pipe: keep the last count lines (or bytes) in a ring */
static void tail_stream(int fd)
{
	char buf[4096];
	long n, i;
	if (bytes) {
		char *ring = malloc(count + 1);
		long have = 0, at = 0;
		if (!ring) { perror("tail"); exit(1); }
		while ((n = read(fd, buf, sizeof buf)) > 0)
			for (i = 0; i < n; i++) { ring[at] = buf[i]; at = (at + 1) % (count ? count : 1); if (have < count) have++; }
		for (i = 0; i < have; i++) putchar(ring[(at - have + i + count * 2) % (count ? count : 1)]);
		free(ring);
		return;
	}
	{
		/* count + 1 slots: the last count lines and the one being read */
		long S = count + 1, cur = 0, filled = 0, total, first, k;
		char **line = calloc(S, sizeof(char *));
		long *len = calloc(S, sizeof(long)), *cap = calloc(S, sizeof(long));
		if (!line || !len || !cap) { perror("tail"); exit(1); }
		if (count == 0) { while (read(fd, buf, sizeof buf) > 0) ; return; }
		while ((n = read(fd, buf, sizeof buf)) > 0) {
			for (i = 0; i < n; i++) {
				if (len[cur] + 1 > cap[cur]) {
					long nc = cap[cur] ? cap[cur] * 2 : 128;
					char *p = realloc(line[cur], nc);
					if (!p) { perror("tail"); exit(1); }
					line[cur] = p; cap[cur] = nc;
				}
				line[cur][len[cur]++] = buf[i];
				if (buf[i] == '\n') {
					cur = (cur + 1) % S;
					len[cur] = 0;
					if (filled < count) filled++;
				}
			}
		}
		/* a last line without a newline counts as a line too */
		if (len[cur] > 0) { total = filled + 1 > count ? count : filled + 1; first = (cur - total + 1 + S) % S; }
		else { total = filled; first = (cur - total + S) % S; }
		for (k = 0; k < total; k++) {
			long j = (first + k) % S;
			fwrite(line[j], 1, len[j], stdout);
		}
	}
}

/* -f: keep printing what is added to the file, until ^C */
static void follow_fd(int fd)
{
	char buf[4096];
	long n;
	signal(SIGINT, on_int);
	while (!stop) {
		n = read(fd, buf, sizeof buf);
		if (n > 0) { fwrite(buf, 1, n, stdout); fflush(stdout); continue; }
		sleep(1);
	}
}

static void usage(void)
{
	fprintf(stderr, "usage: tail [-n N | -N | +N] [-c N] [-f] [-q | -v] [file...]\n");
	exit(2);
}

/* "N", "+N" or "-N" for -n and -c */
static void set_count(const char *s)
{
	char *e;
	if (*s == '+') { from_start = 1; s++; }
	else if (*s == '-') s++;
	count = strtol(s, &e, 10);
	if (e == s || *e || count < 0) usage();
}

static int do_file(const char *name, int show, int first)
{
	int fd = name ? open(name, O_RDONLY) : 0;
	if (fd < 0) { fprintf(stderr, "tail: %s: %s\n", name, strerror(errno)); return 1; }
	if (show) printf("%s==> %s <==\n", first ? "" : "\n", name ? name : "standard input");
	if (from_start) tail_from_start(fd);
	else if (tail_seek(fd) < 0) tail_stream(fd);
	fflush(stdout);
	if (follow) follow_fd(fd);
	if (fd) close(fd);
	return 0;
}

int main(int argc, char **argv)
{
	int i, rc = 0, nfiles;

	fix_dev_args(argc, argv);
	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "--")) { i++; break; }
		if (!strcmp(a, "--help")) usage();
		if (a[0] == '+' && a[1] >= '0' && a[1] <= '9') { set_count(a); continue; }
		if (a[0] != '-' || !a[1]) break;
		if (a[1] >= '0' && a[1] <= '9') { set_count(a); continue; }   /* -20 */
		for (a++; *a; a++) {
			switch (*a) {
			case 'n': case 'c':
				bytes = *a == 'c';
				if (a[1]) { set_count(a + 1); a += strlen(a) - 1; }
				else if (++i < argc) set_count(argv[i]);
				else usage();
				break;
			case 'f': follow = 1; break;
			case 'q': headers = 0; break;
			case 'v': headers = 1; break;
			default: fprintf(stderr, "tail: unknown option -%c\n", *a); usage();
			}
		}
	}
	nfiles = argc - i;
	if (headers < 0) headers = nfiles > 1;
	if (nfiles > 1) follow = 0;                  /* -f follows one file */
	if (!nfiles) return do_file(0, headers, 1);
	for (; i < argc; i++) rc |= do_file(argv[i], headers, i == argc - nfiles);
	return rc;
}
