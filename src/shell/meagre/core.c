/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * core.c - MeagREDOS personality for msh: faults, MeagRE-style paths and
 * assigns, MeagREDOS pattern matching and ReadArgs() templates.
 *
 * Included into msh.c (it uses the shell's small utilities).
 *
 * Paths
 *   NAME:rest   NAME is an assign (ASSIGN), a device DF0: DF1: (A: B:),
 *               DH0: DH1: ... (C: D: ...), RAM:, or a volume label
 *   X:rest      a single letter is always the Atari/MiNT drive X
 *   :rest       the root of the current drive
 *   /           (leading) the parent directory, // its parent, ...
 *   a//b        a/../b
 *   C:\X\Y      TOS paths are accepted too
 */

#define A_WARN   5
#define A_ERROR 10
#define A_FAIL  20

static long a_result2;                /* "IoErr()" of the last failure */
static int  a_rc;                     /* RC of the last command */
static char a_base[400];              /* the MSHELL folder (with MSH.TTP), ends in '/' */

/* ---------------------------------------------------------------- */
/* faults                                                            */
/* ---------------------------------------------------------------- */
static const struct { short code; const char *text; } a_faults[] = {
	{ 103, "not enough memory available" },
	{ 105, "process table full" },
	{ 114, "bad template" },
	{ 115, "bad number" },
	{ 116, "required argument missing" },
	{ 117, "value after keyword missing" },
	{ 118, "wrong number of arguments" },
	{ 119, "unmatched quotes" },
	{ 120, "argument line invalid or too long" },
	{ 121, "file is not executable" },
	{ 122, "invalid resident library during load" },
	{ 202, "object is in use" },
	{ 203, "object already exists" },
	{ 204, "directory not found" },
	{ 205, "object not found" },
	{ 206, "invalid window description" },
	{ 207, "object too large" },
	{ 209, "packet request type unknown" },
	{ 210, "object name invalid" },
	{ 211, "invalid object lock" },
	{ 212, "object is not of required type" },
	{ 213, "disk not validated" },
	{ 214, "disk is write-protected" },
	{ 215, "rename across devices attempted" },
	{ 216, "directory not empty" },
	{ 217, "too many levels" },
	{ 218, "device (or volume) is not mounted" },
	{ 219, "seek error" },
	{ 220, "comment is too long" },
	{ 221, "disk is full" },
	{ 222, "object is protected from deletion" },
	{ 223, "file is write protected" },
	{ 224, "file is read protected" },
	{ 225, "not a valid DOS disk" },
	{ 226, "no disk in drive" },
	{ 232, "no more entries in directory" },
	{ 233, "object is soft linked" },
	{ 234, "object is linked" },
	{ 235, "bad hunk" },
	{ 236, "function not implemented" },
	{ 240, "record not locked" },
	{ 241, "lock collision" },
	{ 243, "lock timeout" },
	{ 303, "buffer overflow" },
	{ 304, "***Break" },
	{ 305, "file not executable" },
	{ 0, 0 }
};

/* errno values are kept as 10000 + errno when there is no MeagREDOS code */
static long a_errno_code(int e)
{
	switch (e) {
	case ENOENT:    return 205;
	case EEXIST:    return 203;
	case ENOTDIR:   return 212;
	case EISDIR:    return 212;
	case EACCES:
	case EPERM:     return 223;
	case ENOTEMPTY: return 216;
	case EXDEV:     return 215;
	case ENOSPC:    return 221;
	case EROFS:     return 214;
	case ENOMEM:    return 103;
	case EBUSY:     return 202;
	case ENAMETOOLONG: return 210;
	case ENOEXEC:   return 121;
	case ELOOP:     return 217;
	case EINVAL:    return 210;
	case ENOSYS:    return 236;
	}
	return 10000 + e;
}

static const char *a_fault_text(long code)
{
	int i;
	static char buf[48];
	if (code >= 10000) return strerror((int)(code - 10000));
	for (i = 0; a_faults[i].code; i++) if (a_faults[i].code == code) return a_faults[i].text;
	sprintf(buf, "error %ld", code);
	return buf;
}

/* "hdr: fault text" on stderr, and remember it for WHY */
static void a_fault(const char *hdr, long code)
{
	a_result2 = code;
	fflush(stdout);
	if (hdr && *hdr) fprintf(stderr, "%s: %s\n", hdr, a_fault_text(code));
	else fprintf(stderr, "%s\n", a_fault_text(code));
	fflush(stderr);
}

static void a_fault_errno(const char *hdr) { a_fault(hdr, a_errno_code(errno)); }

/* Ctrl-C check for long-running commands (prints ***Break).  a_broken
 * keeps it for the scripts running the command: they all stop. */
static int a_broken;
static int a_break(void)
{
	if (!got_int) return 0;
	got_int = 0;
	a_broken = 1;
	fflush(stdout);
	fprintf(stderr, "***Break\n");
	a_result2 = 304;
	return 1;
}

/* case-insensitive compare helpers */
static int a_eq(const char *a, const char *b) { return strcasecmp(a, b) == 0; }

/* ---------------------------------------------------------------- */
/* local helpers for files                                           */
/* ---------------------------------------------------------------- */
static char *a_strcat3(const char *a, const char *b, const char *c)
{
	char *r = xmalloc(strlen(a) + strlen(b) + strlen(c) + 1);
	strcpy(r, a); strcat(r, b); strcat(r, c);
	return r;
}

static int a_is_dir(const char *host)
{
	struct stat st;
	return stat(host, &st) == 0 && S_ISDIR(st.st_mode);
}

static int a_exists(const char *host)
{
	struct stat st;
	return stat(host, &st) == 0;
}

/* read a small text file; returns length or -1 */
static int read_file_small(const char *fn, char *buf, int max)
{
	int fd = open(fn, O_RDONLY), n;
	if (fd < 0) return -1;
	n = read(fd, buf, max - 1);
	close(fd);
	if (n < 0) n = 0;
	buf[n] = 0;
	return n;
}

/* host path + name */
static char *a_join(const char *dir, const char *name)
{
	size_t l = strlen(dir);
	if (!l || !strcmp(dir, ".")) return xstrdup(name);
	if (dir[l - 1] == '/' || dir[l - 1] == '\\' || dir[l - 1] == ':') return a_strcat3(dir, "", name);
	return a_strcat3(dir, "/", name);
}

/* ---------------------------------------------------------------- */
/* assigns (kept in ASSIGN.LST in the MSHELL folder, so every shell  */
/* sees the same ones, as on the MeagRE)                              */
/* ---------------------------------------------------------------- */
#define A_MAXASSIGN 48
typedef struct { char name[32]; char *target; } a_assign;   /* target malloc'ed */
static a_assign a_assigns[A_MAXASSIGN];
static int a_nassign;
static int a_assigns_loaded;

static void a_assign_file(char *out, int max) { snprintf(out, max, "%sASSIGN.LST", a_base); }

static void a_load_assigns(void)
{
	char fn[450], line[400];
	FILE *f;
	while (a_nassign > 0) free(a_assigns[--a_nassign].target);
	a_assigns_loaded = 1;
	a_assign_file(fn, sizeof fn);
	if (!(f = fopen(fn, "r"))) return;
	while (fgets(line, sizeof line, f) && a_nassign < A_MAXASSIGN) {
		char *eq = strchr(line, '='), *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		if (!eq || line[0] == '#') continue;
		*eq = 0;
		snprintf(a_assigns[a_nassign].name, sizeof a_assigns[0].name, "%s", line);
		a_assigns[a_nassign].target = xstrdup(eq + 1);
		a_nassign++;
	}
	fclose(f);
}

static int a_save_assigns(void)
{
	char fn[450];
	FILE *f;
	int i;
	a_assign_file(fn, sizeof fn);
	if (!(f = fopen(fn, "w"))) return -1;
	fprintf(f, "# assigns made with the ASSIGN command (NAME=target;target...)\n");
	for (i = 0; i < a_nassign; i++) fprintf(f, "%s=%s\n", a_assigns[i].name, a_assigns[i].target);
	fclose(f);
	return 0;
}

static a_assign *a_find_assign(const char *name, int len)
{
	int i;
	if (!a_assigns_loaded) a_load_assigns();
	for (i = 0; i < a_nassign; i++)
		if ((int)strlen(a_assigns[i].name) == len && !strncasecmp(a_assigns[i].name, name, len))
			return &a_assigns[i];
	return 0;
}

/* built-in names: SYS: (the MSHELL folder), ENV:, ENVARC:, S:-style
 * folders live under SYS:, RAM: and T: are the temporary folder */
static const char *a_tmpdir(void)
{
	const char *t = getenv("TMPDIR");
	if (!t || !*t) t = getenv("TEMP");
#ifdef __MINT__
	if (!t || !*t) t = a_is_dir("u:/ram") ? "u:/ram" : a_is_dir("u:/tmp") ? "u:/tmp" : "c:/";
#else
	if (!t || !*t) t = "/tmp";
#endif
	return t;
}

/* RAM:'s folder: MSHELL's RAM disk (RAMFS) when there is one - U:\RAM,
 * or the drive it took when MiNT loaded it at boot, whose label is RAM -
 * else the temporary folder.  Worked out once. */
static int a_drive_label(int letter, char *out, int max);
static char a_ram[300];
static int a_ram_disk;                   /* RAM: is a RAM disk (not the temporary folder) */

static const char *a_ramdir(void)
{
	if (a_ram[0]) return a_ram;
	a_ram_disk = 0;
#ifdef __MINT__
	if (!is_magic()) {
		if (a_is_dir("u:/ram")) strcpy(a_ram, "u:/ram");
		else {
			long map = Drvmap();
			int d;
			for (d = 'R' - 'A'; d >= 'D' - 'A' && !a_ram[0]; d--) {
				char lab[16];
				if (!(map & (1L << d))) continue;
				/* (MiNT 1.08 has no Dreadlabel: a_drive_label falls back
				 * to Fsfirst for the label, as TOS does) */
				if (a_drive_label('A' + d, lab, sizeof lab) && !strcasecmp(lab, "RAM"))
					sprintf(a_ram, "%c:", 'a' + d);
			}
		}
	}
#endif
	if (a_ram[0]) a_ram_disk = 1;
	else snprintf(a_ram, sizeof a_ram, "%s", a_tmpdir());
	return a_ram;
}

/* host directory for a built-in device name, or 0 */
static char *a_builtin_device(const char *name, int len, char *buf, int max)
{
	char n[16];
	if (len >= (int)sizeof n) return 0;
	memcpy(n, name, len);
	n[len] = 0;
	if (a_eq(n, "SYS")) { snprintf(buf, max, "%s", a_base); return buf; }
	if (a_eq(n, "ENV") || a_eq(n, "ENVARC")) { snprintf(buf, max, "%sENV/", a_base); return buf; }
	if (a_eq(n, "UNIX")) { snprintf(buf, max, "%sBIN/", a_base); return buf; }   /* the Unix commands */
	if (a_eq(n, "RAM")) { snprintf(buf, max, "%s/", a_ramdir()); return buf; }
	/* DF0: DF1: are the floppies, DH0: DH1: ... the hard disk partitions */
	if (len == 3 && (!strncasecmp(n, "DF", 2) || !strncasecmp(n, "DH", 2)) && isdigit((unsigned char)n[2])) {
		int letter = (toupper((unsigned char)n[1]) == 'F' ? 'A' : 'C') + (n[2] - '0');
#ifdef __MINT__
		snprintf(buf, max, "%c:/", letter);
#else
		(void)letter;
		snprintf(buf, max, "/");
#endif
		return buf;
	}
	return 0;
}

/* volume label of drive letter (MiNT), 0 if none */
static int a_drive_label(int letter, char *out, int max)
{
#ifdef __MINT__
	char root[8];
	_DTA dta, *old;
	long r;
	out[0] = 0;
	sprintf(root, "%c:\\", letter);
	if (Dreadlabel(root, out, max) == 0 && out[0]) return 1;
	old = Fgetdta();
	Fsetdta(&dta);
	sprintf(root, "%c:\\*.*", letter);
	r = Fsfirst(root, 0x08);
	Fsetdta(old);
	if (r == 0) {
		char *dot;
		snprintf(out, max, "%s", dta.dta_name);
		if ((dot = strchr(out, '.')) != 0) memmove(dot, dot + 1, strlen(dot));  /* "WORK.DSK" -> "WORKDSK" */
		return out[0] != 0;
	}
	return 0;
#else
	(void)letter; (void)max;
	out[0] = 0;
	return 0;
#endif
}

static long a_drvmap(void)
{
#ifdef __MINT__
	return Drvmap();
#else
	return 1L << 2;           /* host: pretend C: */
#endif
}

/* host directory for a volume name, or 0 */
static char *a_volume_dir(const char *name, int len, char *buf, int max)
{
	long map = a_drvmap();
	int d;
	for (d = 0; d < 32; d++) {
		char lab[64];
		if (!(map & (1L << d)) || d == 0 || d == 1) continue;   /* don't spin up floppies */
		if (a_drive_label('A' + d, lab, sizeof lab) && (int)strlen(lab) == len && !strncasecmp(lab, name, len)) {
#ifdef __MINT__
			snprintf(buf, max, "%c:/", 'A' + d);
#else
			snprintf(buf, max, "/");
#endif
			return buf;
		}
	}
	return 0;
}

/* root of the current drive */
static void a_current_root(char *buf, int max)
{
#ifdef __MINT__
	char cwd[300];
	if (getcwd(cwd, sizeof cwd) && !strncmp(cwd, "/dev/", 5) && cwd[5] && (cwd[6] == '/' || !cwd[6]))
		snprintf(buf, max, "%c:/", toupper((unsigned char)cwd[5]));
	else if (getcwd(cwd, sizeof cwd) && cwd[0] && cwd[1] == ':')
		snprintf(buf, max, "%c:/", toupper((unsigned char)cwd[0]));
	else snprintf(buf, max, "%c:/", 'A' + (int)Dgetdrv());
#else
	snprintf(buf, max, "/");
#endif
}

/* append the MeagRE relative part rest to o (host form): components
 * separated by '/', an empty one (except a trailing one) means parent */
static void a_rel(str *o, const char *rest)
{
	const char *p = rest;
	if (!*p) return;
	for (;;) {
		const char *e = strchr(p, '/');
		int n = e ? (int)(e - p) : (int)strlen(p);
		if (n == 0 && !e) break;
		if (o->len && o->s[o->len - 1] != '/' && o->s[o->len - 1] != ':') sadd(o, '/');
		if (n == 0) sadds(o, "..");
		else while (n--) sadd(o, *p++);
		if (!e) break;
		p = e + 1;
	}
}

/*
 * Translate an MeagRE-style path to a host path (malloc'ed).  Returns 0
 * (and sets a_result2) if a device name is unknown.
 */
static char *a_path(const char *ap)
{
	char tmp[600], dbuf[420];
	const char *colon, *rest, *dev;
	str o;
	int i, plen;

	/* TOS backslashes become slashes */
	snprintf(tmp, sizeof tmp, "%s", ap);
	for (i = 0; tmp[i]; i++) if (tmp[i] == '\\') tmp[i] = '/';
	colon = strchr(tmp, ':');
	if (colon && strchr(tmp, '/') && strchr(tmp, '/') < colon) colon = 0;   /* "a/b:c" */
	sinit(&o);
	if (!colon) {
		a_rel(&o, tmp);
		if (!o.len) sadd(&o, '.');
		return o.s;
	}
	plen = colon - tmp;
	rest = colon + 1;
	while (*rest == '/') rest++;                 /* "C:/x", "C:\x": from the root */
	if (plen == 0) {
		a_current_root(dbuf, sizeof dbuf);
		dev = dbuf;
	} else if (plen == 1 && isalpha((unsigned char)tmp[0])) {
		int L = toupper((unsigned char)tmp[0]);
		/* a drive - unless there is no such drive and it is one of
		 * MeagREDOS's own S: (scripts), L: or T: (temporary files) */
		if (!(a_drvmap() & (1L << (L - 'A'))) && (L == 'S' || L == 'L'))
			snprintf(dbuf, sizeof dbuf, "%s%c/", a_base, L);
		else if (!(a_drvmap() & (1L << (L - 'A'))) && L == 'T')
			snprintf(dbuf, sizeof dbuf, "%s/", a_tmpdir());
		else
#ifdef __MINT__
			snprintf(dbuf, sizeof dbuf, "%c:/", L);
#else
			snprintf(dbuf, sizeof dbuf, "/");
#endif
		dev = dbuf;
	} else {
		a_assign *as = a_find_assign(tmp, plen);
		if (as) {
			const char *semi = strchr(as->target, ';');
			char t1[320];
			char *h;
			snprintf(t1, sizeof t1, "%.*s", semi ? (int)(semi - as->target) : (int)strlen(as->target), as->target);
			h = a_path(t1);                       /* targets are stored in MeagRE form */
			if (!h) { free(o.s); return 0; }
			snprintf(dbuf, sizeof dbuf, "%s%s", h, h[strlen(h) - 1] == '/' || h[strlen(h) - 1] == ':' ? "" : "/");
			free(h);
			dev = dbuf;
		} else if (!(dev = a_builtin_device(tmp, plen, dbuf, sizeof dbuf)) &&
		           !(dev = a_volume_dir(tmp, plen, dbuf, sizeof dbuf))) {
			free(o.s);
			a_result2 = 218;
			return 0;
		}
	}
	sadds(&o, dev);
	a_rel(&o, rest);
	return o.s;
}

/* a_path() that prints "hdr: device (or volume) is not mounted" */
static char *a_path_or_fault(const char *ap, const char *hdr)
{
	char *h = a_path(ap);
	if (!h) {
		char b[300];
		snprintf(b, sizeof b, "%s: %s", hdr, ap);
		a_fault(b, 218);
	}
	return h;
}

/* does word start with a known device / assign / volume name ("NAME:")? */
static int a_has_device(const char *w)
{
	const char *c = strchr(w, ':');
	char buf[420];
	int n;
	if (!c || c == w) return c == w;
	n = c - w;
	if (strchr(w, '/') && strchr(w, '/') < c) return 0;
	if (n == 1) return isalpha((unsigned char)w[0]);
	return a_find_assign(w, n) || a_builtin_device(w, n, buf, sizeof buf);
}

/* host path -> display form ("C:apps/mshell") */
static void a_display(const char *host, char *out, int max)
{
	char tmp[600];
	int i;
	snprintf(tmp, sizeof tmp, "%s", host);
	for (i = 0; tmp[i]; i++) if (tmp[i] == '\\') tmp[i] = '/';
#ifdef __MINT__
	if (!strncmp(tmp, "/dev/", 5) && isalpha((unsigned char)tmp[5]) && (tmp[6] == '/' || !tmp[6])) {
		snprintf(out, max, "%c:%s", toupper((unsigned char)tmp[5]), tmp[6] ? tmp + 7 : "");
		return;
	}
	if (isalpha((unsigned char)tmp[0]) && tmp[1] == ':') {
		snprintf(out, max, "%c:%s", toupper((unsigned char)tmp[0]), tmp[2] == '/' ? tmp + 3 : tmp + 2);
		return;
	}
	if (tmp[0] == '/') { snprintf(out, max, "U:%s", tmp + 1); return; }
#else
	if (tmp[0] == '/') { snprintf(out, max, ":%s", tmp + 1); return; }   /* host: root of the "drive" */
#endif
	snprintf(out, max, "%s", tmp);
}

static void a_cwd_display(char *out, int max)
{
	char cwd[512];
	if (!getcwd(cwd, sizeof cwd)) { snprintf(out, max, "?"); return; }
	a_display(cwd, out, max);
}

/* last component of an MeagRE or host path */
static const char *a_file_part(const char *p)
{
	const char *b = p;
	for (; *p; p++) if (*p == '/' || *p == '\\' || *p == ':') b = p + 1;
	return b;
}

/* "HH:MM[:SS]" into tm */
static int a_parse_time(const char *s, struct tm *tm)
{
	int h, m, sec = 0;
	if (sscanf(s, "%d:%d:%d", &h, &m, &sec) < 2 || h > 23 || m > 59 || sec > 59) return -1;
	tm->tm_hour = h; tm->tm_min = m; tm->tm_sec = sec;
	return 0;
}

/* ---------------------------------------------------------------- */
/* MeagREDOS patterns: ? #x #? (a|b) ~x [a-z] [~a-z] % 'x, and * = #?  */
/* ---------------------------------------------------------------- */
static int a_is_pattern(const char *s)
{
	for (; *s; s++) {
		if (*s == '\'' && s[1]) { s++; continue; }
		if (strchr("?#()|~[]%*", *s)) return 1;
	}
	return 0;
}

/* end of the pattern element starting at p (one char, ?, [..], (..), 'x) */
static const char *a_elem_end(const char *p, const char *pend)
{
	if (p >= pend) return p;
	if (*p == '\'' && p + 1 < pend) return p + 2;
	if (*p == '[') {
		const char *q = p + 1;
		while (q < pend && *q != ']') q++;
		return q < pend ? q + 1 : pend;
	}
	if (*p == '(') {
		int depth = 0;
		const char *q = p;
		for (; q < pend; q++) {
			if (*q == '\'' && q + 1 < pend) { q++; continue; }
			if (*q == '(') depth++;
			else if (*q == ')' && --depth == 0) return q + 1;
		}
		return pend;
	}
	if ((*p == '#' || *p == '~') && p + 1 < pend) return a_elem_end(p + 1, pend);
	return p + 1;
}

static int a_cheq(int a, int b) { return tolower((unsigned char)a) == tolower((unsigned char)b); }

static int a_match_r(const char *p, const char *pend, const char *s, const char *send, int depth);

/* does the sequence p..pend match exactly s..send? */
static int a_match_r(const char *p, const char *pend, const char *s, const char *send, int depth)
{
	if (depth > 200) return 0;
	while (p < pend) {
		const char *e = a_elem_end(p, pend);
		switch (*p) {
		case '%':
			p++;
			continue;
		case '?':
			if (s >= send) return 0;
			s++; p++;
			continue;
		case '*': {                            /* same as #? */
			const char *t;
			for (t = send; t >= s; t--) if (a_match_r(p + 1, pend, t, send, depth + 1)) return 1;
			return 0;
		}
		case '#': {                            /* zero or more of the next element */
			const char *el = p + 1, *eend = e, *t;
			if (a_match_r(e, pend, s, send, depth + 1)) return 1;
			for (t = s + 1; t <= send; t++)
				if (a_match_r(el, eend, s, t, depth + 1) && a_match_r(p, pend, t, send, depth + 1)) return 1;
			return 0;
		}
		case '~': {                            /* anything the next element doesn't match */
			const char *el = p + 1, *t;
			for (t = send; t >= s; t--)
				if (!a_match_r(el, e, s, t, depth + 1) && a_match_r(e, pend, t, send, depth + 1)) return 1;
			return 0;
		}
		case '(': {                            /* alternatives a|b|c */
			const char *a = p + 1, *q, *close = e - 1;
			int lvl = 0;
			for (q = a; q <= close; q++) {
				if (q < close && *q == '\'') { q++; continue; }
				if (q < close && *q == '(') lvl++;
				else if (q < close && *q == ')') lvl--;
				else if (q == close || (*q == '|' && lvl == 0)) {
					const char *t;
					for (t = s; t <= send; t++)
						if (a_match_r(a, q, s, t, depth + 1) && a_match_r(e, pend, t, send, depth + 1)) return 1;
					a = q + 1;
				}
			}
			return 0;
		}
		case '[': {
			const char *q = p + 1, *cend = e - 1;
			int neg = 0, ok = 0;
			if (s >= send) return 0;
			if (q < cend && *q == '~') { neg = 1; q++; }
			for (; q < cend; q++) {
				if (q + 2 < cend && q[1] == '-') {
					int lo = tolower((unsigned char)q[0]), hi = tolower((unsigned char)q[2]), c = tolower((unsigned char)*s);
					if (c >= lo && c <= hi) ok = 1;
					q += 2;
				} else if (a_cheq(*q, *s)) ok = 1;
			}
			if (ok == neg) return 0;
			s++; p = e;
			continue;
		}
		case '\'':
			if (p + 1 < pend) {
				if (s >= send || !a_cheq(p[1], *s)) return 0;
				s++; p += 2;
				continue;
			}
			/* fall through */
		default:
			if (s >= send || !a_cheq(*p, *s)) return 0;
			s++; p++;
		}
	}
	return s == send;
}

static int a_match(const char *pat, const char *name)
{
	return a_match_r(pat, pat + strlen(pat), name, name + strlen(name), 0);
}

/* expand an MeagRE argument with a pattern in its last part; adds the
 * matches (in MeagRE form, sorted) to out and returns their number */
static int a_expand_pattern(const char *arg, strlist *out)
{
	const char *fp = a_file_part(arg);
	char dirpart[400], *host;
	DIR *d;
	struct dirent *e;
	int n = 0, start = out->n;
	snprintf(dirpart, sizeof dirpart, "%.*s", (int)(fp - arg), arg);
	host = a_path(dirpart[0] ? dirpart : "");
	if (!host) return 0;
	if (!*host) { free(host); host = xstrdup("."); }
	d = opendir(host);
	free(host);
	if (!d) return 0;
	while ((e = readdir(d)) != 0) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		if (a_match(fp, e->d_name)) { ladd(out, a_strcat3(dirpart, "", e->d_name)); n++; }
	}
	closedir(d);
	if (n > 1) qsort(out->v + start, n, sizeof(char *), lcmp);
	return n;
}

