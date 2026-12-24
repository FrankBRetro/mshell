/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * stat.c - stat(), lstat() and fstat(), from Fxattr (or Fsfirst on plain TOS) (see cmini.h).
 */
#include "real.h"

typedef struct {                       /* the kernel's XATTR */
	unsigned short mode;
	long index;
	unsigned short dev, rdev, nlink, uid, gid;
	long size, blksize, nblocks;
	unsigned short mtime, mdate, atime, adate, ctime, cdate;
	short attr, res2;
	long res3[2];
} __attribute__((packed)) k_xattr;

/* Unix time of a GEMDOS date and time (local time is taken as UTC, as
 * libcmini's time() and localtime() do) */
static long days_from_1970(int y, int m, int d)
{
	long era, yoe, doy, doe;
	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097L + doe - 719468L;
}
static time_t dos_time(unsigned short t, unsigned short d)
{
	int mon = (d >> 5) & 0x0f, day = d & 0x1f;
	if (mon < 1) mon = 1;
	if (day < 1) day = 1;
	return (time_t)(days_from_1970(((d >> 9) & 0x7f) + 1980, mon, day) * 86400L +
	                ((t >> 11) & 0x1f) * 3600L + ((t >> 5) & 0x3f) * 60L + (t & 0x1f) * 2L);
}

static void fill_stat(struct stat *st, const k_xattr *xa)
{
	memset(st, 0, sizeof *st);
	st->st_mode = xa->mode;
	if ((xa->mode & S_IFMT) == 0) st->st_mode |= (xa->attr & 0x10) ? S_IFDIR : S_IFREG;
	st->st_ino = xa->index;
	st->st_dev = xa->dev;
	st->st_rdev = xa->rdev;
	st->st_nlink = xa->nlink;
	st->st_uid = xa->uid;
	st->st_gid = xa->gid;
	st->st_size = xa->size;
	st->st_blksize = xa->blksize;
	st->st_blocks = (xa->nblocks * xa->blksize + 511) / 512;
	st->st_mtime = dos_time(xa->mtime, xa->mdate);
	st->st_atime = dos_time(xa->atime, xa->adate);
	st->st_ctime = dos_time(xa->ctime, xa->cdate);
}

static int stat_flags(const char *p, struct stat *st, int nofollow)
{
	char b[CMINI_PATHMAX];
	k_xattr xa;
	long r;
	XP(p, b);
	r = Fxattr(nofollow, b, &xa);
	if (r == -32) {                                   /* EINVFN: plain TOS */
		_DTA dta, *old;
		int l = (int)strlen(b);
		if ((l == 2 && b[1] == ':') || (l == 3 && b[1] == ':' && b[2] == '\\') || !strcmp(b, "\\")) {
			memset(&xa, 0, sizeof xa);           /* a drive's root */
			xa.mode = S_IFDIR | 0755;
			xa.nlink = 1;
			fill_stat(st, &xa);
			return 0;
		}
		old = Fgetdta();
		Fsetdta(&dta);
		r = Fsfirst(b, 0x17);
		Fsetdta(old);
		if (r < 0) return cmini_err(r);
		memset(&xa, 0, sizeof xa);
		xa.mode = (dta.dta_attribute & 0x10) ? (S_IFDIR | 0755) : (S_IFREG | 0644);
		if (dta.dta_attribute & 0x01) xa.mode &= ~0222;
		xa.size = dta.dta_size;
		xa.mtime = xa.atime = xa.ctime = dta.dta_time;
		xa.mdate = xa.adate = xa.cdate = dta.dta_date;
		xa.attr = dta.dta_attribute;
		xa.nlink = 1;
		xa.blksize = 1024;
		xa.nblocks = (xa.size + 1023) / 1024;
	} else if (r < 0) return cmini_err(r);
	fill_stat(st, &xa);
	return 0;
}
int x_stat(const char *p, struct stat *st) { return stat_flags(p, st, 0); }
int x_lstat(const char *p, struct stat *st) { return stat_flags(p, st, 1); }

int x_fstat(int fd, struct stat *st)
{
	k_xattr xa;
	long r = Fcntl(fd, (long)&xa, FSTAT);
	if (r == 0) { fill_stat(st, &xa); return 0; }
	if (r != -32 && r != -1 && r != -36) return cmini_err(r);
	/* plain TOS: a device or a file */
	memset(st, 0, sizeof *st);
	if (isatty(fd)) st->st_mode = S_IFCHR | 0666;
	else {
		long here = Fseek(0, fd, 1), end;
		if (here < 0) return cmini_err(here);
		end = Fseek(0, fd, 2);
		Fseek(here, fd, 0);
		st->st_mode = S_IFREG | 0644;
		st->st_size = end;
	}
	st->st_nlink = 1;
	st->st_blksize = 1024;
	return 0;
}
