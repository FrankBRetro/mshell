/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * files.c - the file calls that take a path (see cmini.h).
 */
#include "real.h"

int x_open(const char *p, int flags, ...)
{
	char b[CMINI_PATHMAX];
	return open(XP(p, b), flags, 0644);
}
int x_access(const char *p, int mode)
{
	struct stat st;
	if (x_stat(p, &st) < 0) return -1;
	if ((mode & W_OK) && !(st.st_mode & 0222)) { errno = EACCES; return -1; }
	return 0;
}
int x_unlink(const char *p)
{
	char b[CMINI_PATHMAX];
	long r = Fdelete(XP(p, b));
	return r < 0 ? cmini_err(r) : 0;
}
int x_rmdir(const char *p)
{
	char b[CMINI_PATHMAX];
	long r = Ddelete(XP(p, b));
	if (r == -36) {                            /* EACCDN: not empty, most likely */
		struct stat st;
		if (x_stat(p, &st) == 0 && S_ISDIR(st.st_mode)) { errno = ENOTEMPTY; return -1; }
	}
	return r < 0 ? cmini_err(r) : 0;
}
int x_mkdir(const char *p, mode_t mode)
{
	char b[CMINI_PATHMAX];
	long r = Dcreate(XP(p, b));
	(void)mode;
	return r < 0 ? cmini_err(r) : 0;
}
int x_chdir(const char *p)
{
	char b[CMINI_PATHMAX];
	long r;
	XP(p, b);
	if (isalpha((unsigned char)b[0]) && b[1] == ':') {
		int d = toupper((unsigned char)b[0]) - 'A';
		if (!(Drvmap() & (1L << d))) { errno = ENOENT; return -1; }
		/* Dsetpath works on the current drive: that drive first (and back
		 * again if the folder isn't there) */
		{
			int old = Dgetdrv();
			Dsetdrv(d);
			if (!b[2]) return 0;
			r = Dsetpath(b + 2);
			if (r < 0) { Dsetdrv(old); return cmini_err(r); }
		}
		return 0;
	}
	r = Dsetpath(b);
	return r < 0 ? cmini_err(r) : 0;
}
char *x_getcwd(char *buf, size_t n)
{
	char p[CMINI_PATHMAX];
	long r;
	int d = Dgetdrv();
	int alloc = 0;
	p[0] = (char)('a' + d);
	p[1] = ':';
	r = Dgetcwd(p + 2, 0, (short)(sizeof p - 2));
	if (r == -32) r = Dgetpath(p + 2, 0);
	if (r < 0) { cmini_err(r); return 0; }
	if (!buf) {
		if (!n) n = CMINI_PATHMAX;
		buf = malloc(n);
		if (!buf) { errno = ENOMEM; return 0; }
		alloc = 1;
	}
	_dos2unx(p, buf, n);
	if (alloc) {
		char *s = realloc(buf, strlen(buf) + 1);
		if (s) buf = s;
	}
	return buf;
}
int x_chmod(const char *p, mode_t mode)
{
	char b[CMINI_PATHMAX];
	long r;
	XP(p, b);
	r = Fchmod(b, (short)(mode & 07777));
	if (r == -32 || r == -36) {                /* TOS file systems: the read-only bit */
		long a = Fattrib(b, 0, 0);
		if (a < 0) return cmini_err(a);
		a = (mode & 0200) ? (a & ~1L) : (a | 1L);
		r = Fattrib(b, 1, (short)(a & 0x27));
	}
	return r < 0 ? cmini_err(r) : 0;
}
int x_utime(const char *p, const struct utimbuf *u)
{
	char b[CMINI_PATHMAX];
	long fd;
	unsigned short dt[2];
	struct tm *tm;
	time_t t = u ? u->modtime : time(0);
	fd = Fopen(XP(p, b), 2);
	if (fd < 0) fd = Fopen(b, 0);
	if (fd < 0) return cmini_err(fd);
	tm = gmtime(&t);
	dt[0] = (unsigned short)((tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec / 2));
	dt[1] = (unsigned short)(((tm->tm_year - 80) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday);
	Fdatime((void *)dt, (short)fd, 1);
	Fclose((short)fd);
	return 0;
}
int x_rename(const char *a, const char *b2)
{
	char b[CMINI_PATHMAX], c[CMINI_PATHMAX];
	long r = Frename(0, XP(a, b), XP(b2, c));
	return r < 0 ? cmini_err(r) : 0;
}
int x_remove(const char *p)
{
	struct stat st;
	if (x_lstat(p, &st) == 0 && S_ISDIR(st.st_mode)) return x_rmdir(p);
	return x_unlink(p);
}
int x_symlink(const char *to, const char *p)
{
	char b[CMINI_PATHMAX];
	long r = Fsymlink(to, XP(p, b));
	return r < 0 ? cmini_err(r) : 0;
}
int x_link(const char *a, const char *p)
{
	char b[CMINI_PATHMAX], c[CMINI_PATHMAX];
	long r = Flink(XP(a, b), XP(p, c));
	return r < 0 ? cmini_err(r) : 0;
}
long x_readlink(const char *p, char *buf, size_t n)
{
	char b[CMINI_PATHMAX];
	long r = Freadlink((short)n, buf, XP(p, b));
	if (r < 0) return cmini_err(r);
	buf[n - 1] = 0;
	return (long)strlen(buf);
}
/* read-only files: a buffer (rbuf.c), as libcmini reads a byte at a time */
static int read_only(const char *m) { return m[0] == 'r' && !strchr(m, '+'); }
FILE *x_fopen(const char *p, const char *m)
{
	char b[CMINI_PATHMAX];
	FILE *f = fopen(XP(p, b), m);
	if (f && read_only(m)) cmini_rb_open(f);
	return f;
}
FILE *x_freopen(const char *p, const char *m, FILE *f)
{
	char b[CMINI_PATHMAX];
	FILE *r;
	cmini_rb_close(f);
	r = freopen(XP(p, b), m, f);
	if (r && r != stdin && read_only(m)) cmini_rb_open(r);
	return r;
}
mode_t umask(mode_t m)
{
	long r = Pumask((short)m);
	return r < 0 ? 022 : (mode_t)r;
}

/* GEMDOS calls with host paths */
long x_Fattrib(const char *p, int w, int a) { char b[CMINI_PATHMAX]; return Fattrib(XP(p, b), w, a); }
long x_Fsfirst(const char *p, int a) { char b[CMINI_PATHMAX]; return Fsfirst(XP(p, b), a); }
long x_Fdelete(const char *p) { char b[CMINI_PATHMAX]; return Fdelete(XP(p, b)); }
long x_Fcreate(const char *p, int a) { char b[CMINI_PATHMAX]; return Fcreate(XP(p, b), a); }
long x_Fopen(const char *p, int m) { char b[CMINI_PATHMAX]; return Fopen(XP(p, b), m); }
long x_Dcreate(const char *p) { char b[CMINI_PATHMAX]; return Dcreate(XP(p, b)); }
long x_Dsetpath(const char *p) { char b[CMINI_PATHMAX]; return Dsetpath(XP(p, b)); }
long x_Dpathconf(const char *p, int n) { char b[CMINI_PATHMAX]; return Dpathconf(XP(p, b), n); }