/* ---------------------------------------------------------------- */
/* argument line tokens (MeagREDOS quoting: "...", with *N *E *" **)  */
/* ---------------------------------------------------------------- */
typedef struct {
	char *text;          /* unquoted text */
	int quoted;
	int start, end;      /* offsets in the line */
} a_tok;

static int a_tokenize(const char *line, a_tok **out)
{
	int n = 0, cap = 16;
	const char *p = line;
	a_tok *t = xmalloc(cap * sizeof *t);
	for (;;) {
		str w;
		int q = 0;
		while (*p == ' ' || *p == '\t') p++;
		if (!*p) break;
		if (n + 1 >= cap) {
			a_tok *nt = xmalloc(cap * 2 * sizeof *t);
			memcpy(nt, t, n * sizeof *t);
			free(t);
			t = nt;
			cap *= 2;
		}
		t[n].start = p - line;
		sinit(&w);
		if (*p == '"') {
			q = 1;
			p++;
			while (*p && *p != '"') {
				if (*p == '*' && p[1]) {
					p++;
					switch (*p) {
					case 'N': case 'n': sadd(&w, '\n'); break;
					case 'E': case 'e': sadd(&w, 27); break;
					default: sadd(&w, *p);
					}
					p++;
				} else sadd(&w, *p++);
			}
			if (*p == '"') p++;
		} else {
			/* KEY="quoted value" stays one token */
			while (*p && *p != ' ' && *p != '\t') {
				if (*p == '"' && p > line && p[-1] == '=') {
					p++;
					while (*p && *p != '"') {
						if (*p == '*' && p[1]) {
							p++;
							sadd(&w, (*p == 'N' || *p == 'n') ? '\n' : (*p == 'E' || *p == 'e') ? 27 : *p);
							p++;
						} else sadd(&w, *p++);
					}
					if (*p == '"') p++;
					continue;
				}
				sadd(&w, *p++);
			}
		}
		t[n].text = w.s;
		t[n].quoted = q;
		t[n].end = p - line;
		n++;
	}
	*out = t;
	return n;
}

