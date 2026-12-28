/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * sleep - wait
 *   sleep number[smhd]...
 *
 * Seconds, or with a letter behind it minutes, hours or days; 0.5 is half a
 * second.  Several are added up.  The processor is free meanwhile.
 */
#define CMD_STACK 8192L
#include "common.h"

/* s in milliseconds, or -1 */
static long span(const char *s)
{
	long whole = 0, part = 0, digit = 100, unit = 1;
	int any = 0;

	for (; *s >= '0' && *s <= '9'; s++, any = 1)
		if ((whole = whole * 10 + *s - '0') > 2000000L) return -1;
	if (*s == '.')
		for (s++; *s >= '0' && *s <= '9'; s++, any = 1) {
			part += (*s - '0') * digit;
			digit /= 10;
		}
	switch (*s) {
	case 'd': unit *= 24;           /* fall through */
	case 'h': unit *= 60;           /* fall through */
	case 'm': unit *= 60;           /* fall through */
	case 's': s++;
	}
	if (!any || *s || whole > 2000000L / unit) return -1;
	return (whole * 1000 + part) * unit;
}

int main(int argc, char **argv)
{
	long ms, all = 0;
	int i;

	for (i = 1; i < argc; i++) {
		ms = span(argv[i]);
		if (ms < 0 || (all += ms) > 2000000000L) {
			fprintf(stderr, "sleep: %s: not a time (up to 23 days)\n", argv[i]);
			return 1;
		}
	}
	if (argc < 2) {
		fprintf(stderr, "usage: sleep number[smhd]...\n");
		return 1;
	}
	if (all >= 1000) sleep((unsigned int)(all / 1000));
	if (all % 1000) usleep((unsigned long)(all % 1000) * 1000);
	return 0;
}
