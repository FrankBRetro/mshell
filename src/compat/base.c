/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * base.c - the helpers the others share: cookies, errors, paths (see cmini.h).
 */
#include "real.h"

static long ck_id, ck_val;
static long ck_find(void)
{
	long *jar = *(long **)0x5a0L;
	if (!jar) return 0;
	for (; jar[0]; jar += 2) if (jar[0] == ck_id) { ck_val = jar[1]; return 1; }
	return 0;
}
long cmini_cookie(long id)
{
	ck_id = id;
	ck_val = 0;
	return Supexec(ck_find) ? ck_val : -1L;
}
/* the MiNT version (0x108 for MultiTOS's 1.08), 0 if not MiNT */
long cmini_mint(void)
{
	static long v = -1;
	if (v < 0) { v = cmini_cookie(0x4D694E54L); if (v < 0) v = 0; }    /* 'MiNT' */
	return v;
}
int cmini_have_u(void) { return (Drvmap() & (1L << ('U' - 'A'))) != 0; }

int cmini_err(long r)
{
	errno = r < 0 ? (int)-r : EINVAL;
	return -1;
}

/* MiNTLib's forms to GEMDOS: "c:/a" -> "c:\a", "/dev/c/a" -> "c:\a",
 * "/c/a" -> "u:\c\a" (with a U: drive; else "c:\a"), "/pipe/x" ->
 * "u:\pipe\x", "/dev/x" -> "u:\dev\x", "/x" -> "u:\x" */
const char *cmini_path(const char *p, char *out, int max)
{
	int n = 0;
	if (!p) return p;
	if (p[0] == '/' && !strncmp(p, "/dev/", 5) && isalpha((unsigned char)p[5]) && (p[6] == '/' || !p[6])) {
		out[n++] = p[5]; out[n++] = ':';
		p += 6;
		if (!*p) out[n++] = '\\';
	} else if (p[0] == '/' && isalpha((unsigned char)p[1]) && (p[2] == '/' || !p[2]) && !cmini_have_u()) {
		out[n++] = p[1]; out[n++] = ':';
		p += 2;
		if (!*p) out[n++] = '\\';
	} else if (p[0] == '/' && cmini_have_u()) {
		/* "/c/a" is u:\c\a, as MiNTLib makes it: a shell that changes
		 * folder there leaves its programs on U: too, where "/c" (the way
		 * MiNTLib programs take it) is the drive.  On C: it was "C:\c". */
		out[n++] = 'u'; out[n++] = ':';
	}
	for (; *p && n < max - 1; p++) out[n++] = *p == '/' ? '\\' : *p;
	out[n] = 0;
	return out;
}

int _unx2dos(const char *u, char *d, size_t n) { cmini_path(u, d, (int)n); return 0; }

/* GEMDOS to MiNTLib's form: "c:\a" -> "/c/a" (with a U: drive), else "c:/a" */
int _dos2unx(const char *d, char *u, size_t n)
{
	size_t k = 0;
	if (n < 4) return -1;
	if (isalpha((unsigned char)d[0]) && d[1] == ':') {
		char dev = (char)tolower((unsigned char)d[0]);
		d += 2;
		if (cmini_have_u() && dev != 'u') { u[k++] = '/'; u[k++] = dev; }
		else if (!cmini_have_u()) { u[k++] = dev; u[k++] = ':'; }
		if (*d != '\\' && *d != '/') u[k++] = '/';
	}
	for (; *d && k < n - 1; d++) u[k++] = *d == '\\' ? '/' : *d;
	if (!k) u[k++] = '/';
	u[k] = 0;
	return 0;
}
