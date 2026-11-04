/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * uptime, w - how long the system has been running, and who is doing what
 *   uptime
 *   w [-hs]
 *
 * One program, built twice (UPTIME.TTP and W.TTP).  The uptime comes
 * from FreeMiNT (U:\KERN\UPTIME or Suptime) or, on any TOS, from the
 * 200 Hz system timer.  The load average needs FreeMiNT.
 *
 * "Users" are the interactive shells: w lists every running msh with the
 * command it is running.  (A MiNT system has no login records.)
 */
#include "common.h"
#include "procinfo.h"
#include <time.h>
#include <ctype.h>

static void header(int nusers)
{
	sysinfo_t si;
	time_t t = time(0);
	struct tm *tm = localtime(&t);
	char up[64];
	sys_info(&si);
	if (si.uptime >= 0) {
		long d = si.uptime / 86400, h = (si.uptime / 3600) % 24, m = (si.uptime / 60) % 60;
		if (d) snprintf(up, sizeof up, "%ld day%s, %2ld:%02ld", d, d == 1 ? "" : "s", h, m);
		else if (h) snprintf(up, sizeof up, "%2ld:%02ld", h, m);
		else snprintf(up, sizeof up, "%ld min", m);
	} else strcpy(up, "unknown");
	printf(" %02d:%02d:%02d up %s,  %d user%s", tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0,
	       tm ? tm->tm_sec : 0, up, nusers, nusers == 1 ? "" : "s");
	if (si.load[0] >= 0) printf(",  load average: %.2f, %.2f, %.2f", si.load[0], si.load[1], si.load[2]);
	putchar('\n');
}

static int is_shell(const procinfo *p)
{
	char n[16];
	int i;
	for (i = 0; p->name[i] && i < 15; i++) n[i] = (char)tolower((unsigned char)p->name[i]);
	n[i] = 0;
	return !strcmp(n, "msh") || !strncmp(n, "msh.", 4) || !strcmp(n, "-msh");
}

int main(int argc, char **argv)
{
	procinfo *p;
	int n, i, k, nshells = 0, f_noheader = 0, f_short = 0;
	int is_w = !strncasecmp(base_name(argv[0]), "w", 1) && (base_name(argv[0])[1] == 0 || base_name(argv[0])[1] == '.');
	const char *user = getenv("USER");

	if (!user) user = getenv("LOGNAME");
	if (!user) user = "user";
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-h")) f_noheader = 1;
		else if (!strcmp(argv[i], "-s")) f_short = 1;
		else { fprintf(stderr, "usage: %s\n", is_w ? "w [-hs]" : "uptime"); return 1; }
	}
	n = proc_list(&p);
	if (n < 0) n = 0;
	for (i = 0; i < n; i++) if (is_shell(&p[i])) nshells++;
	if (!nshells) nshells = 1;               /* whoever runs us */

	if (!is_w) { header(nshells); return 0; }

	if (!f_noheader) {
		header(nshells);
		if (f_short) printf("%-8s %-8s %s\n", "USER", "PID", "WHAT");
		else printf("%-8s %-8s %8s %8s %s\n", "USER", "PID", "TIME", "MEM", "WHAT");
	}
	for (i = 0; i < n; i++) {
		const procinfo *sh = &p[i], *what = sh;
		char tm[32], mem[32];
		unsigned long s;
		if (!is_shell(sh)) continue;
		/* the newest child of the shell is what it is running */
		for (k = 0; k < n; k++)
			if (p[k].have_parent && p[k].ppid == sh->pid && p[k].pid > what->pid) what = &p[k];
		s = what->ticks / proc_hz();
		if (what->have_ticks) sprintf(tm, "%lu:%02lu", s / 60, s % 60); else strcpy(tm, "-");
		if (what->mem >= 0) sprintf(mem, "%ldK", (what->mem + 1023) / 1024); else strcpy(mem, "-");
		if (f_short) printf("%-8s %-8d %s\n", user, sh->pid, what == sh ? "-msh" : (what->cmdline[0] ? what->cmdline : what->name));
		else printf("%-8s %-8d %8s %8s %s\n", user, sh->pid, tm, mem,
		            what == sh ? "-msh" : (what->cmdline[0] ? what->cmdline : what->name));
	}
	free(p);
	return 0;
}
