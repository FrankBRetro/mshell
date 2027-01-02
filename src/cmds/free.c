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
 * SpriNTtoMac has memory for 64-bit programs beside that of the 32-bit ones: then
 * there is a line for each.
 */
#include "common.h"
#include "procinfo.h"

static int shift = 10;

#ifndef HOST_KERNEL
static void put(long n)
#else /* HOST_KERNEL */
static void put(long kb)
#endif /* HOST_KERNEL */
{
#ifndef HOST_KERNEL
	if (n < 0) printf("%11s", "-");
	else printf("%11lu", (unsigned long)n >> shift);
#else /* HOST_KERNEL */
	char b[24];
	unsigned long n = (unsigned long)kb;

	if (kb < 0) { printf("%11s", "-"); return; }
	if (shift) { printf("%11lu", shift == 20 ? n >> 10 : n); return; }
	/* bytes, of which there may be more than a long has: in two parts */
	{
		unsigned long low = n % 1000000UL * 1024, high = n / 1000000UL * 1024 + low / 1000000UL;

		if (high) sprintf(b, "%lu%06lu", high, low % 1000000UL);
		else sprintf(b, "%lu", low);
	}
	printf("%11s", b);
}

static void line(const char *name, long all, long left)
{
	fputs(name, stdout);
	put(all); put(left >= 0 ? all - left : -1); put(left);
	putchar('\n');
#endif /* HOST_KERNEL */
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
#ifndef HOST_KERNEL
	if (si.mem_total > 0) {
		fputs("Memory:  ", stdout);
		put(si.mem_total); put(si.mem_free >= 0 ? si.mem_total - si.mem_free : -1); put(si.mem_free);
		putchar('\n');
	}
#else /* HOST_KERNEL */
	if (si.mem_total > 0) line(si.total64 > 0 ? "32-bit:  " : "Memory:  ", si.mem_total, si.mem_free);
	if (si.total64 > 0) line("64-bit:  ", si.total64, si.free64);
#endif /* HOST_KERNEL */
	fputs("Largest: ", stdout);
	printf("%22s", "ST RAM"); put(si.st_free); putchar('\n');
	if (si.alt_free > 0) { printf("%31s", "fast RAM"); put(si.alt_free); putchar('\n'); }
	return 0;
}
