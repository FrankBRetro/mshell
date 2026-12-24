/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * tty.c - terminals: process groups, and select (see cmini.h).
 */
#include "real.h"

pid_t tcgetpgrp(int fd)
{
	long pg = 0, r = Fcntl(fd, (long)&pg, TIOCGPGRP);
	return r < 0 ? (pid_t)cmini_err(r) : (pid_t)pg;
}
int tcsetpgrp(int fd, pid_t pg)
{
	long p = pg, r = Fcntl(fd, (long)&p, TIOCSPGRP);
	return r < 0 ? cmini_err(r) : 0;
}

int select(int n, fd_set *rd, fd_set *wr, fd_set *ex, struct timeval *tv)
{
	long rm = rd ? rd->fds_bits[0] : 0, wm = wr ? wr->fds_bits[0] : 0, r;
	unsigned short ms = 0;
	(void)n;
	if (tv) {
		long t = tv->tv_sec * 1000L + tv->tv_usec / 1000;
		ms = t < 1 ? 1 : t > 65535L ? 65535 : (unsigned short)t;
	}
	r = Fselect(ms, rd ? &rm : 0L, wr ? &wm : 0L, 0L);
	if (r < 0) return cmini_err(r);
	if (rd) rd->fds_bits[0] = rm;
	if (wr) wr->fds_bits[0] = wm;
	if (ex) ex->fds_bits[0] = 0;
	return (int)r;
}
