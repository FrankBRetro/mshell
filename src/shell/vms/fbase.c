/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/* vms/fbase.c - what VSH's file commands share, in the shell and in the
 * programs in SYS$SYSTEM:[SYSEXE] (vms/ext.c) */

static long v_blocks(off_t size) { return (long)((size + 511) / 512); }

/* the name part of a host path */
static __attribute__((unused)) const char *v_base_name(const char *h)
{
	const char *b = h, *p;
	for (p = h; *p; p++) if ((*p == '/' || *p == '\\') && p[1]) b = p + 1;
	return b;
}

/* an answer to "..., delete? [N]:" : 1 yes, 0 no, 2 all, -1 quit */
static int v_confirm(const char *what, const char *action)
{
	char a[32];
	printf("%s, %s? [N]: ", what, action);
	fflush(stdout);
	if (v_read_tty(a, sizeof a) < 0 || got_int) return -1;
	v_upcase(a);
	if (!strcmp(a, "Y") || !strcmp(a, "YES") || !strcmp(a, "T") || !strcmp(a, "TRUE") || !strcmp(a, "1")) return 1;
	if (!strcmp(a, "A") || !strcmp(a, "ALL")) return 2;
	if (!strcmp(a, "Q") || !strcmp(a, "QUIT")) return -1;
	return 0;
}

/* ---------------------------------------------------------------- */
/* TYPE, SEARCH, DIFFERENCES                                          */
/* ---------------------------------------------------------------- */
/* every file of every item of parameter k; messages for those missing */
static int v_files_of(v_cmd *c, int k, const char *fac, strlist *out)
{
	int i, bad = 0;
	for (i = 0; k < c->np && i < c->p[k].n; i++) {
		int before = out->n, r = v_expand(c->p[k].v[i], 0, 0, out);
		if (r < 0 || (r == 0) || (!v_has_wild(c->p[k].v[i]) && out->n == before + 1 && !v_exists(out->v[before]))) {
			if (out->n > before && !v_exists(out->v[out->n - 1])) free(out->v[--out->n]);
			v_msg(fac, 'W', "SEARCHFAIL", "error searching for %s", c->p[k].v[i]);
			if (r == -2) v_msg2("RMS", 'F', "DEV", "error in device name or inappropriate device type for operation");
			else if (r == -1) v_msg2("RMS", 'F', "DIR", "error in directory name");
			else v_msg2("RMS", 'E', "FNF", "file not found");
			bad = 1;
		}
	}
	return bad;
}
