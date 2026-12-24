/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/* sysbase.c - what system.c and the SYS:C system commands share */
#ifdef __MINT__
/* newer GEMlib names the object flags OF_... / OS_... */
#ifndef SELECTABLE
#define SELECTABLE OF_SELECTABLE
#endif
#ifndef DEFAULT
#define DEFAULT    OF_DEFAULT
#endif
#ifndef EXIT
#define EXIT       OF_EXIT
#endif
#ifndef EDITABLE
#define EDITABLE   OF_EDITABLE
#endif
#ifndef LASTOB
#define LASTOB     OF_LASTOB
#endif
#ifndef OUTLINED
#define OUTLINED   OS_OUTLINED
#endif

/* ---- supervisor helpers ---- */
static long a_cookie_id, a_cookie_val;
static long a_find_cookie_super(void)
{
	long *jar = *(long **)0x5a0L;
	if (!jar) return 0;
	for (; jar[0]; jar += 2) if (jar[0] == a_cookie_id) { a_cookie_val = jar[1]; return 1; }
	return 0;
}
static __attribute__((unused)) int a_cookie(const char *id, long *val)
{
	a_cookie_id = ((long)id[0] << 24) | ((long)id[1] << 16) | ((long)id[2] << 8) | id[3];
	if (!Supexec(a_find_cookie_super)) return 0;
	*val = a_cookie_val;
	return 1;
}
static __attribute__((unused)) long a_tos_version_super(void) { return *(unsigned short *)(*(long *)0x4f2L + 2); }
static __attribute__((unused)) long a_phystop_super(void) { return *(long *)0x42eL; }
static __attribute__((unused)) long a_ramtop_super(void) { return *(long *)0x5a4L; }
#endif

