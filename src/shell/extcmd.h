/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * extcmd.h - the base of the commands the shells keep as programs of
 * their own (ASH's SYS:C, VSH's, CPM's and DOS's command folders), so
 * that a shell holds only what it needs itself in memory.
 *
 * Each command is one small program, built from the same source files as
 * the shell's built-in version, with libcmini (a small C library) on the
 * Atari when it is there, or MiNTLib.  This header gives them what the
 * shell's msh.c gives its own files: the C library and the small
 * utilities (util.h); with libcmini, src/compat/ adds the POSIX calls
 * libcmini leaves out (as for the shells themselves).
 */
#ifndef MSH_EXTCMD_H
#define MSH_EXTCMD_H

#define EXTCMD 1

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <stdarg.h>

#if defined(__MINT__) && defined(LIBCMINI)
/* ------------------------------------------------------------------ */
/* libcmini: the POSIX calls it leaves out come from src/compat/       */
/* (cmini.h; the Makefile puts that folder on the include path)        */
/* ------------------------------------------------------------------ */
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <utime.h>
#include <osbind.h>
#include <mintbind.h>
#include "../cmds/tosproc.h"     /* is_magic() */

#else
/* ------------------------------------------------------------------ */
/* MiNTLib, or a development host                                      */
/* ------------------------------------------------------------------ */
#include <fcntl.h>
#include <utime.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#ifdef __MINT__
#include <osbind.h>
#include <mintbind.h>
#include <support.h>
#endif
#include "../cmds/tosproc.h"     /* is_magic() */
#endif

#ifndef LINEMAX
#define LINEMAX 1024
#endif

#include "util.h"

/* the C: commands have no ^C handler of their own: the system stops them
 * (the shell then says ***Break) */
static volatile int got_int;

#endif
