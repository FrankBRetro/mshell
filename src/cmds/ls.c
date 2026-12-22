/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * ls - list directory contents
 *   ls [-1aACdFhlrRStU] [file...]
 */
#include "common.h"
#include <dirent.h>
#include <time.h>
#include <pwd.h>
#include <grp.h>
#ifdef __MINT__
#include <osbind.h>
#endif
#include <sys/types.h>
#include <sys/stat.h>

static int f_all, f_almost, f_long, f_one, f_cols, f_rec, f_class, f_human;
static int f_time, f_size, f_rev, f_dir, f_nosort;
static int errors, width;
static time_t now;

typedef struct {
	char *name;     /* as displayed */
	char *path;     /* for stat */
	struct stat st;
	int ok;
} entry;

static int cmp_entry(const void *pa, const void *pb)
{
	const entry *a = pa, *b = pb;
	int r = 0;
	if (f_time) r = (a->st.st_mtime < b->st.st_mtime) - (a->st.st_mtime > b->st.st_mtime);
	else if (f_size) r = (a->st.st_size < b->st.st_size) - (a->st.st_size > b->st.st_size);
	if (r == 0) r = strcmp(a->name, b->name);
	return f_rev ? -r : r;
}

static char class_char(const struct stat *st)
{
	if (S_ISDIR(st->st_mode)) return '/';
	if (S_ISLNK(st->st_mode)) return '@';
	if (S_ISFIFO(st->st_mode)) return '|';
#ifdef S_ISSOCK
	if (S_ISSOCK(st->st_mode)) return '=';
#endif
	if (st->st_mode & 0111) return '*';
	return 0;
}

static void mode_str(mode_t m, char *s)
{
	s[0] = S_ISDIR(m) ? 'd' : S_ISLNK(m) ? 'l' : S_ISCHR(m) ? 'c' : S_ISBLK(m) ? 'b' :
	       S_ISFIFO(m) ? 'p' : '-';
	s[1] = m & 0400 ? 'r' : '-';
	s[2] = m & 0200 ? 'w' : '-';
	s[3] = m & 04000 ? (m & 0100 ? 's' : 'S') : (m & 0100 ? 'x' : '-');
	s[4] = m & 040 ? 'r' : '-';
	s[5] = m & 020 ? 'w' : '-';
	s[6] = m & 02000 ? (m & 010 ? 's' : 'S') : (m & 010 ? 'x' : '-');
	s[7] = m & 04 ? 'r' : '-';
	s[8] = m & 02 ? 'w' : '-';
	s[9] = m & 01000 ? (m & 01 ? 't' : 'T') : (m & 01 ? 'x' : '-');
	s[10] = 0;
}

/* a number as text, without printf (whose %ld/%lld did a software
 * division per digit through a lot of library code on a 68000) */
static char *num_str(unsigned long v, char *out)
{
	char t[12];
	int n = 0, i = 0;
	do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
	while (n) out[i++] = t[--n];
	out[i] = 0;
	return out;
}

static void size_str(long long sz, char *out)
{
	if (!f_human || sz < 1024) {
		if (sz >= 0 && sz <= 0xffffffffLL) num_str((unsigned long)sz, out);
		else sprintf(out, "%lld", sz);
		return;
	}
	{
		const char *u = "KMGT";
		double v = sz;
		int i = -1;
		while (v >= 1024 && i < 3) { v /= 1024; i++; }
		if (v < 10) sprintf(out, "%.1f%c", v, u[i]);
		else sprintf(out, "%.0f%c", v, u[i]);
	}
}

/* user and group names: looked up once per id, not four times per file
 * (each getpwuid/getgrgid reads /etc/passwd or /etc/group again) */
static const char *user_name(uid_t uid)
{
	static uid_t last = (uid_t)-1;
	static char name[32];
	if (uid != last || !name[0]) {
		struct passwd *pw = getpwuid(uid);
		if (pw) snprintf(name, sizeof name, "%s", pw->pw_name);
		else snprintf(name, sizeof name, "%d", (int)uid);
		last = uid;
	}
	return name;
}

