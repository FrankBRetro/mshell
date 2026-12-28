/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * hexdump - show a file in hexadecimal and ASCII
 *   hexdump [-C] [-s skip] [-n length] [file...]
 *
 * Always in the layout of -C.  Numbers may be 0x hexadecimal.
 */
#define CMD_STACK 16384L
#include "common.h"
#include <fcntl.h>

static long at;

static void dump(int fd, long skip, long len)
{
	unsigned char buf[16], last[16];
	int n, k, i, same = 0, star = 0;

	if (skip > 0 && lseek(fd, skip, SEEK_SET) < 0)
		for (at = 0; at < skip && read(fd, buf, 1) == 1; ) at++;
	at = skip;
	while (len) {
		for (n = 0; n < 16 && (len < 0 || n < len) && (k = read(fd, buf + n, len >= 0 && len < 16 - n ? len : 16 - n)) > 0; ) n += k;
		if (!n) break;
		if (len > 0) len -= n;
		if (n == 16 && same && !memcmp(buf, last, 16)) {
			if (!star) puts("*");
			star = 1;
		} else {
			printf("%08lx ", at);
			for (i = 0; i < 16; i++) {
				if (i == 8) putchar(' ');
				if (i < n) printf(" %02x", buf[i]); else fputs("   ", stdout);
			}
			fputs("  |", stdout);
			for (i = 0; i < n; i++) putchar(buf[i] >= 32 && buf[i] < 127 ? buf[i] : '.');
			puts("|");
			star = 0;
		}
		memcpy(last, buf, 16);
		same = 1;
		at += n;
		if (n < 16) break;
	}
	printf("%08lx\n", at);
}

int main(int argc, char **argv)
{
	long skip = 0, len = -1;
	int i, fd, err = 0;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "-C")) continue;
		if (!strcmp(argv[i], "-s") && i + 1 < argc) skip = strtol(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "-n") && i + 1 < argc) len = strtol(argv[++i], 0, 0);
		else { fprintf(stderr, "usage: hexdump [-C] [-s skip] [-n length] [file...]\n"); return 2; }
	}
	if (i >= argc) dump(0, skip, len);
	for (; i < argc; i++) {
		fd = open(argv[i], O_RDONLY);
		if (fd < 0) { fflush(stdout); fprintf(stderr, "hexdump: %s: %s\n", argv[i], strerror(errno)); err = 1; continue; }
		dump(fd, skip, len);
		close(fd);
	}
	return err;
}
