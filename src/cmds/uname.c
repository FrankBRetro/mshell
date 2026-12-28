/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * uname - which system this is
 *   uname [-asnrvmp]
 *
 * From the cookies: MiNT, _CPU, _MCH, MagX, and U:\KERN\VERSION where there is one.
 */
#define CMD_STACK 16384L
#include "common.h"
#include "tosproc.h"
#include <fcntl.h>
#include <osbind.h>

static long jar(long id)        /* -1: not there */
{
	tp_cookie_id = id;
	return Supexec(tp_find_cookie) ? tp_cookie_val : -1;
}

int main(int argc, char **argv)
{
	static const char *const mch[] = { "ST", "STE", "TT", "Falcon", "Milan", "Aranym", "Atari" };
	static char which[] = "snrvmp";
	char sys[40], rel[20], ver[160], cpu[16], *p;
	const char *model, *host = getenv("HOSTNAME");
	long v, m;
	int i, f, sel = 0, any = 0;

	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (*a++ != '-' || !*a) goto usage;
		for (; *a; a++) {
			if (*a == 'a') sel |= 63;
			else if ((p = strchr(which, *a)) != 0) sel |= 1 << (p - which);
			else goto usage;
		}
	}
	if (!sel) sel = 1;
	ver[0] = 0;
	f = open("u:/kern/version", O_RDONLY);
	if (f >= 0) {
		long n = read(f, ver, sizeof ver - 1);
		ver[n > 0 ? n : 0] = 0;
		close(f);
		for (p = ver; *p; p++) if (*p == '\r' || *p == '\n') { *p = 0; break; }
	}
	strcpy(sys, "TOS");
	v = Sversion();
	sprintf(rel, "%ld.%02ld", v & 255, v >> 8 & 255);
	if ((v = jar(0x4D694E54L)) >= 0) {              /* 'MiNT' */
		strcpy(sys, !strncasecmp(ver, "sprint", 6) ? "SpriNT" : v < 0x10c ? "MiNT" : "FreeMiNT");
		sprintf(rel, "%ld.%02ld", v >> 8 & 255, v & 255);
	} else if (is_magic()) strcpy(sys, "MagiC");
	if (!ver[0]) sprintf(ver, "%s %s", sys, rel);
	v = jar(0x5F435055L);                           /* '_CPU' */
	sprintf(cpu, "m68%03ld", v < 0 ? 0 : v);
	m = jar(0x5F4D4348L);                           /* '_MCH' */
	m = m < 0 ? 0 : m >> 16;
	model = mch[m > 5 ? 6 : m];

	for (i = 0; i < 6; i++) {
		if (!(sel >> i & 1)) continue;
		if (any++) putchar(' ');
		fputs(i == 0 ? sys : i == 1 ? (host ? host : "atari") : i == 2 ? rel : i == 3 ? ver : i == 4 ? model : cpu, stdout);
	}
	putchar('\n');
	return 0;
usage:
	fprintf(stderr, "usage: uname [-asnrvmp]\n");
	return 2;
}
