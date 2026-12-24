/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * faststat.h - stat() and lstat() that are quick on old MiNT kernels.
 *
 * On a kernel without Fstat64 (MiNT 1.08 of MultiTOS, for example)
 * MiNTLib's stat() falls back to Fxattr and turns each of the three
 * GEMDOS dates into Unix time with mktime().  MiNTLib's mktime() is a
 * binary search over time_t, dozens of localtime() conversions, so on
 * a 68000 one stat() took about a third of a second.
 *
 * time() has the same problem (Tgettimeofday is missing too).
 *
 * So has fstat(), and MiNTLib's start-up code calls it on each of the
 * three standard streams before main() (to choose text or binary mode),
 * and its text-mode writer on every write: about 1.6 seconds before a
 * program even started.  fstat() is a weak symbol in MiNTLib, so the
 * one here replaces it everywhere in the program, the library included.
 *
 * Here Fxattr is called directly and a date is converted with one
 * mktime() per distinct day (cached), plus a little arithmetic.  On a
 * kernel with Fstat64, or for anything unusual (device names, errors),
 * MiNTLib's own stat() is used.
 *
 * Include after the system headers: stat(), lstat() and time() become macros.
 */
#ifndef MSH_FASTSTAT_H
#define MSH_FASTSTAT_H

#if defined(__MINT__) && !defined(LIBCMINI)    /* (libcmini: compat/posix.c's stat is already quick) */
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <osbind.h>
#include <mintbind.h>
#include <support.h>

typedef struct {                  /* the kernel's XATTR, 52 bytes */
	unsigned short mode;
	long index;
	unsigned short dev, rdev, nlink, uid, gid;
	long size, blksize, nblocks;
	unsigned short mtime, mdate, atime, adate, ctime, cdate;
	short attr, res2;
	long res3[2];
} __attribute__((packed)) fs_xattr;

/* Unix time of a GEMDOS local date and time, by arithmetic: days since
 * 1970 from the date, plus the time of day.  MiNTLib's mktime() took
 * about 150 ms on a 68000, and a folder of files from many different
 * days paid that for nearly every file.  The local time zone's offset
 * is all mktime() added: with no TZ set MiNTLib's local time is UTC
 * (offset 0); otherwise it is worked out once, with one mktime(). */
static __attribute__((unused)) long fs_days(int y, int m, int d)
{
	/* days from 1970-01-01 to y-m-d (proleptic Gregorian) */
	long era, yoe, doy, doe;
	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097L + doe - 719468L;
}

/* the local time zone's offset from UTC, in seconds (0 with no TZ:
 * MiNTLib's local time is then UTC); one mktime() the first time */
static __attribute__((unused)) long fs_tzoff(void)
{
	static int have_off;
	static long off;
	if (!have_off) {
		const char *tz = getenv("TZ");
		have_off = 1;
		off = 0;
		if (tz && *tz) {
			/* the zone's offset at midday on 1 January 2000 */
			struct tm tm;
			memset(&tm, 0, sizeof tm);
			tm.tm_year = 100;
			tm.tm_mday = 1;
			tm.tm_hour = 12;
			tm.tm_isdst = -1;
			off = (long)mktime(&tm) - (fs_days(2000, 1, 1) * 86400L + 12 * 3600L);
		}
	}
	return off;
}

static __attribute__((unused)) time_t fs_unixtime(unsigned short tim, unsigned short date)
{
	int y = 1980 + ((date >> 9) & 127), m = (date >> 5) & 15, d = date & 31;
	long t;
	if (m < 1 || m > 12) m = 1;
	if (d < 1) d = 1;
	t = fs_days(y, m, d) * 86400L;
	t += (long)(tim >> 11) * 3600L + (long)((tim >> 5) & 63) * 60L + (long)(tim & 31) * 2L;
	return (time_t)(t + fs_tzoff());
}

/* the other way: a Unix time as local year, month (1-12), day, hour and
 * minute, by arithmetic (localtime() took ~5 ms a call on a 68000) */
static __attribute__((unused)) void fs_localdate(time_t t, int *y, int *mo, int *d, int *h, int *mi)
{
	long s = (long)t - fs_tzoff(), days, sod, era, doe, yoe, doy, mp;
	days = s / 86400L;
	sod = s - days * 86400L;
	if (sod < 0) { sod += 86400L; days--; }
	*h = (int)(sod / 3600);
	*mi = (int)((sod / 60) % 60);
	days += 719468L;
	era = (days >= 0 ? days : days - 146096L) / 146097L;
	doe = days - era * 146097L;
	yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	mp = (5 * doy + 2) / 153;
	*d = (int)(doy - (153 * mp + 2) / 5 + 1);
	*mo = (int)(mp < 10 ? mp + 3 : mp - 9);
	*y = (int)(yoe + era * 400 + (*mo <= 2));
}