static void a_free_toks(a_tok *t, int n)
{
	int i;
	for (i = 0; i < n; i++) free(t[i].text);
	free(t);
}

/* ---------------------------------------------------------------- */
/* ReadArgs()                                                        */
/* ---------------------------------------------------------------- */
#define RA_MAX 26
enum { RF_A = 1, RF_K = 2, RF_S = 4, RF_N = 8, RF_M = 16, RF_F = 32, RF_T = 64 };

typedef struct {
	int n;
	char names[RA_MAX][64];      /* "BUF=BUFFER" */
	unsigned flags[RA_MAX];
	/* results */
	int set[RA_MAX];
	char *s[RA_MAX];
	long num[RA_MAX];
	strlist m[RA_MAX];
	long *mnum[RA_MAX];
} rargs;

#define RA_HELP (-2)

static void ra_free(rargs *r)
{
	int i;
	for (i = 0; i < r->n; i++) {
		free(r->s[i]);
		lfree(&r->m[i]);
		free(r->mnum[i]);
	}
}

static int ra_name_match(const char *names, const char *w, int wl)
{
	const char *p = names;
	while (*p) {
		const char *e = strchr(p, '=');
		int l = e ? (int)(e - p) : (int)strlen(p);
		if (l && l == wl && !strncasecmp(p, w, wl)) return 1;
		if (!e) break;
		p = e + 1;
	}
	return 0;
}