static const char *group_name(gid_t gid)
{
	static gid_t last = (gid_t)-1;
	static char name[32];
	if (gid != last || !name[0]) {
		struct group *gr = getgrgid(gid);
		if (gr) snprintf(name, sizeof name, "%s", gr->gr_name);
		else snprintf(name, sizeof name, "%d", (int)gid);
		last = gid;
	}
	return name;
}

/* "Dec 22 17:00", or "Dec 22  2026" for a date over six months away */
static void date_str(time_t t, char *out, int max)
{
#ifdef __MINT__
	static const char *mon = "JanFebMarAprMayJunJulAugSepOctNovDec";
	int y, mo, d, h, mi;
	(void)max;
	fs_localdate(t, &y, &mo, &d, &h, &mi);
	if (mo < 1 || mo > 12) { strcpy(out, "?"); return; }
	memcpy(out, mon + (mo - 1) * 3, 3);
	out[3] = ' ';
	out[4] = (char)(d >= 10 ? '0' + d / 10 : ' ');
	out[5] = (char)('0' + d % 10);
	out[6] = ' ';
	if (now - t > 180L * 86400 || t > now + 3600) {
		out[7] = ' ';
		out[8] = (char)('0' + (y / 1000) % 10);
		out[9] = (char)('0' + (y / 100) % 10);
		out[10] = (char)('0' + (y / 10) % 10);
		out[11] = (char)('0' + y % 10);
	} else {
		out[7] = (char)('0' + h / 10);
		out[8] = (char)('0' + h % 10);
		out[9] = ':';
		out[10] = (char)('0' + mi / 10);
		out[11] = (char)('0' + mi % 10);
	}
	out[12] = 0;
#else
	struct tm *tm = localtime(&t);
	if (!tm) strcpy(out, "?");
	else if (now - t > 180L * 86400 || t > now + 3600) strftime(out, max, "%b %e  %Y", tm);
	else strftime(out, max, "%b %e %H:%M", tm);
#endif
}

/* s, padded to w: on the left (right-aligned) or the right */
static char *pad_cat(char *d, const char *s, int w, int right)
{
	int l = (int)strlen(s);
	if (right) while (l < w) { *d++ = ' '; w--; }
	memcpy(d, s, l);
	d += l;
	if (!right) while (l < w) { *d++ = ' '; l++; }
	return d;
}

static void print_long(entry *e, int n)
{
	int i, wl = 1, ws = 1, wu = 1, wg = 1;
	char buf[64];
	/* column widths */
	for (i = 0; i < n; i++) {
		int l;
		if (!e[i].ok) continue;
		num_str((unsigned long)e[i].st.st_nlink, buf);
		if ((l = strlen(buf)) > wl) wl = l;
		size_str(e[i].st.st_size, buf);
		if ((l = strlen(buf)) > ws) ws = l;
		if ((l = strlen(user_name(e[i].st.st_uid))) > wu) wu = l;
		if ((l = strlen(group_name(e[i].st.st_gid))) > wg) wg = l;
	}
	for (i = 0; i < n; i++) {
		char mode[12], tbuf[32], sz[32], nl[16], line[700], *p;
		char c;
		if (!e[i].ok) continue;
		mode_str(e[i].st.st_mode, mode);
		size_str(e[i].st.st_size, sz);
		num_str((unsigned long)e[i].st.st_nlink, nl);
		date_str(e[i].st.st_mtime, tbuf, sizeof tbuf);
		/* the line put together here and written at once */
		p = line;
		p = pad_cat(p, mode, 0, 0); *p++ = ' ';
		p = pad_cat(p, nl, wl, 1); *p++ = ' ';
		p = pad_cat(p, user_name(e[i].st.st_uid), wu, 0); *p++ = ' ';
		p = pad_cat(p, group_name(e[i].st.st_gid), wg, 0); *p++ = ' ';
		p = pad_cat(p, sz, ws, 1); *p++ = ' ';
		p = pad_cat(p, tbuf, 0, 0); *p++ = ' ';
		{
			int l = (int)strlen(e[i].name);
			if (l > (int)(line + sizeof line - p) - 1) l = (int)(line + sizeof line - p) - 1;
			memcpy(p, e[i].name, l);
			p += l;
		}
		*p = 0;
		fputs(line, stdout);
		if (S_ISLNK(e[i].st.st_mode)) {
			char target[512];
			int l = readlink(e[i].path, target, sizeof target - 1);
			if (l >= 0) { target[l] = 0; printf(" -> %s", target); }
		} else if (f_class && (c = class_char(&e[i].st)) != 0) putchar(c);
		putchar('\n');
	}
}