static __attribute__((unused)) int fs_stat(const char *path, struct stat *st, int lflag)
{
	static int old_kernel = -1;       /* no Fstat64: use Fxattr ourselves */
	char dos[512];
	fs_xattr x;
	long r;

	if (old_kernel < 0) {
		struct stat tmp;
		r = Fstat64(0, "\\", &tmp);
		old_kernel = (r == -ENOSYS || r == -EINVAL) ? 1 : 0;
	}
	if (!old_kernel || !path || !*path || _unx2dos(path, dos, sizeof dos) != 0)
		return lflag ? lstat(path, st) : stat(path, st);
	r = Fxattr(lflag, dos, &x);
	if (r == -33 || r == -34) {
		/* no such file or folder: say so at once (MiNTLib's stat would
		 * search again with Fsfirst before giving up, slowly) */
		errno = ENOENT;
		return -1;
	}
	if (r < 0) return lflag ? lstat(path, st) : stat(path, st);   /* errno as usual */
	memset(st, 0, sizeof *st);
	st->st_dev = x.dev;
	st->st_ino = x.index;
	st->st_mode = x.mode;
	st->st_nlink = x.nlink;
	st->st_uid = x.uid;
	st->st_gid = x.gid;
	st->st_rdev = x.rdev;
	st->st_size = x.size;
	st->st_blksize = x.blksize;
	st->st_blocks = (x.nblocks * x.blksize) >> 9;
	st->st_mtime = fs_unixtime(x.mtime, x.mdate);
	st->st_atime = (x.atime == x.mtime && x.adate == x.mdate) ? st->st_mtime : fs_unixtime(x.atime, x.adate);
	st->st_ctime = (x.ctime == x.mtime && x.cdate == x.mdate) ? st->st_mtime : fs_unixtime(x.ctime, x.cdate);
	return 0;
}

/* fstat(): the kernel's Ffstat64 where there is one, else its FSTAT
 * Fcntl with the dates converted as above, else (MagiC, TOS) MiNTLib's
 * own emulation.  Weak, as MiNTLib's is: one of the definitions in the
 * program's files wins over the library's. */
extern int __do_fstat(int fd, struct stat *st, int exact);
int fstat(int fd, struct stat *st) __attribute__((weak));
int fstat(int fd, struct stat *st)
{
	static int no64 = -1;             /* no Ffstat64 */
	fs_xattr x;
	long r;
	if (no64 != 1) {
		r = Ffstat64(fd, st);
		if (r == 0) { no64 = 0; return 0; }
		if (r == -ENOSYS || r == -EINVAL) no64 = 1;
		else { errno = (int)-r; return -1; }
	}
	r = Fcntl(fd, (long)&x, 0x4600);  /* FSTAT */
	if (r < 0) return __do_fstat(fd, st, 1);
	memset(st, 0, sizeof *st);
	st->st_dev = x.dev;
	st->st_ino = x.index;
	st->st_mode = x.mode;
	st->st_nlink = x.nlink;
	st->st_uid = x.uid;
	st->st_gid = x.gid;
	st->st_rdev = x.rdev;
	st->st_size = x.size;
	st->st_blksize = x.blksize;
	st->st_blocks = (x.nblocks * x.blksize) >> 9;
	st->st_mtime = fs_unixtime(x.mtime, x.mdate);
	st->st_atime = (x.atime == x.mtime && x.adate == x.mdate) ? st->st_mtime : fs_unixtime(x.atime, x.adate);
	st->st_ctime = (x.ctime == x.mtime && x.cdate == x.mdate) ? st->st_mtime : fs_unixtime(x.ctime, x.cdate);
	return 0;
}

/* time(): MiNTLib falls back to Tgetdate/Tgettime and mktime() when
 * the kernel has no Tgettimeofday, about 180 ms a call on a 68000.
 * The same clock through the cached conversion above is quick. */
static __attribute__((unused)) time_t fs_time(time_t *tp)
{
	static int old_clock = -1;
	time_t t;
	if (old_clock < 0) {
		long tv[2], tz[2];
		long r = Tgettimeofday(tv, tz);
		old_clock = (r == -ENOSYS || r == -EINVAL) ? 1 : 0;
	}
	if (!old_clock) return time(tp);
	t = fs_unixtime((unsigned short)Tgettime(), (unsigned short)Tgetdate());
	if (tp) *tp = t;
	return t;
}

#define time(t)     fs_time(t)
#define stat(p, s)  fs_stat((p), (s), 0)
#define lstat(p, s) fs_stat((p), (s), 1)
#endif /* __MINT__ */

#endif