static int ra_template(rargs *r, const char *tmpl)
{
	const char *p = tmpl;
	memset(r, 0, sizeof *r);
	if (!*tmpl) return 0;
	for (;;) {
		const char *e = strchr(p, ','), *sl;
		int l = e ? (int)(e - p) : (int)strlen(p), k;
		char item[96];
		if (r->n >= RA_MAX) return 114;
		snprintf(item, sizeof item, "%.*s", l, p);
		sl = strchr(item, '/');
		snprintf(r->names[r->n], sizeof r->names[0], "%.*s", sl ? (int)(sl - item) : (int)strlen(item), item);
		for (k = sl ? (int)(sl - item) : l; k < l; k++) {
			if (item[k] != '/') continue;
			switch (toupper((unsigned char)item[k + 1])) {
			case 'A': r->flags[r->n] |= RF_A; break;
			case 'K': r->flags[r->n] |= RF_K; break;
			case 'S': r->flags[r->n] |= RF_S; break;
			case 'N': r->flags[r->n] |= RF_N; break;
			case 'M': r->flags[r->n] |= RF_M; break;
			case 'F': r->flags[r->n] |= RF_F; break;
			case 'T': r->flags[r->n] |= RF_T; break;
			}
		}
		linit(&r->m[r->n]);
		r->n++;
		if (!e) break;
		p = e + 1;
	}
	return 0;
}