static void print_names(entry *e, int n)
{
	int i, maxw = 0, ncols, nrows, r, c;
	for (i = 0; i < n; i++) {
		int l = strlen(e[i].name) + (f_class && class_char(&e[i].st) ? 1 : 0);
		if (l > maxw) maxw = l;
	}
	if (f_one || n == 0) {
		for (i = 0; i < n; i++) {
			char c2 = f_class ? class_char(&e[i].st) : 0;
			printf("%s", e[i].name);
			if (c2) putchar(c2);
			putchar('\n');
		}
		return;
	}
	maxw += 2;
	ncols = width / maxw;
	if (ncols < 1) ncols = 1;
	nrows = (n + ncols - 1) / ncols;
	for (r = 0; r < nrows; r++) {
		for (c = 0; c < ncols; c++) {
			int k = c * nrows + r, l;
			char cc;
			if (k >= n) break;
			cc = f_class ? class_char(&e[k].st) : 0;
			printf("%s", e[k].name);
			l = strlen(e[k].name);
			if (cc) { putchar(cc); l++; }
			if (c < ncols - 1 && (c + 1) * nrows + r < n)
				while (l++ < maxw) putchar(' ');
		}
		putchar('\n');
	}
}

static void print_list(entry *e, int n)
{
	if (!f_nosort) qsort(e, n, sizeof(entry), cmp_entry);
	if (f_long) print_long(e, n);
	else print_names(e, n);
}

static void free_list(entry *e, int n)
{
	int i;
	for (i = 0; i < n; i++) { free(e[i].name); free(e[i].path); }
	free(e);
}

#ifdef __MINT__
/*
 * On a TOS (FAT) file system MiNT 1.08 looks a file up by searching its
 * folder from the start, so a stat() per file made ls take ~60 ms a file.
 * Fsfirst/Fsnext give every file's size, date and attributes in one pass
 * over the folder, as TOS programs get them: those are used instead.
 */
typedef struct { char name[14]; unsigned char attr; unsigned short time, date; long size; } dta_ent;
static dta_ent *dta_tab;
static int dta_n;

static int is_exe_name(const char *n)
{
	const char *dot = strrchr(n, '.');
	return dot && (!strcasecmp(dot, ".prg") || !strcasecmp(dot, ".ttp") || !strcasecmp(dot, ".tos") ||
	               !strcasecmp(dot, ".app") || !strcasecmp(dot, ".gtp") || !strcasecmp(dot, ".acc"));
}

