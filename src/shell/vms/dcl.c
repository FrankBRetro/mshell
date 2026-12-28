/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vms/dcl.c - the basics of VSH, the DCL (VMS) shell: messages and
 * $STATUS, symbols, logical names, VMS file specifications and their
 * TOS equivalents, wildcards and VMS times.
 *
 * Included by msh.c (with -DWITH_VMS) after the rest of the shell, so the
 * line editor, job control and program launching of msh are shared.
 */

#define V_SUCCESS 1
#define V_WARNING 0
#define V_ERROR   2
#define V_INFO    3
#define V_FATAL   4

static long v_status = V_SUCCESS;      /* $STATUS */
static char v_base[400];               /* SYS$SYSTEM: the folder of VSH.TTP, host form, ends in '/' */
static int v_level;                    /* command procedure depth, 0 = interactive */
static int v_verify;                   /* SET VERIFY */
static char v_prompt_str[64] = "$ ";
static char v_procname[40];            /* SET PROCESS/NAME */

static int v_sevcode(char sev)
{
	switch (sev) {
	case 'W': return V_WARNING;
	case 'E': return V_ERROR;
	case 'I': return V_INFO;
	case 'F': return V_FATAL;
	default:  return V_SUCCESS;
	}
}

/* "%FAC-S-IDENT, text"; sets $STATUS (the message has been shown) */
static void v_msg(const char *fac, char sev, const char *ident, const char *fmt, ...)
{
	va_list ap;
	FILE *f = (sev == 'S' || sev == 'I') ? stdout : stderr;
	fflush(stdout);
	fprintf(f, "%%%s-%c-%s, ", fac, sev, ident);
	va_start(ap, fmt);
	vfprintf(f, fmt, ap);
	va_end(ap);
	fputc('\n', f);
	fflush(f);
	v_status = 0x10000000L | v_sevcode(sev);
}

/* a second line of a message: "-FAC-S-IDENT, text" (status unchanged) */
static void v_msg2(const char *fac, char sev, const char *ident, const char *fmt, ...)
{
	va_list ap;
	FILE *f = (sev == 'S' || sev == 'I') ? stdout : stderr;
	fprintf(f, "-%s-%c-%s, ", fac, sev, ident);
	va_start(ap, fmt);
	vfprintf(f, fmt, ap);
	va_end(ap);
	fputc('\n', f);
	fflush(f);
}

/* " \TEXT\" after a parse error, as DCL shows the offending item */
static void v_msg_item(const char *item)
{
	fprintf(stderr, " \\%s\\\n", item);
	fflush(stderr);
}

/* an RMS error for errno, as the second line of a message */
static void v_rms(int e)
{
	switch (e) {
	case ENOENT:  v_msg2("RMS", 'E', "FNF", "file not found"); break;
	case EACCES:  v_msg2("RMS", 'E', "PRV", "insufficient privilege or file protection violation"); break;
	case EEXIST:  v_msg2("RMS", 'E', "FEX", "file already exists, not superseded"); break;
	case ENOTDIR: v_msg2("RMS", 'E', "DNF", "directory not found"); break;
	case ENOSPC:  v_msg2("RMS", 'F', "FUL", "device full (insufficient space for allocation)"); break;
	case EISDIR:  v_msg2("RMS", 'E', "DIR", "error in directory name"); break;
	default:      v_msg2("SYSTEM", 'E', "ERROR", "%s", strerror(e)); break;
	}
}

