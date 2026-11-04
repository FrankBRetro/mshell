/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * cat - concatenate and print files
 *   cat [-bnsvET] [file...]      ("-" means standard input)
 */
#include "common.h"
#include <fcntl.h>

static int f_num, f_nonblank, f_squeeze, f_vis, f_ends, f_tabs;
static long lineno;
static int at_bol = 1, blank_run;

static void show(int c)
{
	if (f_vis) {
		if (c >= 128) { putchar('M'); putchar('-'); c -= 128; }
		if (c < 32 && c != '\n' && !(c == '\t' && !f_tabs)) { putchar('^'); putchar(c + 64); return; }
		if (c == 127) { putchar('^'); putchar('?'); return; }
	}
	if (c == '\t' && f_tabs) { putchar('^'); putchar('I'); return; }
	putchar(c);
}

static int cat_fd(int fd, const char *name)
{
	static unsigned char buf[16384];
	long n, i;
	int plain = !(f_num || f_nonblank || f_squeeze || f_vis || f_ends || f_tabs);

	while ((n = read(fd, buf, sizeof buf)) > 0) {
		if (plain) {
			fflush(stdout);
			if (write(1, buf, n) != n) { perror("cat: write"); return 1; }
			continue;
		}
		for (i = 0; i < n; i++) {
			int c = buf[i];
			if (at_bol) {
				if (c == '\n' || (c == '\r' && i + 1 < n && buf[i + 1] == '\n')) {
					if (f_squeeze && blank_run) { if (c == '\r') i++; continue; }
					blank_run = 1;
				} else blank_run = 0;
				if (f_nonblank ? (c != '\n' && c != '\r') : f_num) printf("%6ld\t", ++lineno);
				at_bol = 0;
			}
			if (c == '\n') {
				if (f_ends) putchar('$');
				putchar('\n');
				at_bol = 1;
			} else if (c == '\r' && i + 1 < n && buf[i + 1] == '\n' && !f_vis) {
				continue;            /* TOS CR LF line ends shown as one */
			} else show(c);
		}
	}
	if (n < 0) { fprintf(stderr, "cat: %s: %s\n", name, strerror(errno)); return 1; }
	return 0;
}

int main(int argc, char **argv)
{
	int i, r = 0, any = 0;
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'n': f_num = 1; break;
			case 'b': f_nonblank = 1; break;
			case 's': f_squeeze = 1; break;
			case 'v': f_vis = 1; break;
			case 'E': f_ends = 1; break;
			case 'T': f_tabs = 1; break;
			case 'A': f_vis = f_ends = f_tabs = 1; break;
			case 'e': f_vis = f_ends = 1; break;
			case 't': f_vis = f_tabs = 1; break;
			default:
				fprintf(stderr, "cat: unknown option -%c\nusage: cat [-bnsvAET] [file...]\n", *o);
				return 2;
			}
		}
	}
	for (; i < argc; i++) {
		int fd;
		any = 1;
		if (!strcmp(argv[i], "-")) { r |= cat_fd(0, "stdin"); continue; }
		fd = open(argv[i], O_RDONLY);
		if (fd < 0) { fprintf(stderr, "cat: %s: %s\n", argv[i], strerror(errno)); r = 1; continue; }
		r |= cat_fd(fd, argv[i]);
		close(fd);
	}
	if (!any) r = cat_fd(0, "stdin");
	fflush(stdout);
	return r;
}