/* read the folder's TOS directory once; 0 if it isn't a TOS file system */
static int dta_load(const char *dir)
{
	char dos[600], pat[620];
	_DTA dta, *old;
	long r;
	int cap = 0;
	dta_n = 0;
	if (_unx2dos(dir, dos, sizeof dos) != 0) return 0;
	if (Dpathconf(dos, 5) != 2) return 0;           /* DP_TRUNC: DOS 8+3 names = TOS FS */
	snprintf(pat, sizeof pat, "%s%s*.*", dos, dos[0] && dos[strlen(dos) - 1] != '\\' && dos[strlen(dos) - 1] != ':' ? "\\" : "");
	old = Fgetdta();
	Fsetdta(&dta);
	for (r = Fsfirst(pat, 0x17); r == 0; r = Fsnext()) {
		if (dta_n == cap) {
			dta_ent *n = realloc(dta_tab, (cap = cap ? cap * 2 : 64) * sizeof *dta_tab);
			if (!n) break;
			dta_tab = n;
		}
		snprintf(dta_tab[dta_n].name, sizeof dta_tab[dta_n].name, "%s", dta.dta_name);
		dta_tab[dta_n].attr = dta.dta_attribute;
		dta_tab[dta_n].time = dta.dta_time;
		dta_tab[dta_n].date = dta.dta_date;
		dta_tab[dta_n].size = dta.dta_size;
		dta_n++;
	}
	Fsetdta(old);
	return 1;
}

/* a file's details from that pass, as stat() would give them */
static int dta_stat(const char *name, struct stat *st)
{
	int i;
	for (i = 0; i < dta_n; i++) {
		dta_ent *d = &dta_tab[i];
		if (strcasecmp(d->name, name)) continue;
		memset(st, 0, sizeof *st);
		if (d->attr & 0x10) st->st_mode = S_IFDIR | 0777;
		else st->st_mode = S_IFREG | (is_exe_name(name) ? 0777 : 0666);
		if (d->attr & 0x01) st->st_mode &= ~0222;
		st->st_nlink = 1;
		st->st_size = (d->attr & 0x10) ? 0 : d->size;
		st->st_blksize = 1024;
		st->st_blocks = (st->st_size + 511) / 512;
		st->st_mtime = st->st_atime = st->st_ctime = fs_unixtime(d->time, d->date);
		return 0;
	}
	return -1;
}
#endif

static void list_dir(const char *dir, int show_header, int first)
{
	DIR *d = opendir(dir);
	struct dirent *de;
	entry *e = 0;
	int n = 0, cap = 0, i;
	/* a plain listing needs only the names */
	int need = f_long || f_class || f_time || f_size || f_rec, tos = 0;

	if (!d) {
		fprintf(stderr, "ls: %s: %s\n", dir, strerror(errno));
		errors = 1;
		return;
	}
#ifdef __MINT__
	if (need) tos = dta_load(dir);
#endif
	(void)tos;
	while ((de = readdir(d)) != 0) {
		const char *nm = de->d_name;
		if (nm[0] == '.') {
			if (!f_all && !f_almost) continue;
			if (f_almost && (!strcmp(nm, ".") || !strcmp(nm, ".."))) continue;
		}
		if (n == cap) {
			entry *ne;
			cap = cap ? cap * 2 : 64;
			ne = realloc(e, cap * sizeof(entry));
			if (!ne) { fprintf(stderr, "ls: out of memory\n"); exit(2); }
			e = ne;
		}
		e[n].name = strdup(nm);
		e[n].path = malloc(strlen(dir) + strlen(nm) + 2);
		path_join(e[n].path, strlen(dir) + strlen(nm) + 2, dir, nm);
		if (!need) {
			memset(&e[n].st, 0, sizeof e[n].st);
			e[n].ok = 1;
		} else {
#ifdef __MINT__
			e[n].ok = (tos && dta_stat(nm, &e[n].st) == 0) || lstat(e[n].path, &e[n].st) == 0;
#else
			e[n].ok = lstat(e[n].path, &e[n].st) == 0;
#endif
			if (!e[n].ok) memset(&e[n].st, 0, sizeof e[n].st);
		}
		n++;
	}
	closedir(d);

	if (show_header) printf("%s%s:\n", first ? "" : "\n", dir);
	if (f_long) {
		long long blocks = 0;
		for (i = 0; i < n; i++) blocks += (e[i].st.st_size + 1023) / 1024;
		printf("total %lld\n", blocks);
	}
	print_list(e, n);

	if (f_rec) {
		for (i = 0; i < n; i++) {
			if (e[i].ok && S_ISDIR(e[i].st.st_mode) &&
			    strcmp(e[i].name, ".") && strcmp(e[i].name, ".."))
				list_dir(e[i].path, 1, 0);
		}
	}
	free_list(e, n);
}