/* ---------------------------------------------------------------- */
/* times: "22-DEC-2026 13:57:00.00"                                   */
/* ---------------------------------------------------------------- */
static const char *v_mon[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                 "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };

static void v_timestr(time_t t, char *out, int hundredths)
{
	struct tm *tm = localtime(&t);
	if (!tm) { strcpy(out, "17-NOV-1858 00:00:00.00"); return; }
	sprintf(out, "%2d-%s-%04d %02d:%02d:%02d%s", tm->tm_mday, v_mon[tm->tm_mon], tm->tm_year + 1900,
	        tm->tm_hour, tm->tm_min, tm->tm_sec, hundredths ? ".00" : "");
}

/* "22-DEC-2026[:13:57[:00]]", "TODAY", "YESTERDAY", "TOMORROW", "13:57" */
static time_t v_parse_time(const char *s)
{
	struct tm tm;
	time_t now = time(0);
	char m[8];
	int d, y, h = 0, mi = 0, se = 0, i;
	tm = *localtime(&now);
	tm.tm_isdst = -1;
	if (!strcasecmp(s, "TODAY") || !strcasecmp(s, "YESTERDAY") || !strcasecmp(s, "TOMORROW")) {
		tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
		return mktime(&tm) + (!strcasecmp(s, "YESTERDAY") ? -86400L : !strcasecmp(s, "TOMORROW") ? 86400L : 0);
	}
	if (parse_dmy(s, &d, m, sizeof m, &y) && strlen(m) == 3) {
		const char *c = strchr(s, ':');
		for (i = 0; i < 12; i++) if (!strcasecmp(m, v_mon[i])) break;
		if (i == 12) return (time_t)-1;
		if (c) sscanf(c + 1, "%d:%d:%d", &h, &mi, &se);
		else if ((c = strchr(s, ' ')) != 0) sscanf(c + 1, "%d:%d:%d", &h, &mi, &se);
		tm.tm_mday = d; tm.tm_mon = i; tm.tm_year = y < 100 ? y + 100 : y - 1900;
		tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = se;
		return mktime(&tm);
	}
	if (sscanf(s, "%d:%d:%d", &h, &mi, &se) >= 2) {
		tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = se;
		return mktime(&tm);
	}
	return (time_t)-1;
}

/* a delta time "[d ]hh:mm[:ss]" or plain seconds, in seconds */
static long v_parse_delta(const char *s)
{
	long d = 0, h = 0, m = 0, sec = 0;
	const char *sp = strchr(s, ' ');
	if (sp) { d = atol(s); s = sp + 1; }
	if (sscanf(s, "%ld:%ld:%ld", &h, &m, &sec) >= 2) return d * 86400L + h * 3600L + m * 60L + sec;
	return d * 86400L + atol(s);
}

/* ---------------------------------------------------------------- */
/* symbols: local ones per procedure level (seen by deeper levels)    */
/* and global ones; "DIR*ECTORY" names allow abbreviations            */
/* ---------------------------------------------------------------- */
typedef struct {
	char *name;          /* upper case, without the '*' */
	char *value;
	int level;           /* -1: global */
	int minlen;          /* abbreviation: at least this many characters (0: exact) */
	int is_int;          /* assigned with = from an integer */
} v_sym;

#define V_MAXSYM 400
static v_sym v_syms[V_MAXSYM];
static int v_nsym;

static void v_upcase(char *s) { for (; *s; s++) *s = (char)toupper((unsigned char)*s); }

/* the node and user names (SYS$NODE, F$USER, DIRECTORY/OWNER) */
static const char *v_node_name(void)
{
	const char *n = getenv("HOSTNAME");
	return n && *n ? n : "ATARI";
}

static const char *v_user_name(void)
{
	static char u[40];
	const char *n = getenv("USER");
	if (!n || !*n) n = getenv("LOGNAME");
	snprintf(u, sizeof u, "%s", n && *n ? n : "SYSTEM");
	v_upcase(u);
	return u;
}

static int v_sym_matches(const v_sym *y, const char *name)
{
	size_t n = strlen(name);
	if (!y->minlen) return !strcasecmp(y->name, name);
	return n >= (size_t)y->minlen && n <= strlen(y->name) && !strncasecmp(y->name, name, n);
}

/* scope: 0 local or global (locals of this level and outer ones first),
 * 1 only global, 2 only local */
static v_sym *v_sym_find(const char *name, int scope)
{
	int i, lv;
	if (scope != 1)
		for (lv = v_level; lv >= 0; lv--)
			for (i = 0; i < v_nsym; i++)
				if (v_syms[i].level == lv && v_sym_matches(&v_syms[i], name)) return &v_syms[i];
	if (scope != 2)
		for (i = 0; i < v_nsym; i++)
			if (v_syms[i].level < 0 && v_sym_matches(&v_syms[i], name)) return &v_syms[i];
	return 0;
}

static char v_numbuf[2][24];

/* the value of a symbol (with $STATUS and $SEVERITY), or 0 */
static const char *v_sym_value(const char *name, int *is_int)
{
	v_sym *y;
	if (is_int) *is_int = 0;
	if (!strcasecmp(name, "$STATUS")) {
		sprintf(v_numbuf[0], "%%X%08lX", v_status);
		if (is_int) *is_int = 1;
		return v_numbuf[0];
	}
	if (!strcasecmp(name, "$SEVERITY")) {
		sprintf(v_numbuf[1], "%ld", v_status & 7);
		if (is_int) *is_int = 1;
		return v_numbuf[1];
	}
	y = v_sym_find(name, 0);
	if (!y) return 0;
	if (is_int) *is_int = y->is_int;
	return y->value;
}

static void v_sym_set(const char *name, const char *value, int global, int is_int)
{
	char n[64], *star;
	int minlen = 0, i, level = global ? -1 : v_level;
	snprintf(n, sizeof n, "%s", name);
	if ((star = strchr(n, '*')) != 0) {
		minlen = (int)(star - n);
		memmove(star, star + 1, strlen(star));
		if (minlen == 0) minlen = 1;
	}
	v_upcase(n);
	for (i = 0; i < v_nsym; i++)
		if (v_syms[i].level == level && !strcmp(v_syms[i].name, n)) {
			free(v_syms[i].value);
			v_syms[i].value = xstrdup(value);
			v_syms[i].minlen = minlen;
			v_syms[i].is_int = is_int;
			return;
		}
	if (v_nsym == V_MAXSYM) { v_msg("DCL", 'W', "SYMOVF", "no room for symbol definitions"); return; }
	v_syms[v_nsym].name = xstrdup(n);
	v_syms[v_nsym].value = xstrdup(value);
	v_syms[v_nsym].level = level;
	v_syms[v_nsym].minlen = minlen;
	v_syms[v_nsym].is_int = is_int;
	v_nsym++;
}

static int v_sym_del(const char *name, int global)
{
	int i, level = global ? -1 : v_level;
	for (i = 0; i < v_nsym; i++)
		if (v_syms[i].level == level && v_sym_matches(&v_syms[i], name)) {
			free(v_syms[i].name);
			free(v_syms[i].value);
			v_syms[i] = v_syms[--v_nsym];
			return 0;
		}
	return -1;
}

/* a procedure ends: its local symbols go */
static void v_sym_drop_level(int level)
{
	int i;
	for (i = 0; i < v_nsym; i++)
		if (v_syms[i].level >= level) {
			free(v_syms[i].name);
			free(v_syms[i].value);
			v_syms[i--] = v_syms[--v_nsym];
		}
}

/* ---------------------------------------------------------------- */
/* logical names                                                      */
/* ---------------------------------------------------------------- */
typedef struct { char name[64]; char *value; int system; } v_lnm;   /* value malloc'ed */
#define V_MAXLNM 96
static v_lnm v_lnms[V_MAXLNM];
static int v_nlnm;

static v_lnm *v_lnm_find(const char *name)
{
	char n[64];
	int i, len;
	snprintf(n, sizeof n, "%s", name);
	len = strlen(n);
	if (len && n[len - 1] == ':') n[len - 1] = 0;
	/* process names hide the system ones */
	for (i = 0; i < v_nlnm; i++) if (!v_lnms[i].system && !strcasecmp(v_lnms[i].name, n)) return &v_lnms[i];
	for (i = 0; i < v_nlnm; i++) if (v_lnms[i].system && !strcasecmp(v_lnms[i].name, n)) return &v_lnms[i];
	return 0;
}

static const char *v_lnm_get(const char *name)
{
	v_lnm *l = v_lnm_find(name);
	return l ? l->value : 0;
}

static int v_lnm_set(const char *name, const char *value, int system)
{
	char n[64];
	int i, len;
	snprintf(n, sizeof n, "%s", name);
	len = strlen(n);
	if (len && n[len - 1] == ':') n[--len] = 0;
	v_upcase(n);
	for (i = 0; i < v_nlnm; i++)
		if (v_lnms[i].system == system && !strcmp(v_lnms[i].name, n)) {
			free(v_lnms[i].value);
			v_lnms[i].value = xstrdup(value);
			return 1;               /* superseded */
		}
	if (v_nlnm == V_MAXLNM) { v_msg("SYSTEM", 'F', "NOLOGTAB", "no room in the logical name table"); return -1; }
	snprintf(v_lnms[v_nlnm].name, sizeof v_lnms[0].name, "%s", n);
	v_lnms[v_nlnm].value = xstrdup(value);
	v_lnms[v_nlnm].system = system;
	v_nlnm++;
	return 0;
}

static int v_lnm_del(const char *name)
{
	char n[64];
	int i, len;
	snprintf(n, sizeof n, "%s", name);
	len = strlen(n);
	if (len && n[len - 1] == ':') n[len - 1] = 0;
	for (i = 0; i < v_nlnm; i++)
		if (!v_lnms[i].system && !strcasecmp(v_lnms[i].name, n)) {
			free(v_lnms[i].value);
			v_lnms[i] = v_lnms[--v_nlnm];
			return 0;
		}
	return -1;
}

/* ---------------------------------------------------------------- */
/* host paths                                                         */
/* ---------------------------------------------------------------- */
#define V_MAXCOMP 24

/* a host path split into a drive (0 on hosts without drives) and its
 * folders; rel: it was relative to the current folder */
typedef struct {
	int drive;
	int n;
	char comp[V_MAXCOMP][64];
} v_hpath;

static void v_split_host(const char *host, v_hpath *hp)
{
	char t[512], *p, *q;
	int i;
	snprintf(t, sizeof t, "%s", host);
	for (i = 0; t[i]; i++) if (t[i] == '\\') t[i] = '/';
	hp->drive = 0;
	hp->n = 0;
	p = t;
	if (!strncmp(p, "/dev/", 5) && isalpha((unsigned char)p[5]) && (p[6] == '/' || !p[6])) {
		hp->drive = toupper((unsigned char)p[5]);
		p += 6;
	} else if ((p[0] == 'u' || p[0] == 'U') && p[1] == ':' && p[2] == '/' && isalpha((unsigned char)p[3]) &&
	           (p[4] == '/' || !p[4])) {
		hp->drive = toupper((unsigned char)p[3]);
		p += 4;
	} else if (isalpha((unsigned char)p[0]) && p[1] == ':') {
		hp->drive = toupper((unsigned char)p[0]);
		p += 2;
	}
#ifdef __MINT__
	else if (p[0] == '/' && isalpha((unsigned char)p[1]) && (p[2] == '/' || !p[2])) {
		/* "/c/apps": MiNTLib's form of U:\C\APPS */
		hp->drive = toupper((unsigned char)p[1]);
		p += 2;
	}
#endif
	while (*p) {
		while (*p == '/') p++;
		if (!*p) break;
		q = strchr(p, '/');
		if (q) *q = 0;
		if (!strcmp(p, "..")) { if (hp->n) hp->n--; }
		else if (strcmp(p, ".") && hp->n < V_MAXCOMP) snprintf(hp->comp[hp->n++], 64, "%s", p);
		if (!q) break;
		p = q + 1;
	}
}

/* back to a host path, with a trailing '/' (a folder) */
static void v_join_host(const v_hpath *hp, char *out, int max)
{
	int i, n;
#ifdef __MINT__
	n = snprintf(out, max, "%c:/", hp->drive ? hp->drive : 'C');
#else
	n = snprintf(out, max, "/");
#endif
	for (i = 0; i < hp->n && n < max; i++) n += snprintf(out + n, max - n, "%s/", hp->comp[i]);
}

static void v_cwd(v_hpath *hp)
{
	char c[512];
	if (!getcwd(c, sizeof c)) strcpy(c, "/");
	v_split_host(c, hp);
#ifdef __MINT__
	if (!hp->drive) hp->drive = 'A' + Dgetdrv();
#endif
}

static int v_case(int c)
{
#ifdef __MINT__
	return toupper(c);                       /* TOS names are upper case */
#else
	return c;
#endif
}

/* "C:[APPS.MSHELL]" for a folder */
static void v_vms_dir(const v_hpath *hp, char *out, int max)
{
	int i, n;
#ifdef __MINT__
	n = snprintf(out, max, "%c:[", hp->drive ? hp->drive : 'C');
#else
	n = snprintf(out, max, "ROOT:[");
#endif
	if (!hp->n) n += snprintf(out + n, max - n, "000000");
	for (i = 0; i < hp->n && n < max - 2; i++) {
		const char *c;
		if (i) out[n++] = '.';
		for (c = hp->comp[i]; *c && n < max - 2; c++) out[n++] = (char)v_case((unsigned char)*c);
	}
	out[n++] = ']';
	out[n] = 0;
}

static void v_vms_cwd(char *out, int max)
{
	v_hpath hp;
	v_cwd(&hp);
	v_vms_dir(&hp, out, max);
}

/* a host file name as "NAME.TYP;1" (folders: "NAME.DIR;1") */
static void v_vms_name(const char *name, int isdir, char *out, int max)
{
	int n = 0;
	const char *c;
	for (c = name; *c && n < max - 8; c++) out[n++] = (char)v_case((unsigned char)*c);
	out[n] = 0;
	if (isdir) strcat(out, ".DIR");
	else if (!strchr(name, '.')) strcat(out, ".");
	strcat(out, ";1");
}

/* the full VMS specification of a host file */
static void v_vms_spec(const char *host, char *out, int max)
{
	v_hpath hp;
	char d[400], nm[120];
	struct stat st;
	int isdir = stat(host, &st) == 0 && S_ISDIR(st.st_mode);
	const char *b = host, *p;
	char abs[512];
	if (host[0] != '/' && host[0] != '\\' && !(isalpha((unsigned char)host[0]) && host[1] == ':')) {
		char c[400];
		if (!getcwd(c, sizeof c)) strcpy(c, "/");
		snprintf(abs, sizeof abs, "%s/%s", c, host);
		host = abs;
	}
	for (p = host; *p; p++) if ((*p == '/' || *p == '\\') && p[1]) b = p + 1;
	{
		char dirpart[512];
		snprintf(dirpart, sizeof dirpart, "%.*s", (int)(b - host), host);
		v_split_host(dirpart, &hp);
#ifdef __MINT__
		if (!hp.drive) { v_hpath c; v_cwd(&c); hp.drive = c.drive; }
#endif
	}
	v_vms_dir(&hp, d, sizeof d);
	snprintf(nm, sizeof nm, "%s", b);
	if (nm[0] && (nm[strlen(nm) - 1] == '/' || nm[strlen(nm) - 1] == '\\')) nm[strlen(nm) - 1] = 0;
	{
		char vn[140];
		v_vms_name(nm, isdir, vn, sizeof vn);
		snprintf(out, max, "%s%s", d, vn);
	}
}

/* ---------------------------------------------------------------- */
/* VMS file specifications                                            */
/* ---------------------------------------------------------------- */
/* a VMS spec taken apart and resolved to a host folder:
 *   dir      the folder (host form, ends in '/')
 *   name     "NAME.TYP" without the version (may hold * and %)
 *   recurse  the directory had "..." in it
 *   hasdir   a device or directory was given
 *   version  a version was given (";", ";1", ";*") */
typedef struct {
	char dir[512];
	char name[128];
	int recurse, hasdir, version, hasname, hastype;
} v_spec;

/* a logical name translated, again and again, to a spec that starts with
 * a drive (or a host path); 0 for an unknown device */
static int v_translate(const char *in, char *out, int max)
{
	char cur[600];
	int depth;
	snprintf(cur, sizeof cur, "%s", in);
	{
		/* a logical name on its own, without the colon (SET DEFAULT SYS$LOGIN) */
		char n[80];
		const char *semi = strchr(cur, ';');
		snprintf(n, sizeof n, "%.*s", semi ? (int)(semi - cur) : (int)strlen(cur), cur);
		if (!strpbrk(n, ":[]<>/\\.") && v_lnm_get(n)) {
			char t[600];
			snprintf(t, sizeof t, "%s:", n);
			snprintf(cur, sizeof cur, "%s", t);
		}
	}
	for (depth = 0; depth < 10; depth++) {
		char dev[80];
		const char *colon = strchr(cur, ':'), *br = strpbrk(cur, "[<"), *val;
		if (!colon || (br && br < colon) || strchr(cur, '/') || strchr(cur, '\\')) break;
		if (colon[1] == ':') {                    /* NODE:: - this node */
			memmove(cur, colon + 2, strlen(colon + 2) + 1);
			continue;
		}
		snprintf(dev, sizeof dev, "%.*s", (int)(colon - cur), cur);
		if (strlen(dev) == 1 && isalpha((unsigned char)dev[0])) break;      /* a drive */
#ifndef __MINT__
		if (!strcasecmp(dev, "ROOT")) break;                                /* "/" on Unix */
#endif
		val = v_lnm_get(dev);
		if (!val) return 0;
		{
			char rest[600], v[420];
			snprintf(rest, sizeof rest, "%s", colon + 1);
			snprintf(v, sizeof v, "%s", val);
			{
				/* a search list: the first entry */
				char *comma = strchr(v, ',');
				if (comma) *comma = 0;
			}
			if (strchr(v, '/') || strchr(v, '\\')) {
				/* a host path as the value: as a host folder */
				size_t l = strlen(v);
				snprintf(cur, sizeof cur, "%s%s%s", v, (l && v[l - 1] != '/' && v[l - 1] != '\\') ? "/" : "", rest);
				break;
			}
			/* "C:[A.B]" + "[.C]X" or "[C]X": the logical's folder is the root */
			if (v[0] && v[strlen(v) - 1] == ']' && (rest[0] == '[' || rest[0] == '<')) {
				size_t l = strlen(v);
				const char *r = rest + 1;
				if (*r == '.') r++;
				if (!strncmp(r, "000000", 6)) r += 6;
				if (*r == '.') r++;
				if (*r == ']' || *r == '>') snprintf(cur, sizeof cur, "%.*s]%s", (int)(l - 1), v, r + 1);
				else snprintf(cur, sizeof cur, "%.*s.%s", (int)(l - 1), v, r);
				{
					char *gt = strchr(cur, '>');
					if (gt) *gt = ']';
				}
			} else snprintf(cur, sizeof cur, "%s%s", v, rest);
		}
	}
	snprintf(out, max, "%s", cur);
	return 1;
}

/* a path that isn't there as typed: each part looked up without regard
 * to case (for file systems that keep case: MiNT's ext2 and minix) */
static void v_fix_case(char *path, int max)
{
	struct stat st;
	char out[700], part[200];
	const char *p = path;
	int n = 0;
	if (stat(path, &st) == 0) return;
	out[0] = 0;
	/* the start: "C:/", "/" */
	if (isalpha((unsigned char)p[0]) && p[1] == ':') { n = snprintf(out, sizeof out, "%.2s", p); p += 2; }
	if (*p == '/' || *p == '\\') { out[n++] = *p++; out[n] = 0; }
	while (*p) {
		int k = 0, slash;
		while (*p && *p != '/' && *p != '\\' && k < (int)sizeof part - 1) part[k++] = *p++;
		part[k] = 0;
		slash = *p == '/' || *p == '\\';
		if (slash) p++;
		{
			char cand[900];
			snprintf(cand, sizeof cand, "%s%s", out, part);
			if (stat(cand, &st) < 0) {
				DIR *d = opendir(n ? out : ".");
				struct dirent *e;
				if (d) {
					while ((e = readdir(d)) != 0)
						if (!strcasecmp(e->d_name, part)) { snprintf(part, sizeof part, "%s", e->d_name); break; }
					closedir(d);
				}
			}
		}
		n += snprintf(out + n, sizeof out - n, "%s%s", part, slash ? "/" : "");
		if (n >= (int)sizeof out - 2) return;
	}
	snprintf(path, max, "%s", out);
}

/* parse spec; 0 on success, -1 bad syntax, -2 unknown device */
static int v_parse_spec(const char *spec_in, v_spec *sp)
{
	char spec[600], *p, *semi;
	v_hpath hp;
	int have_dev = 0;
	memset(sp, 0, sizeof *sp);
	while (*spec_in == ' ') spec_in++;
	if (!v_translate(spec_in, spec, sizeof spec)) return -2;
	/* the version */
	semi = strrchr(spec, ';');
	if (semi && !strpbrk(semi, "]>/\\")) { sp->version = 1; *semi = 0; }
	/* a host path (with / or \): taken as it is */
	if (strchr(spec, '/') || strchr(spec, '\\')) {
		const char *b = spec, *q;
		for (q = spec; *q; q++) if (*q == '/' || *q == '\\') b = q + 1;
		snprintf(sp->dir, sizeof sp->dir, "%.*s", (int)(b - spec), spec);
		snprintf(sp->name, sizeof sp->name, "%s", b);
		sp->hasdir = 1;
		sp->hasname = b[0] != 0;
		sp->hastype = strchr(b, '.') != 0;
		return 0;
	}
	v_cwd(&hp);
	p = spec;
	/* the device: a drive letter */
	{
		char *colon = strchr(p, ':'), *br = strpbrk(p, "[<");
		if (colon && (!br || colon < br)) {
#ifndef __MINT__
			if (colon - p == 4 && !strncasecmp(p, "ROOT", 4)) { hp.n = 0; have_dev = 1; }
			else
#endif
			if (colon - p == 1 && isalpha((unsigned char)p[0])) {
				int drv = toupper((unsigned char)p[0]);
#ifdef __MINT__
				if (drv != hp.drive) {
					/* that drive's own current folder */
					char c[400];
					hp.drive = drv;
					hp.n = 0;
					if (Dgetpath(c, drv - 'A' + 1) == 0) {
						v_hpath t;
						v_split_host(c, &t);
						memcpy(hp.comp, t.comp, sizeof hp.comp);
						hp.n = t.n;
					}
				}
#else
				(void)drv;
				hp.n = 0;
#endif
				have_dev = 1;
			} else return -2;
			p = colon + 1;
		}
	}
	/* the directory */
	if (*p == '[' || *p == '<') {
		char close = *p == '[' ? ']' : '>', *e = strchr(p, close), d[400], *c;
		int first = 1;
		if (!e) return -1;
		snprintf(d, sizeof d, "%.*s", (int)(e - p - 1), p + 1);
		p = e + 1;
		sp->hasdir = 1;
		c = d;
		if (!strncmp(c, "...", 3)) {
			/* [...]: from here down */
			sp->recurse = 1;
			c += 3;
			if (*c == '.') c++;
		} else if (*c == '.' || *c == '-') {
			/* relative: [.SUB], [-], [-.SUB] */
			while (*c == '-') {
				if (hp.n) hp.n--;
				c++;
				if (*c == '.') c++;
			}
			if (*c == '.') c++;
		} else if (*c) hp.n = 0;                       /* [A.B] from the root */
		while (*c) {
			char comp[64];
			int k = 0;
			if (!strncmp(c, "...", 3)) { sp->recurse = 1; c += 3; if (*c == '.') c++; continue; }
			while (*c && *c != '.' && k < 63) comp[k++] = *c++;
			comp[k] = 0;
			if (*c == '.') {
				c++;
				if (!strncmp(c, "..", 2)) { c--; }           /* "A..." */
			}
			if (!k) continue;
			if (first && !strcmp(comp, "000000")) { hp.n = 0; first = 0; continue; }
			first = 0;
			if (hp.n < V_MAXCOMP) snprintf(hp.comp[hp.n++], 64, "%s", comp);
		}
	} else if (have_dev) sp->hasdir = 1;
	v_join_host(&hp, sp->dir, sizeof sp->dir);
	v_fix_case(sp->dir, sizeof sp->dir);
	snprintf(sp->name, sizeof sp->name, "%s", p);
	sp->hasname = p[0] != 0;
	sp->hastype = strchr(p, '.') != 0;
	return 0;
}

static int v_exists(const char *h);

static int v_has_wild(const char *s) { return strchr(s, '*') || strchr(s, '%'); }

/* VMS wildcard match of a name ("NAME.TYP"), without regard to case */
static int v_wmatch(const char *pat, const char *s)
{
	for (; *pat; pat++, s++) {
		if (*pat == '*') {
			while (pat[1] == '*') pat++;
			if (!pat[1]) return 1;
			for (; *s; s++) if (v_wmatch(pat + 1, s)) return 1;
			return v_wmatch(pat + 1, s);
		}
		if (!*s) return 0;
		if (*pat != '%' && toupper((unsigned char)*pat) != toupper((unsigned char)*s)) return 0;
	}
	return *s == 0;
}

/* name and type matched as VMS does: "*" alone is "*." unless a type
 * default applies, "README" is "README." */
static int v_name_match(const char *pat, const char *name, int isdir)
{
	char n[140];
	snprintf(n, sizeof n, "%s%s", name, isdir ? ".DIR" : strchr(name, '.') ? "" : ".");
	return v_wmatch(pat, n);
}

/* a spec with the parts that are missing taken from a default
 * ("*.*", ".COM", ...) */
static void v_apply_default(v_spec *sp, const char *def)
{
	const char *dot = strchr(def, '.');
	char nm[128];
	if (!sp->hasname) {
		snprintf(sp->name, sizeof sp->name, "%s", def);
		sp->hasname = 1;
		sp->hastype = dot != 0;
		return;
	}
	if (!sp->hastype && dot) {
		snprintf(nm, sizeof nm, "%s%s", sp->name, dot);
		snprintf(sp->name, sizeof sp->name, "%s", nm);
		sp->hastype = 1;
	}
}

/* every file matching sp (host paths), sorted; folders as found when
 * dirs is set; "..." looks into the sub-folders too */
static void v_glob_dir(const char *dir, const char *pat, int recurse, int dirs, strlist *out)
{
	DIR *d = opendir(dir[0] ? dir : ".");
	struct dirent *e;
	strlist subs, mine;
	int i;
	if (!d) return;
	linit(&subs);
	linit(&mine);
	while ((e = readdir(d)) != 0) {
		char full[600];
		struct stat st;
		int isdir;
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		snprintf(full, sizeof full, "%s%s", dir, e->d_name);
		isdir = stat(full, &st) == 0 && S_ISDIR(st.st_mode);
		if (isdir && recurse) ladd(&subs, xstrdup(full));
		if (isdir && !dirs) continue;
		if (v_name_match(pat, e->d_name, isdir)) ladd(&mine, xstrdup(full));
	}
	closedir(d);
	if (mine.n > 1) qsort(mine.v, mine.n, sizeof(char *), lcmp);
	for (i = 0; i < mine.n; i++) ladd(out, mine.v[i]);
	free(mine.v);
	if (subs.n > 1) qsort(subs.v, subs.n, sizeof(char *), lcmp);
	for (i = 0; i < subs.n; i++) {
		char sd[620];
		snprintf(sd, sizeof sd, "%s/", subs.v[i]);
		v_glob_dir(sd, pat, 1, dirs, out);
	}
	lfree(&subs);
}

/* resolve one spec (with default) to host files.  Without wildcards the
 * one file is returned whether or not it exists.  Returns the count,
 * -1 bad syntax, -2 unknown device */
static int v_expand(const char *spec, const char *def, int dirs, strlist *out)
{
	v_spec sp;
	int r = v_parse_spec(spec, &sp), before = out->n;
	if (r < 0) return r;
	if (def) v_apply_default(&sp, def);
	if (!sp.hasname) {
		ladd(out, xstrdup(sp.dir));
		return 1;
	}
	if (!v_has_wild(sp.name) && !sp.recurse) {
		char full[700];
		/* "NAME.DIR" is the folder NAME */
		size_t l = strlen(sp.name);
		if (l > 4 && !strcasecmp(sp.name + l - 4, ".DIR")) {
			char f2[700];
			struct stat st;
			snprintf(f2, sizeof f2, "%s%.*s", sp.dir, (int)(l - 4), sp.name);
			if (stat(f2, &st) == 0 && S_ISDIR(st.st_mode)) { ladd(out, xstrdup(f2)); return 1; }
		}
		if (l && sp.name[l - 1] == '.') sp.name[l - 1] = 0;   /* "README." */
		snprintf(full, sizeof full, "%s%s", sp.dir, sp.name);
		if (!v_exists(full)) {
			/* a file system that keeps case (MiNT's ext2, minix): the
			 * name in any case */
			DIR *d = opendir(sp.dir[0] ? sp.dir : ".");
			struct dirent *e;
			if (d) {
				while ((e = readdir(d)) != 0)
					if (!strcasecmp(e->d_name, sp.name)) { snprintf(full, sizeof full, "%s%s", sp.dir, e->d_name); break; }
				closedir(d);
			}
		}
		ladd(out, xstrdup(full));
		return 1;
	}
	v_glob_dir(sp.dir, sp.name, sp.recurse, dirs, out);
	return out->n - before;
}

/* the host path of one file spec (no wildcards); 0 with a message */
static char *v_host_path(const char *spec, const char *def, const char *fac)
{
	v_spec sp;
	int r = v_parse_spec(spec, &sp);
	char full[700];
	if (*spec == '_') spec++;
	if (!strcasecmp(spec, "NL:") || !strcasecmp(spec, "NLA0:")) return xstrdup("/dev/null");  /* the null device */
	if (r == -2) {
		v_msg(fac, 'E', "OPENIN", "error opening %s as input", spec);
		v_msg2("RMS", 'F', "DEV", "error in device name or inappropriate device type for operation");
		return 0;
	}
	if (r < 0) {
		v_msg(fac, 'E', "SYNTAX", "error parsing %s", spec);
		v_msg2("RMS", 'F', "DIR", "error in directory name");
		return 0;
	}
	if (def) v_apply_default(&sp, def);
	{
		size_t l = strlen(sp.name);
		if (l > 4 && !strcasecmp(sp.name + l - 4, ".DIR")) sp.name[l - 4] = 0;
		else if (l && sp.name[l - 1] == '.') sp.name[l - 1] = 0;
	}
	snprintf(full, sizeof full, "%s%s", sp.dir, sp.name);
	v_fix_case(full, sizeof full);
	return xstrdup(full);
}

static int v_is_dir(const char *h)
{
	struct stat st;
	return stat(h, &st) == 0 && S_ISDIR(st.st_mode);
}

static int v_exists(const char *h)
{
	struct stat st;
	return stat(h, &st) == 0;
}

/* a VMS folder spec for a logical name's value from a host folder */
static void v_host_to_vmsdir(const char *host, char *out, int max)
{
	v_hpath hp;
	v_split_host(host, &hp);
#ifdef __MINT__
	if (!hp.drive) { v_hpath c; v_cwd(&c); hp.drive = c.drive; }
#endif
	v_vms_dir(&hp, out, max);
}

/* single quotes for a command line run by msh */
static void v_shq(str *o, const char *s)
{
	sadd(o, '\'');
	for (; *s; s++) {
		if (*s == '\'') sadds(o, "'\\''");
		else sadd(o, *s);
	}
	sadd(o, '\'');
}

/* run an msh command line; DCL status from its exit code */
static int v_run_msh(const char *line)
{
	int rc = run_line(line);
	v_status = rc == 0 ? V_SUCCESS : 0x10000000L | V_ERROR;
	return rc;
}
