/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * real.h - for the files of the compat library only: cmini.h, then the
 * C library's own functions back under their names (the wrappers in
 * these files call them), and the helpers they share (base.c).
 */
#ifndef MSH_CMINI_REAL_H
#define MSH_CMINI_REAL_H
#include "cmini.h"

/* the C library's own versions, under the wrapped names */
#undef stat
#undef fstat
#undef open
#undef unlink
#undef chdir
#undef getcwd
#undef rename
#undef remove
#undef fopen
#undef freopen
#undef opendir
#undef readdir
#undef closedir
#undef rewinddir
#undef DIR
#undef dirent
#undef printf
#undef fprintf
#undef vprintf
#undef vfprintf
#undef putc
#undef fputc
#undef putchar
#undef fputs
#undef puts
#undef fwrite
#undef fflush
#undef fclose
#undef fgets
#undef fgetc
#undef getc
#undef getchar
#undef fread
#undef ungetc
#undef feof
#undef ftell
#undef fseek
#undef rewind
#undef read
#undef write
#undef Pexec
#undef sleep
#undef Fattrib
#undef Fsfirst
#undef Fdelete
#undef Fcreate
#undef Fopen
#undef Dcreate
#undef Dsetpath
#undef Dpathconf
#define Fattrib(fn, rw, at) (short)trap_1_wlww((short)0x43, (long)(fn), (short)(rw), (short)(at))
#define Fsfirst(fn, at)     (long)trap_1_wlw((short)0x4e, (long)(fn), (short)(at))
#define Fdelete(fn)         (long)trap_1_wl((short)0x41, (long)(fn))
#define Fcreate(fn, m)      (long)trap_1_wlw((short)0x3c, (long)(fn), (short)(m))
#define Fopen(fn, m)        (long)trap_1_wlw((short)0x3d, (long)(fn), (short)(m))
#define Dcreate(p)          (long)trap_1_wl((short)0x39, (long)(p))
#define Dsetpath(p)         (long)trap_1_wl((short)0x3b, (long)(p))
#define Dpathconf(p, n)     trap_1_wlw((short)0x124, (long)(p), (short)(n))
#define Pexec(mode, prog, tail, env) \
	(long)trap_1_wwlll((short)0x4b, (short)(mode), (long)(prog), (long)(tail), (long)(env))


long cmini_cookie(long id);            /* a cookie's value, -1 if none */
long cmini_mint(void);                 /* the MiNT version, 0 if not MiNT */
int cmini_have_u(void);                /* is there a U: drive? */
#define XP(p, b) cmini_path((p), (b), sizeof (b))

#endif