static int ra_number(const char *s, long *v)
{
	char *end;
	if (!*s) return 0;
	*v = strtol(s, &end, 10);
	return *end == 0;
}

/* the rest of a line for a /F item: a single quoted string is
 * unquoted (with its * escapes), anything else is taken as it is */
static char *ra_unquote_rest(const char *rest)
{
	char *r;
	int l;
	while (*rest == ' ' || *rest == '\t') rest++;
	if (*rest == '"') {
		str w;
		const char *p = rest + 1;
		sinit(&w);
		while (*p && *p != '"') {
			if (*p == '*' && p[1]) {
				p++;
				sadd(&w, (*p == 'N' || *p == 'n') ? '\n' : (*p == 'E' || *p == 'e') ? 27 : *p);
				p++;
			} else sadd(&w, *p++);
		}
		if (*p == '"') {
			p++;
			while (*p == ' ' || *p == '\t') p++;
			if (!*p) return w.s;
		}
		free(w.s);
	}
	r = xstrdup(rest);
	l = strlen(r);
	while (l > 0 && (r[l - 1] == ' ' || r[l - 1] == '\t')) r[--l] = 0;
	return r;
}

/* parse line against the template; returns 0 or a fault code (RA_HELP for "?") */
static int ra_parse(rargs *r, const char *tmpl, const char *line)
{
	a_tok *t;
	int nt, i, k, err = 0;
	if ((err = ra_template(r, tmpl)) != 0) return err;
	nt = a_tokenize(line, &t);
	if (nt == 1 && !t[0].quoted && !strcmp(t[0].text, "?")) { a_free_toks(t, nt); return RA_HELP; }

	for (i = 0; i < nt && !err; i++) {
		const char *w = t[i].text, *eq = 0;
		int match = -1, wl = strlen(w);
		if (!t[i].quoted) {
			eq = strchr(w, '=');
			for (k = 0; k < r->n; k++) {
				if (ra_name_match(r->names[k], w, eq ? (int)(eq - w) : wl)) { match = k; break; }
			}
			if (match >= 0 && eq && (r->flags[match] & RF_S)) match = -1;   /* "ALL=x" is not the switch */
		}
		if (match >= 0) {
			unsigned f = r->flags[match];
			if (f & RF_S) { r->set[match] = 1; continue; }
			if (f & RF_F) {
				const char *rest = eq ? line + t[i].start + (eq - w) + 1 : line + t[i].end;
				r->s[match] = ra_unquote_rest(rest);
				r->set[match] = 1;
				break;
			}
			{
				char *val;
				if (eq) val = xstrdup(eq + 1);
				else if (i + 1 < nt) val = xstrdup(t[++i].text);
				else { err = 117; break; }
				if (f & RF_T) {
					r->set[match] = 1;
					r->num[match] = !strcasecmp(val, "yes") || !strcasecmp(val, "on") || !strcmp(val, "1");
					free(val);
				} else if (f & RF_M) { ladd(&r->m[match], val); r->set[match] = 1; }
				else { free(r->s[match]); r->s[match] = val; r->set[match] = 1; }
			}
			continue;
		}
		/* positional: the next free item that isn't a switch or keyword-only */
		for (k = 0; k < r->n; k++) {
			unsigned f = r->flags[k];
			if (f & (RF_S | RF_K | RF_T)) continue;
			if (f & RF_M) break;
			if (!r->set[k]) break;
		}
		if (k == r->n) { err = 118; break; }
		if (r->flags[k] & RF_F) {
			r->s[k] = ra_unquote_rest(line + t[i].start);
			r->set[k] = 1;
			break;
		}
		if (r->flags[k] & RF_M) { ladd(&r->m[k], xstrdup(w)); r->set[k] = 1; }
		else { r->s[k] = xstrdup(w); r->set[k] = 1; }
	}
	a_free_toks(t, nt);
	if (err) return err;

	/* a required item after a multi-argument one takes the multi's last word
	 * (COPY a b c: FROM=a b, TO=c) */
	for (k = 0; k < r->n; k++) {
		int m;
		if (r->set[k] || !(r->flags[k] & RF_A) || (r->flags[k] & (RF_K | RF_S | RF_M))) continue;
		for (m = k - 1; m >= 0; m--) if ((r->flags[m] & RF_M) && !(r->flags[m] & RF_K)) break;
		if (m >= 0 && r->m[m].n > ((r->flags[m] & RF_A) ? 1 : 0)) {
			r->s[k] = r->m[m].v[--r->m[m].n];
			r->m[m].v[r->m[m].n] = 0;
			r->set[k] = 1;
		}
	}
	for (k = 0; k < r->n; k++) {
		if ((r->flags[k] & RF_A) && !r->set[k]) return 116;
		if ((r->flags[k] & RF_N) && r->set[k]) {
			if (r->flags[k] & RF_M) {
				int j;
				r->mnum[k] = xmalloc((r->m[k].n + 1) * sizeof(long));
				for (j = 0; j < r->m[k].n; j++) if (!ra_number(r->m[k].v[j], &r->mnum[k][j])) return 115;
			} else if (!(r->flags[k] & RF_T) && !ra_number(r->s[k], &r->num[k])) return 115;
		}
	}
	return 0;
}

/* item index by name (first name of the item) */
static int ra_idx(rargs *r, const char *name)
{
	int k;
	for (k = 0; k < r->n; k++) if (ra_name_match(r->names[k], name, strlen(name))) return k;
	return -1;
}

static int ra_sw(rargs *r, const char *name) { int k = ra_idx(r, name); return k >= 0 && r->set[k]; }
static const char *ra_str(rargs *r, const char *name) { int k = ra_idx(r, name); return k >= 0 ? r->s[k] : 0; }
static long ra_num(rargs *r, const char *name, long def) { int k = ra_idx(r, name); return k >= 0 && r->set[k] ? r->num[k] : def; }
static strlist *ra_multi(rargs *r, const char *name) { int k = ra_idx(r, name); return k >= 0 ? &r->m[k] : 0; }
