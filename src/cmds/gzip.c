/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * gzip, gunzip, zcat - compress or expand files
 *   gzip  [-cdfhklnNqrtv19] [file...]
 *   gunzip [same]          (gzip -d)
 *   zcat  [file...]        (gzip -dc)
 *
 * Compressed files get ".gz" added.  On TOS drives, where names are
 * limited to 8.3, the extension is changed instead: x -> X.GZ,
 * x.c -> x.cz, x.txt -> x.txz, x.tar -> x.tgz.  The original name is kept
 * inside the file and restored by gunzip.
 */
#define CMD_STACK 65536L         /* deep folders, big buffers on the stack */
#include "common.h"
#include "archutil.h"
#include "zlite.h"
#include <ctype.h>

static int f_stdout, f_decomp, f_force, f_keep, f_list, f_noname, f_quiet, f_rec, f_test, f_verbose;
static int f_name = -1;          /* restore the stored name: default only for mangled 8.3 names */
static int level = 6;
static int errors;
static const char *prog = "gzip";

static void warn(const char *file, const char *msg)
{
	if (!f_quiet) fprintf(stderr, "%s: %s: %s\n", prog, file, msg);
	errors = errors > 1 ? errors : 1;
}

static void fail(const char *file, const char *msg)
{
	fprintf(stderr, "%s: %s: %s\n", prog, file, msg);
	errors = 2;
}

static int ends_with(const char *s, const char *suf)
{
	size_t a = strlen(s), b = strlen(suf);
	return a >= b && !strcasecmp(s + a - b, suf);
}

/* name for the compressed file */
static void gz_name(const char *in, char *out, size_t max)
{
	char dir[512];
	const char *base = base_name(in);
	snprintf(dir, sizeof dir, "%.*s", (int)(base - in), in);
	if (!fs_is_83(dir[0] ? dir : ".")) {
		snprintf(out, max, "%s.gz", in);
		return;
	}
	{
		const char *dot = strrchr(base, '.');
		char b[16];
		size_t keep = base - in;
		if (!dot || dot == base) {
			snprintf(out, max, "%.*s%.8s.gz", (int)keep, in, base);
			return;
		}
		if (!strcasecmp(dot, ".tar")) { snprintf(out, max, "%.*s%.*s.tgz", (int)keep, in, (int)(dot - base), base); return; }
		snprintf(b, sizeof b, "%s", dot + 1);
		if (strlen(b) < 3) strcat(b, "z");
		else b[2] = isupper((unsigned char)b[2]) ? 'Z' : 'z';
		snprintf(out, max, "%.*s%.*s.%s", (int)keep, in, (int)(dot - base), base, b);
	}
}

/* name for the expanded file; returns 0 if the suffix is not known */
static int plain_name(const char *in, char *out, size_t max, const char *stored)
{
	static const char *suf[] = { ".gz", "-gz", "_gz", ".z", "-z", "_z", 0 };
	char dir[512];
	const char *base = base_name(in);
	int i;
	snprintf(dir, sizeof dir, "%.*s", (int)(base - in), in);
	for (i = 0; suf[i]; i++) {
		if (ends_with(base, suf[i]) && strlen(base) > strlen(suf[i])) {
			snprintf(out, max, "%.*s", (int)(strlen(in) - strlen(suf[i])), in);
			if (f_name > 0 && stored && *stored) snprintf(out, max, "%s%s", dir, stored);
			return 1;
		}
	}
	if (ends_with(base, ".tgz") || ends_with(base, ".taz")) {
		snprintf(out, max, "%.*s.tar", (int)(strlen(in) - 4), in);
		return 1;
	}
	/* an 8.3-mangled name such as "notes.txz": use the stored name */
	{
		const char *dot = strrchr(base, '.');
		if (dot && tolower((unsigned char)base[strlen(base) - 1]) == 'z' && strlen(dot) >= 3 && f_name != 0 &&
		    stored && *stored) {
			char fixed[260];
			int r;
			snprintf(fixed, sizeof fixed, "%s", stored);
			if (fs_is_83(dir[0] ? dir : ".") && !fits_83(fixed)) name_83(stored, fixed);
			snprintf(out, max, "%s%s", dir, fixed);
			r = 1;
			return r;
		}
	}
	return 0;
}

static void copy_times(const char *from_name, const struct stat *st, const char *to)
{
	struct utimbuf ut;
	(void)from_name;
	ut.actime = st->st_atime;
	ut.modtime = st->st_mtime;
	utime(to, &ut);
	chmod(to, st->st_mode & 07777);
}

