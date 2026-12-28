/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * free - how much memory there is, in KB
 *   free [-b | -k | -m]
 *
 * ST RAM is where the screen, the blitter and the sound work; fast RAM (TT RAM)
 * is only the processor's.  "Largest" is the largest piece: what a program can get.
 */
#include "common.h"
#include "procinfo.h"

static int shift = 10;

static void put(long n)
{
	if (n < 0) printf("%11s", "-");
	else printf("%11lu", (unsigned long)n >> shift);
}

int main(int argc, char **argv)
{
	sysinfo_t si;

	if (argc > 1) {
		if (argc == 2 && !strcmp(argv[1], "-b")) shift = 0;
		else if (argc == 2 && !strcmp(argv[1], "-m")) shift = 20;
		else if (argc != 2 || strcmp(argv[1], "-k")) { fprintf(stderr, "usage: free [-b | -k | -m]\n"); return 2; }
	}
	sys_info(&si);
	printf("%-9s%11s%11s%11s\n", shift == 0 ? "bytes" : shift == 10 ? "KB" : "MB", "total", "used", "free");
	if (si.mem_total > 0) {
		fputs("Memory:  ", stdout);
		put(si.mem_total); put(si.mem_free >= 0 ? si.mem_total - si.mem_free : -1); put(si.mem_free);
		putchar('\n');
	}
	fputs("Largest: ", stdout);
	printf("%22s", "ST RAM"); put(si.st_free); putchar('\n');
	if (si.alt_free > 0) { printf("%31s", "fast RAM"); put(si.alt_free); putchar('\n'); }
	return 0;
}
