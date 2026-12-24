/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * fd.c - descriptors: dup, pipe, fcntl, ioctl (see cmini.h).
 */
#include "real.h"

int dup(int fd) { long r = Fdup((short)fd); return r < 0 ? cmini_err(r) : (int)r; }
int dup2(int a, int b)
{
	long r;
	if (a == b) return b;
	r = Fforce((short)b, (short)a);
	return r < 0 ? cmini_err(r) : b;
}
int pipe(int fd[2])
{
	short h[2];
	long r = Fpipe(h);
	if (r < 0) return cmini_err(r);
	fd[0] = h[0];
	fd[1] = h[1];
	return 0;
}
int fcntl(int fd, int cmd, ...)
{
	va_list ap;
	long arg, r;
	va_start(ap, cmd);
	arg = va_arg(ap, long);
	va_end(ap);
	r = Fcntl(fd, arg, cmd);
	return r < 0 ? cmini_err(r) : (int)r;
}
int ioctl(int fd, int cmd, ...)
{
	va_list ap;
	long arg, r;
	va_start(ap, cmd);
	arg = va_arg(ap, long);
	va_end(ap);
	r = Fcntl(fd, arg, cmd);
	return r < 0 ? cmini_err(r) : (int)r;
}
int ftruncate(int fd, off_t n)
{
	long len = n;
	long r = Fcntl(fd, (long)&len, (('F' << 8) | 4));
	return r < 0 ? cmini_err(r) : 0;
}
void sync(void) { Sync(); }