static void compress_fd(int in, int out, const char *name, long mtime, const char *label)
{
	static char buf[16384];
	long n;
	gzw *g = gzw_open(out, level, f_noname ? 0 : name, f_noname ? 0 : mtime);
	if (!g) { fail(label, "out of memory or write error"); return; }
	while ((n = read(in, buf, sizeof buf)) > 0)
		if (gzw_write(g, buf, n) < 0) { fail(label, "write error"); break; }
	if (n < 0) fail(label, strerror(errno));
	{
		long i = gzw_in(g), o;
		if (gzw_close(g) < 0) fail(label, "write error");
		o = (long)lseek(out, 0L, SEEK_CUR);
		if (f_verbose && !f_stdout && o > 0)
			fprintf(stderr, "%s:\t%5.1f%%", label, i ? 100.0 * (i - o) / i : 0.0);
	}
}

/* returns 0 on success */
static int expand_fd(int in, int out, const char *label, gzr **keep)
{
	static char buf[16384];
	long n, total = 0;
	gzr *g = gzr_open(in, f_stdout && f_force);
	if (!g) { fail(label, "out of memory"); return -1; }
	if (!gzr_is_gzip(g) && !(f_stdout && f_force)) {
		warn(label, "not in gzip format");
		gzr_close(g);
		return -1;
	}
	while ((n = gzr_read(g, buf, sizeof buf)) > 0) {
		total += n;
		if (out >= 0 && write_full(out, buf, n) < 0) { fail(label, "write error"); gzr_close(g); return -1; }
	}
	if (n < 0) {
		fail(label, gzr_error(g));
		gzr_close(g);
		return -1;
	}
	if (f_verbose && !f_stdout && !f_test) {
		long i = gzr_in(g);
		fprintf(stderr, "%s:\t%5.1f%%", label, total ? 100.0 * (total - i) / total : 0.0);
	}
	if (keep) *keep = g; else gzr_close(g);
	return 0;
}

static void do_list(const char *name, int fd)
{
	static char buf[16384];
	long n, total = 0;
	gzr *g = gzr_open(fd, 0);
	struct stat st;
	if (!g || !gzr_is_gzip(g)) { warn(name, "not in gzip format"); if (g) gzr_close(g); return; }
	while ((n = gzr_read(g, buf, sizeof buf)) > 0) total += n;
	if (n < 0) { fail(name, gzr_error(g)); gzr_close(g); return; }
	fstat(fd, &st);
	printf("%10ld %10ld %5.1f%% %s%s%s\n", (long)st.st_size, total,
	       total ? 100.0 * (total - st.st_size) / total : 0.0, name,
	       gzr_name(g)[0] ? " <- " : "", gzr_name(g));
	gzr_close(g);
}

static int confirm_overwrite(const char *name)
{
	struct stat st;
	if (stat(name, &st) < 0) return 1;
	if (f_force) { unlink(name); return 1; }
	if (isatty(0) && ask("%s already exists; overwrite (y or n)? ", name)) { unlink(name); return 1; }
	warn(name, "already exists; not overwritten");
	return 0;
}

static void handle(const char *name);

static void handle_dir(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	if (!d) { fail(dir, strerror(errno)); return; }
	while ((e = readdir(d)) != 0) {
		char sub[1024];
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		path_join(sub, sizeof sub, dir, e->d_name);
		handle(sub);
	}
	closedir(d);
}

