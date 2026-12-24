/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * dir.c - folders: Dopendir/Dreaddir, or Fsfirst/Fsnext on plain TOS (see cmini.h).
 */
#include "real.h"

struct x_dir {
	long handle;                       /* Dopendir's, or 0: Fsfirst/Fsnext */
	int first, done;
	_DTA dta;
	char pattern[CMINI_PATHMAX];
	struct x_dirent ent;
};

X_DIR *x_opendir(const char *p)
{
	char b[CMINI_PATHMAX];
	X_DIR *d;
	long r;
	int l;
	XP(p, b);
	l = (int)strlen(b);
	if (!l) { strcpy(b, "."); l = 1; }
	d = calloc(1, sizeof *d);
	if (!d) { errno = ENOMEM; return 0; }
	r = Dopendir(b, 0);
	if ((r & 0xff000000L) != 0xff000000L) {    /* a handle (errors are small negatives) */
		d->handle = r;
		return d;
	}
	if (r != -32) { free(d); cmini_err(r); return 0; }
	/* plain TOS */
	snprintf(d->pattern, sizeof d->pattern, "%s%s*.*", b, (b[l - 1] == '\\' || b[l - 1] == ':') ? "" : "\\");
	{
		_DTA *old = Fgetdta();
		Fsetdta(&d->dta);
		r = Fsfirst(d->pattern, 0x17);
		Fsetdta(old);
	}
	if (r < 0 && r != -49) { free(d); cmini_err(r == -33 ? -34 : r); return 0; }
	d->first = 1;
	d->done = r < 0;
	return d;
}

struct x_dirent *x_readdir(X_DIR *d)
{
	if (!d) return 0;
	if (d->handle) {
		char buf[4 + 256];
		long r = Dreaddir((short)sizeof buf, d->handle, buf);
		if (r < 0) return 0;               /* ENMFILES: the end */
		d->ent.d_ino = *(long *)buf;
		strncpy(d->ent.d_name, buf + 4, sizeof d->ent.d_name - 1);
		d->ent.d_name[sizeof d->ent.d_name - 1] = 0;
		return &d->ent;
	}
	if (d->done) return 0;
	if (!d->first) {
		_DTA *old = Fgetdta();
		long r;
		Fsetdta(&d->dta);
		r = Fsnext();
		Fsetdta(old);
		if (r < 0) { d->done = 1; return 0; }
	}
	d->first = 0;
	d->ent.d_ino = 1;
	strncpy(d->ent.d_name, d->dta.dta_name, sizeof d->ent.d_name - 1);
	d->ent.d_name[sizeof d->ent.d_name - 1] = 0;
	return &d->ent;
}

void x_rewinddir(X_DIR *d)
{
	if (!d) return;
	if (d->handle) { Drewinddir(d->handle); return; }
	{
		_DTA *old = Fgetdta();
		long r;
		Fsetdta(&d->dta);
		r = Fsfirst(d->pattern, 0x17);
		Fsetdta(old);
		d->first = 1;
		d->done = r < 0;
	}
}

int x_closedir(X_DIR *d)
{
	if (!d) return -1;
	if (d->handle) Dclosedir(d->handle);
	free(d);
	return 0;
}
