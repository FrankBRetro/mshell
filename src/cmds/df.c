/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * df - report free disk space
 *   df [-hk] [drive|path...]
 *
 * On MiNT each GEMDOS drive is a file system.  Without arguments all
 * drives from C: up are shown (floppies A: and B: only when named, to
 * avoid waiting for an empty floppy drive).
 */
#include "common.h"
#include <ctype.h>

#ifdef __MINT__
#include <osbind.h>
#else
#include <sys/statvfs.h>
#endif

static int f_human;
static int errors;

static void fmt(long long bytes, char *out)
{
	if (!f_human) { sprintf(out, "%lld", (bytes + 1023) / 1024); return; }
	{
		const char *u = "KMGT";
		double v = bytes / 1024.0;
		int i = 0;
		while (v >= 1024 && i < 3) { v /= 1024; i++; }
		if (v < 10 && i > 0) sprintf(out, "%.1f%c", v, u[i]);
		else sprintf(out, "%.0f%c", v, u[i]);
	}
}

static void row(const char *name, long long total, long long avail, const char *mnt)
{
	char a[24], b[24], c[24];
	long long used = total - avail;
	int pct = total > 0 ? (int)((used * 100 + total - 1) / total) : 0;
	fmt(total, a); fmt(used, b); fmt(avail, c);
	printf("%-12s %9s %9s %9s %4d%% %s\n", name, a, b, c, pct, mnt);
}

#ifdef __MINT__
/* GEMDOS Dfree(): clusters, sector size, sectors per cluster */
struct dinfo { unsigned long b_free, b_total, b_secsiz, b_clsiz; };

static int show_drive(int letter)
{
	struct dinfo di;
	char name[8], mnt[8];
	long r, csize;
	r = Dfree((void *)&di, letter - 'A' + 1);
	if (r < 0) return -1;
	csize = (long)di.b_secsiz * (long)di.b_clsiz;
	sprintf(name, "%c:", letter);
	sprintf(mnt, "%c:\\", letter);
	row(name, (long long)di.b_total * csize, (long long)di.b_free * csize, mnt);
	return 0;
}

static int drive_of(const char *path)
{
	char cwd[512];
	if (isalpha((unsigned char)path[0]) && path[1] == ':') return toupper((unsigned char)path[0]);
	if (path[0] == '/' && isalpha((unsigned char)path[1]) && (path[2] == '/' || !path[2]))
		return toupper((unsigned char)path[1]);        /* /c/... */
	if (getcwd(cwd, sizeof cwd)) return drive_of(cwd[0] == '/' || cwd[1] == ':' ? cwd : "C:");
	return 'C';
}
#endif

int main(int argc, char **argv)
{
	int i;
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "-h")) f_human = 1;
		else if (!strcmp(argv[i], "-k")) f_human = 0;
		else { fprintf(stderr, "usage: df [-hk] [drive|path...]\n"); return 2; }
	}
	printf("%-12s %9s %9s %9s %5s %s\n", "Filesystem", f_human ? "Size" : "1K-blocks",
	       "Used", "Avail", "Use%", "Mounted on");
#ifdef __MINT__
	if (i >= argc) {
		long map = Drvmap();
		int d;
		for (d = 2; d < 26; d++) {               /* C: .. Z: */
			if (!(map & (1L << d))) continue;
			if (d == 'U' - 'A') continue;        /* U: is MiNT's root of all drives */
			show_drive('A' + d);
		}
	}
	for (; i < argc; i++) {
		int letter = drive_of(argv[i]);
		if (show_drive(letter) < 0) {
			fprintf(stderr, "df: %s: cannot read drive %c:\n", argv[i], letter);
			errors = 1;
		}
	}
#else
	{
		/* host test build: statvfs on the named paths, or / */
		const char *def[1] = { "/" };
		const char **list = i < argc ? (const char **)argv + i : def;
		int n = i < argc ? argc - i : 1, k;
		for (k = 0; k < n; k++) {
			struct statvfs sv;
			if (statvfs(list[k], &sv) < 0) { fprintf(stderr, "df: %s: %s\n", list[k], strerror(errno)); errors = 1; continue; }
			row(list[k], (long long)sv.f_blocks * sv.f_frsize, (long long)sv.f_bavail * sv.f_frsize, list[k]);
		}
	}
#endif
	return errors;
}