static void handle(const char *name)
{
	struct stat st;
	char outname[1024];
	int in, out;

	if (!strcmp(name, "-")) {
		if (f_list) { do_list("stdin", 0); return; }
		if (f_decomp || f_test) expand_fd(0, f_test ? -1 : 1, "stdin", 0);
		else compress_fd(0, 1, 0, 0, "stdin");
		return;
	}
	if (stat(name, &st) < 0) { fail(name, strerror(errno)); return; }
	if (S_ISDIR(st.st_mode)) {
		if (f_rec) handle_dir(name);
		else warn(name, "is a directory -- ignored");
		return;
	}
	if (!S_ISREG(st.st_mode)) { warn(name, "is not a regular file -- ignored"); return; }
	in = open(name, O_RDONLY);
	if (in < 0) { fail(name, strerror(errno)); return; }

	if (f_list) { do_list(name, in); close(in); return; }

	if (f_test) {
		if (expand_fd(in, -1, name, 0) == 0 && f_verbose) fprintf(stderr, "%s:\tOK\n", name);
		close(in);
		return;
	}

	if (f_decomp) {
		gzr *g = 0;
		/* peek at the stored name first */
		if (!f_stdout) {
			gzr *peek = gzr_open(in, 0);
			const char *stored = peek && gzr_is_gzip(peek) ? gzr_name(peek) : "";
			char st_name[260];
			snprintf(st_name, sizeof st_name, "%s", stored);
			gzr_close(peek);
			lseek(in, 0L, SEEK_SET);
			if (!plain_name(name, outname, sizeof outname, st_name)) {
				warn(name, "unknown suffix -- ignored");
				close(in);
				return;
			}
		}
		if (f_stdout) { expand_fd(in, 1, name, 0); close(in); return; }
		if (!confirm_overwrite(outname)) { close(in); return; }
		out = open(outname, O_WRONLY | O_CREAT | O_TRUNC, 0666);
		if (out < 0) { fail(outname, strerror(errno)); close(in); return; }
		if (expand_fd(in, out, name, &g) < 0) { close(out); close(in); unlink(outname); return; }
		close(out);
		close(in);
		if (g && gzr_mtime(g) > 0 && f_name != 0) {
			struct utimbuf ut;
			ut.actime = ut.modtime = gzr_mtime(g);
			utime(outname, &ut);
			chmod(outname, st.st_mode & 07777);
		} else copy_times(name, &st, outname);
		if (g) gzr_close(g);
		if (f_verbose) fprintf(stderr, " -- replaced with %s\n", outname);
		if (!f_keep) unlink(name);
		return;
	}

	/* compress */
	if (f_stdout) { compress_fd(in, 1, base_name(name), (long)st.st_mtime, name); close(in); if (f_verbose) fputc('\n', stderr); return; }
	{
		const char *b = base_name(name);
		if ((ends_with(b, ".gz") || ends_with(b, ".tgz") || ends_with(b, ".z")) && !f_force) {
			warn(name, "already has a compressed suffix -- unchanged");
			close(in);
			return;
		}
	}
	gz_name(name, outname, sizeof outname);
	if (!confirm_overwrite(outname)) { close(in); return; }
	out = open(outname, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (out < 0) { fail(outname, strerror(errno)); close(in); return; }
	compress_fd(in, out, base_name(name), (long)st.st_mtime, name);
	close(out);
	close(in);
	copy_times(name, &st, outname);
	if (f_verbose) fprintf(stderr, " -- replaced with %s\n", outname);
	if (errors < 2 && !f_keep) unlink(name);
	else if (errors >= 2) unlink(outname);
}

static void usage(void)
{
	fprintf(stderr,
	        "usage: %s [-cdfhklnNqrtv19] [file...]\n"
	        "  -c  write to standard output     -d  decompress\n"
	        "  -f  force overwrite              -k  keep the input files\n"
	        "  -l  list compressed files        -n  don't store the name and date\n"
	        "  -N  restore the stored name      -q  quiet\n"
	        "  -r  recurse into directories     -t  test integrity\n"
	        "  -v  verbose                      -1..-9  fast..best compression\n", prog);
	exit(2);
}

int main(int argc, char **argv)
{
	int i;
	const char *b = base_name(argv[0]);
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	if (!strncasecmp(b, "gunzip", 6)) { prog = "gunzip"; f_decomp = 1; }
	else if (!strncasecmp(b, "zcat", 4)) { prog = "zcat"; f_decomp = 1; f_stdout = 1; }

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		const char *o;
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (!strcmp(argv[i], "--help")) usage();
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'c': f_stdout = 1; break;
			case 'd': f_decomp = 1; break;
			case 'f': f_force = 1; break;
			case 'k': f_keep = 1; break;
			case 'l': f_list = 1; break;
			case 'n': f_noname = 1; f_name = 0; break;
			case 'N': f_name = 1; break;
			case 'q': f_quiet = 1; break;
			case 'r': f_rec = 1; break;
			case 't': f_test = 1; break;
			case 'v': f_verbose = 1; break;
			case 'h': usage(); break;
			default:
				if (*o >= '1' && *o <= '9') level = *o - '0';
				else { fprintf(stderr, "%s: unknown option -%c\n", prog, *o); usage(); }
			}
		}
	}
	if (f_list) printf("compressed uncompressed  ratio name\n");
	if (i >= argc) {
		if (!f_decomp && !f_test && !f_list && isatty(1) && !f_force) {
			fprintf(stderr, "%s: compressed data not written to a terminal (use -f)\n", prog);
			return 1;
		}
		f_stdout = 1;
		handle("-");
	}
	for (; i < argc; i++) handle(argv[i]);
	return errors;
}
