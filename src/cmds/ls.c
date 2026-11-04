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

static void size_str(long long sz, char *out)
{
	if (!f_human || sz < 1024) { sprintf(out, "%lld", sz); return; }
	{
		const char *u = "KMGT";
		double v = sz;
		int i = -1;
		while (v >= 1024 && i < 3) { v /= 1024; i++; }
		if (v < 10) sprintf(out, "%.1f%c", v, u[i]);
		else sprintf(out, "%.0f%c", v, u[i]);
	}
}

static void print_long(entry *e, int n)
{
	int i, wl = 1, ws = 1, wu = 1, wg = 1;
	char buf[64];
	/* column widths */
	for (i = 0; i < n; i++) {
		struct passwd *pw;
		struct group *gr;
		int l;
		if (!e[i].ok) continue;
		sprintf(buf, "%ld", (long)e[i].st.st_nlink);
		if ((l = strlen(buf)) > wl) wl = l;
		size_str(e[i].st.st_size, buf);
		if ((l = strlen(buf)) > ws) ws = l;
		pw = getpwuid(e[i].st.st_uid);
		l = pw ? (int)strlen(pw->pw_name) : sprintf(buf, "%d", (int)e[i].st.st_uid);
		if (l > wu) wu = l;
		gr = getgrgid(e[i].st.st_gid);
		l = gr ? (int)strlen(gr->gr_name) : sprintf(buf, "%d", (int)e[i].st.st_gid);
		if (l > wg) wg = l;
	}
	for (i = 0; i < n; i++) {
		char mode[12], tbuf[32], sz[32], user[32], grp[32];
		struct passwd *pw;
		struct group *gr;
		struct tm *tm;
		char c;
		if (!e[i].ok) continue;
		mode_str(e[i].st.st_mode, mode);
		size_str(e[i].st.st_size, sz);
		pw = getpwuid(e[i].st.st_uid);
		if (pw) snprintf(user, sizeof user, "%s", pw->pw_name);
		else sprintf(user, "%d", (int)e[i].st.st_uid);
		gr = getgrgid(e[i].st.st_gid);
		if (gr) snprintf(grp, sizeof grp, "%s", gr->gr_name);
		else sprintf(grp, "%d", (int)e[i].st.st_gid);
		tm = localtime(&e[i].st.st_mtime);
		if (!tm) strcpy(tbuf, "?");
		else if (now - e[i].st.st_mtime > 180L * 86400 || e[i].st.st_mtime > now + 3600)
			strftime(tbuf, sizeof tbuf, "%b %e  %Y", tm);
		else strftime(tbuf, sizeof tbuf, "%b %e %H:%M", tm);
		printf("%s %*ld %-*s %-*s %*s %s %s", mode, wl, (long)e[i].st.st_nlink,
		       wu, user, wg, grp, ws, sz, tbuf, e[i].name);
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

static void list_dir(const char *dir, int show_header, int first)
{
	DIR *d = opendir(dir);
	struct dirent *de;
	entry *e = 0;
	int n = 0, cap = 0, i;

	if (!d) {
		fprintf(stderr, "ls: %s: %s\n", dir, strerror(errno));
		errors = 1;
		return;
	}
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
		e[n].ok = lstat(e[n].path, &e[n].st) == 0;
		if (!e[n].ok) memset(&e[n].st, 0, sizeof e[n].st);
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
	now = time(0);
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