/* the time now: time() first; if that looks wrong (some MiNT and
 * MiNTLib combinations give 0 or -1), the GEMDOS clock instead */
static time_t time_now(void)
{
	time_t t = time(0);
#ifdef __MINT__
	if (t < 946684800L) {                     /* before 2000: not believable */
		unsigned short d = (unsigned short)Tgetdate(), h = (unsigned short)Tgettime();
		struct tm tm;
		memset(&tm, 0, sizeof tm);
		tm.tm_year = 80 + (d >> 9);
		tm.tm_mon = ((d >> 5) & 15) - 1;
		tm.tm_mday = d & 31;
		tm.tm_hour = h >> 11;
		tm.tm_min = (h >> 5) & 63;
		tm.tm_sec = (h & 31) * 2;
		tm.tm_isdst = -1;
		t = mktime(&tm);
	}
#endif
	return t;
}

static void usage(void)
{
	fprintf(stderr, "usage: ls [-1aACdFhlrRStU] [file...]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	entry *files;
	char **dirs;
	int i, nf = 0, nd = 0, nargs;

	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	now = time_now();
	f_cols = isatty(1);
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (!strcmp(argv[i], "--help")) usage();
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'a': f_all = 1; break;
			case 'A': f_almost = 1; break;
			case 'l': f_long = 1; break;
			case '1': f_one = 1; break;
			case 'C': f_cols = 1; f_one = 0; break;
			case 'R': f_rec = 1; break;
			case 'F': f_class = 1; break;
			case 'h': f_human = 1; break;
			case 't': f_time = 1; break;
			case 'S': f_size = 1; break;
			case 'r': f_rev = 1; break;
			case 'd': f_dir = 1; break;
			case 'U': f_nosort = 1; break;
			default: fprintf(stderr, "ls: unknown option -%c\n", *o); usage();
			}
		}
	}
	if (!f_cols && !f_long) f_one = 1;
	width = term_size(1, 0);

	nargs = argc - i;
	files = calloc(nargs + 1, sizeof(entry));
	dirs = calloc(nargs + 1, sizeof(char *));
	if (nargs == 0) {
		if (f_dir) {
			files[0].name = strdup(".");
			files[0].path = strdup(".");
			files[0].ok = stat(".", &files[0].st) == 0;
			nf = 1;
		} else dirs[nd++] = ".";
	}
	for (; i < argc; i++) {
		struct stat st;
		if (stat(argv[i], &st) < 0 && lstat(argv[i], &st) < 0) {
			fprintf(stderr, "ls: %s: %s\n", argv[i], strerror(errno));
			errors = 1;
			continue;
		}
		if (S_ISDIR(st.st_mode) && !f_dir) dirs[nd++] = argv[i];
		else {
			files[nf].name = strdup(argv[i]);
			files[nf].path = strdup(argv[i]);
			files[nf].st = st;
			files[nf].ok = 1;
			nf++;
		}
	}
	if (nf) print_list(files, nf);
	if (nd > 1 && !f_nosort) {
		/* simple sort of directory arguments */
		int a, b;
		for (a = 0; a < nd; a++)
			for (b = a + 1; b < nd; b++)
				if ((strcmp(dirs[a], dirs[b]) > 0) != f_rev) { char *t = dirs[a]; dirs[a] = dirs[b]; dirs[b] = t; }
	}
	for (i = 0; i < nd; i++)
		list_dir(dirs[i], nd > 1 || nf > 0 || f_rec, i == 0 && nf == 0);
	return errors;
}
