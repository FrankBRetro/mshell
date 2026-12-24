/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * zip, unzip - PKZIP archives
 *
 *   zip [-rjqvdD0-9] [-x pattern...] archive[.zip] file...
 *       add or replace files (-d deletes them) in a zip archive
 *   unzip [-lvtpoqnj] [-d dir] archive[.zip] [member...] [-x pattern...]
 *       list (-l -v), test (-t), print (-p) or extract members
 *
 * Methods: stored and deflated, which is what PKZIP 2, Info-ZIP and
 * every other zip tool use by default.  No encryption, no ZIP64 (files
 * up to 2 GB).  On TOS drives long names are shortened to 8.3.
 */
#define CMD_STACK 65536L         /* deep folders, big buffers on the stack */
#include "common.h"
#include "archutil.h"
#include "zlite.h"
#include <time.h>

#define SIG_LOCAL   0x04034b50UL
#define SIG_CENTRAL 0x02014b50UL
#define SIG_END     0x06054b50UL
#define MADE_BY     ((5 << 8) | 20)   /* host 5 = Atari ST, version 2.0 */

typedef struct {
	char *name;
	unsigned method, flags, dtime, ddate, made_by;
	unsigned long crc, csize, usize, extattr, offset;
	int keep;                  /* zip: copy from the old archive */
} zentry;

static const char *prog = "zip";
static int f_quiet, f_verbose, errors;

/* ------------------------------------------------------------------ */
/* little-endian helpers                                               */
/* ------------------------------------------------------------------ */
static unsigned get16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned long get32(const unsigned char *p)
{
	return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}
static void put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void put32(unsigned char *p, unsigned long v)
{
	p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
	p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

static void dos_time(time_t t, unsigned *dt, unsigned *dd)
{
	struct tm *tm = localtime(&t);
	if (!tm || tm->tm_year < 80) { *dt = 0; *dd = (0 << 9) | (1 << 5) | 1; return; }
	*dt = (tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec / 2);
	*dd = ((tm->tm_year - 80) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday;
}

static time_t unix_time(unsigned dt, unsigned dd)
{
	struct tm tm;
	memset(&tm, 0, sizeof tm);
	tm.tm_year = ((dd >> 9) & 0x7f) + 80;
	tm.tm_mon = ((dd >> 5) & 15) - 1;
	tm.tm_mday = dd & 31;
	tm.tm_hour = (dt >> 11) & 31;
	tm.tm_min = (dt >> 5) & 63;
	tm.tm_sec = (dt & 31) * 2;
	tm.tm_isdst = -1;
	return mktime(&tm);
}

static int read_full(int fd, void *buf, long n)
{
	char *p = buf;
	while (n > 0) {
		long r = read(fd, p, n);
		if (r <= 0) return -1;
		p += r;
		n -= r;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* reading the central directory                                       */
/* ------------------------------------------------------------------ */
static zentry *read_directory(int fd, int *count, const char *aname)
{
	unsigned char *tail, *e = 0;
	long size = (long)lseek(fd, 0L, SEEK_END), want, i;
	unsigned long cd_off, cd_size;
	int n, k;
	unsigned char *cd, *p;
	zentry *ents;

	*count = 0;
	if (size < 22) { fprintf(stderr, "%s: %s: not a zip archive\n", prog, aname); return 0; }
	want = size < 65557 ? size : 65557;
	tail = malloc(want);
	if (!tail) return 0;
	lseek(fd, size - want, SEEK_SET);
	if (read_full(fd, tail, want) < 0) { free(tail); return 0; }
	for (i = want - 22; i >= 0; i--)
		if (get32(tail + i) == SIG_END) { e = tail + i; break; }
	if (!e) {
		fprintf(stderr, "%s: %s: not a zip archive (no end of central directory)\n", prog, aname);
		free(tail);
		return 0;
	}
	n = get16(e + 10);
	cd_size = get32(e + 12);
	cd_off = get32(e + 16);
	free(tail);
	if (n == 0xffff || cd_off == 0xffffffffUL) {
		fprintf(stderr, "%s: %s: ZIP64 archives are not supported\n", prog, aname);
		return 0;
	}
	cd = malloc(cd_size + 1);
	ents = calloc(n + 1, sizeof(zentry));
	if (!cd || !ents) { free(cd); free(ents); return 0; }
	lseek(fd, (long)cd_off, SEEK_SET);
	if (read_full(fd, cd, (long)cd_size) < 0) {
		fprintf(stderr, "%s: %s: cannot read the central directory\n", prog, aname);
		free(cd); free(ents);
		return 0;
	}
	for (p = cd, k = 0; k < n; k++) {
		unsigned nl, xl, cl;
		if (p + 46 > cd + cd_size || get32(p) != SIG_CENTRAL) {
			fprintf(stderr, "%s: %s: central directory damaged\n", prog, aname);
			break;
		}
		ents[k].made_by = get16(p + 4);
		ents[k].flags = get16(p + 8);
		ents[k].method = get16(p + 10);
		ents[k].dtime = get16(p + 12);
		ents[k].ddate = get16(p + 14);
		ents[k].crc = get32(p + 16);
		ents[k].csize = get32(p + 20);
		ents[k].usize = get32(p + 24);
		nl = get16(p + 28); xl = get16(p + 30); cl = get16(p + 32);
		ents[k].extattr = get32(p + 38);
		ents[k].offset = get32(p + 42);
		ents[k].name = malloc(nl + 1);
		memcpy(ents[k].name, p + 46, nl);
		ents[k].name[nl] = 0;
		{
			/* DOS-style names may use backslashes */
			char *q;
			for (q = ents[k].name; *q; q++) if (*q == '\\') *q = '/';
		}
		p += 46 + nl + xl + cl;
	}
	free(cd);
	*count = k;
	return ents;
}

/* ------------------------------------------------------------------ */
/* data reader (for inflate), limited to the member's compressed size  */
/* ------------------------------------------------------------------ */
typedef struct {
	int fd;
	unsigned long left;
	unsigned char buf[4096];
	int pos, len;
} limreader;

static int lim_getc(void *ctx)
{
	limreader *r = ctx;
	if (r->pos >= r->len) {
		long n;
		if (r->left == 0) return -1;
		n = read(r->fd, r->buf, r->left < sizeof r->buf ? (long)r->left : (long)sizeof r->buf);
		if (n <= 0) return -1;
		r->left -= n;
		r->pos = 0;
		r->len = (int)n;
	}
	return r->buf[r->pos++];
}

/* extract member e to out (or just check it if out < 0); 0 = ok */
static int extract_data(int fd, zentry *e, int out)
{
	unsigned char lh[30];
	unsigned long crc = 0, total = 0;
	if (e->flags & 1) { fprintf(stderr, "%s: %s: encrypted - not supported\n", prog, e->name); return -1; }
	if (e->method != 0 && e->method != 8) {
		fprintf(stderr, "%s: %s: compression method %u not supported\n", prog, e->name, e->method);
		return -1;
	}
	lseek(fd, (long)e->offset, SEEK_SET);
	if (read_full(fd, lh, 30) < 0 || get32(lh) != SIG_LOCAL) {
		fprintf(stderr, "%s: %s: bad local header\n", prog, e->name);
		return -1;
	}
	lseek(fd, (long)(e->offset + 30 + get16(lh + 26) + get16(lh + 28)), SEEK_SET);
	if (e->method == 0) {
		unsigned char buf[4096];
		unsigned long left = e->csize;
		while (left > 0) {
			long n = left < sizeof buf ? (long)left : (long)sizeof buf;
			if (read_full(fd, buf, n) < 0) { fprintf(stderr, "%s: %s: unexpected end\n", prog, e->name); return -1; }
			crc = zl_crc32(crc, buf, n);
			total += n;
			if (out >= 0 && write_full(out, buf, n) < 0) { fprintf(stderr, "%s: %s: write error\n", prog, e->name); return -1; }
			left -= n;
		}
	} else {
		limreader *r = calloc(1, sizeof *r);
		zinf *z;
		unsigned char buf[4096];
		long n;
		if (!r) return -1;
		r->fd = fd;
		r->left = e->csize;
		z = zi_new(lim_getc, r);
		if (!z) { free(r); return -1; }
		while ((n = zi_read(z, buf, sizeof buf)) > 0) {
			crc = zl_crc32(crc, buf, n);
			total += n;
			if (out >= 0 && write_full(out, buf, n) < 0) {
				fprintf(stderr, "%s: %s: write error\n", prog, e->name);
				zi_free(z); free(r);
				return -1;
			}
		}
		if (n < 0) {
			fprintf(stderr, "%s: %s: %s\n", prog, e->name, zi_error(z));
			zi_free(z); free(r);
			return -1;
		}
		zi_free(z);
		free(r);
	}
	if (crc != e->crc || total != e->usize) {
		fprintf(stderr, "%s: %s: bad CRC or length\n", prog, e->name);
		return -1;
	}
	return 0;
}

/* ================================================================== */
/* unzip                                                              */
/* ================================================================== */
static int u_list, u_verbose, u_test, u_pipe, u_over = 0, u_junk;  /* u_over: 1 always, -1 never */
static const char *u_dir;

static int u_match(zentry *e, char **inc, int ninc, char **exc, int nexc)
{
	int i, ok = ninc == 0;
	for (i = 0; i < ninc; i++) if (wild_match(inc[i], e->name)) ok = 1;
	for (i = 0; i < nexc; i++) if (wild_match(exc[i], e->name)) ok = 0;
	return ok;
}

static int ask_replace(const char *name)
{
	char buf[16];
	FILE *tty;
	if (u_over > 0) return 1;
	if (u_over < 0) return 0;
	tty = fopen("/dev/tty", "r");
	if (!tty) return 0;
	for (;;) {
		fprintf(stderr, "replace %s? [y]es, [n]o, [A]ll, [N]one: ", name);
		fflush(stderr);
		if (!fgets(buf, sizeof buf, tty)) { fclose(tty); return 0; }
		if (buf[0] == 'y') { fclose(tty); return 1; }
		if (buf[0] == 'n') { fclose(tty); return 0; }
		if (buf[0] == 'A') { u_over = 1; fclose(tty); return 1; }
		if (buf[0] == 'N') { u_over = -1; fclose(tty); return 0; }
	}
}

static int unzip_main(int argc, char **argv)
{
	char *archive = 0, **inc, **exc, aname[1024];
	int ninc = 0, nexc = 0, i, n, fd, k, in_excl = 0;
	zentry *ents;
	unsigned long tot_u = 0, tot_c = 0;
	int files = 0;

	inc = calloc(argc + 1, sizeof(char *));
	exc = calloc(argc + 1, sizeof(char *));
	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (in_excl && a[0] != '-') { exc[nexc++] = argv[i]; continue; }
		if (a[0] == '-' && a[1]) {
			const char *o;
			in_excl = 0;
			for (o = a + 1; *o; o++) {
				switch (*o) {
				case 'l': u_list = 1; break;
				case 'v': u_list = 1; u_verbose = 1; break;
				case 't': u_test = 1; break;
				case 'p': u_pipe = 1; f_quiet = 1; break;
				case 'o': u_over = 1; break;
				case 'n': u_over = -1; break;
				case 'q': f_quiet = 1; break;
				case 'j': u_junk = 1; break;
				case 'x': in_excl = 1; break;
				case 'd':
					if (o[1]) u_dir = o + 1;
					else if (i + 1 < argc) u_dir = argv[++i];
					else goto usage;
					o += strlen(o) - 1;
					break;
				default: goto usage;
				}
			}
			continue;
		}
		if (!archive) archive = argv[i];
		else inc[ninc++] = argv[i];
	}
	if (!archive) goto usage;
	snprintf(aname, sizeof aname, "%s", archive);
	fd = open(aname, O_RDONLY);
	if (fd < 0 && !strchr(base_name(aname), '.')) {
		snprintf(aname, sizeof aname, "%s.zip", archive);
		fd = open(aname, O_RDONLY);
	}
	if (fd < 0) { fprintf(stderr, "unzip: cannot open %s\n", archive); return 9; }
	ents = read_directory(fd, &n, aname);
	if (!ents) return 9;

	if (u_list) {
		if (!f_quiet) printf("Archive:  %s\n", aname);
		if (u_verbose)
			printf(" Length   Method    Size  Cmpr    Date    Time   CRC-32   Name\n"
			       "--------  ------  ------- ---- ---------- ----- --------  ----\n");
		else
			printf("  Length      Date    Time    Name\n"
			       "---------  ---------- -----   ----\n");
		for (k = 0; k < n; k++) {
			zentry *e = &ents[k];
			char date[20];
			if (!u_match(e, inc, ninc, exc, nexc)) continue;
			sprintf(date, "%04u-%02u-%02u %02u:%02u", ((e->ddate >> 9) & 0x7f) + 1980, (e->ddate >> 5) & 15,
			        e->ddate & 31, (e->dtime >> 11) & 31, (e->dtime >> 5) & 63);
			if (u_verbose)
				printf("%8lu  %-6s %8lu %3d%% %s %08lx  %s\n", e->usize, e->method == 8 ? "Defl:N" : e->method ? "Other" : "Stored",
				       e->csize, e->usize ? (int)(100 - (e->csize * 100.0 / e->usize)) : 0, date, e->crc, e->name);
			else printf("%9lu  %s   %s\n", e->usize, date, e->name);
			tot_u += e->usize;
			tot_c += e->csize;
			files++;
		}
		if (u_verbose)
			printf("--------          -------  ---                            -------\n"
			       "%8lu         %8lu %3d%%                            %d file%s\n", tot_u, tot_c,
			       tot_u ? (int)(100 - tot_c * 100.0 / tot_u) : 0, files, files == 1 ? "" : "s");
		else
			printf("---------                     -------\n%9lu                     %d file%s\n",
			       tot_u, files, files == 1 ? "" : "s");
		return 0;
	}

	if (!f_quiet && !u_pipe) printf("Archive:  %s\n", aname);
	if (u_dir && !u_test && !u_pipe) {
		char probe[1024];
		snprintf(probe, sizeof probe, "%s/x", u_dir);
		make_parents(probe);
		if (chdir(u_dir) < 0) { fprintf(stderr, "unzip: %s: %s\n", u_dir, strerror(errno)); return 9; }
	}
	for (k = 0; k < n; k++) {
		zentry *e = &ents[k];
		char path[1024];
		int renamed, out, isdir;
		if (!u_match(e, inc, ninc, exc, nexc)) continue;
		files++;
		isdir = e->name[0] && e->name[strlen(e->name) - 1] == '/';
		if (u_test) {
			if (isdir) continue;
			if (!f_quiet) printf("    testing: %-40s ", e->name);
			fflush(stdout);
			if (extract_data(fd, e, -1) == 0) { if (!f_quiet) printf("OK\n"); }
			else { errors = 2; if (!f_quiet) printf("FAILED\n"); }
			continue;
		}
		if (u_pipe) {
			if (!isdir && extract_data(fd, e, 1) < 0) errors = 2;
			continue;
		}
		{
			const char *nm = u_junk ? base_name(e->name) : e->name;
			if (u_junk && isdir) continue;
			if (safe_path(nm, path, sizeof path, &renamed) < 0) {
				fprintf(stderr, "unzip: %s: unsafe name; skipped\n", e->name);
				errors = 1;
				continue;
			}
		}
		if (isdir) {
			char probe[1100];
			snprintf(probe, sizeof probe, "%s/x", path);
			make_parents(probe);
			if (!f_quiet) printf("   creating: %s\n", path);
			continue;
		}
		make_parents(path);
		{
			struct stat st;
			if (stat(path, &st) == 0 && !ask_replace(path)) continue;
		}
		unlink(path);
		out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
		if (out < 0) { fprintf(stderr, "unzip: %s: %s\n", path, strerror(errno)); errors = 2; continue; }
		if (!f_quiet) {
			printf("%s %s", e->method == 8 ? "  inflating:" : " extracting:", path);
			if (renamed) printf("  (from %s)", e->name);
			putchar('\n');
		}
		if (extract_data(fd, e, out) < 0) errors = 2;
		close(out);
		{
			struct utimbuf ut;
			ut.actime = ut.modtime = unix_time(e->dtime, e->ddate);
			utime(path, &ut);
			if ((e->made_by >> 8) == 3 && (e->extattr >> 16)) chmod(path, (e->extattr >> 16) & 0777);
			else if (e->extattr & 1) chmod(path, 0444);        /* DOS read-only */
		}
	}
	if (u_test && !f_quiet) {
		if (!errors) printf("No errors detected in compressed data of %s.\n", aname);
		else printf("At least one error was detected in %s.\n", aname);
	}
	if (!files && ninc) { fprintf(stderr, "unzip: no matching members\n"); return 11; }
	close(fd);
	return errors;
usage:
	fprintf(stderr,
	        "usage: unzip [-lvtpoqnj] [-d dir] archive[.zip] [member...] [-x pattern...]\n"
	        "  -l list   -v verbose list   -t test   -p extract to stdout\n"
	        "  -o overwrite   -n never overwrite   -j junk paths   -d extract into dir\n");
	return 10;
}

/* ================================================================== */
/* zip                                                                */
/* ================================================================== */
static int z_rec, z_junk, z_delete, z_level = 6, z_nodirs;
static char **z_excl;
static int z_nexcl;

typedef struct { int fd; unsigned long n; int err; } outctx;

static int out_fn(void *ctx, const unsigned char *buf, long len)
{
	outctx *o = ctx;
	o->n += len;
	if (write_full(o->fd, buf, len) < 0) { o->err = 1; return -1; }
	return 0;
}

typedef struct { unsigned char *p; unsigned long n, cap; } membuf;

static int mem_fn(void *ctx, const unsigned char *buf, long len)
{
	membuf *m = ctx;
	if (m->n + len > m->cap) return -1;         /* bigger than the original: give up */
	memcpy(m->p + m->n, buf, len);
	m->n += len;
	return 0;
}

static int no_compress(const char *name)
{
	static const char *ext[] = { ".zip", ".gz", ".tgz", ".z", ".bz2", ".xz", ".7z", ".rar", ".lzh", ".lha",
	                             ".arc", ".arj", ".jpg", ".jpeg", ".png", ".gif", ".mp3", ".ogg", ".mp4", 0 };
	const char *d = strrchr(base_name(name), '.');
	int i;
	if (!d) return 0;
	for (i = 0; ext[i]; i++) if (!strcasecmp(d, ext[i])) return 1;
	return 0;
}

static void zip_name(const char *path, char *out, size_t max, int dir)
{
	const char *p = z_junk ? base_name(path) : path;
	size_t n = 0;
	if (isalpha((unsigned char)p[0]) && p[1] == ':') p += 2;
	while (*p == '/' || *p == '\\') p++;
	while (p[0] == '.' && (p[1] == '/' || p[1] == '\\')) p += 2;
	for (; *p && n < max - 2; p++) out[n++] = *p == '\\' ? '/' : *p;
	while (n && out[n - 1] == '/') n--;
	if (dir && n) out[n++] = '/';
	out[n] = 0;
}

static void write_local(int fd, zentry *e)
{
	unsigned char h[30];
	put32(h, SIG_LOCAL);
	put16(h + 4, 20);
	put16(h + 6, e->flags);
	put16(h + 8, e->method);
	put16(h + 10, e->dtime);
	put16(h + 12, e->ddate);
	put32(h + 14, e->crc);
	put32(h + 18, e->csize);
	put32(h + 22, e->usize);
	put16(h + 26, strlen(e->name));
	put16(h + 28, 0);
	write_full(fd, h, 30);
	write_full(fd, e->name, strlen(e->name));
}

/* add one file or directory entry; returns 0 = ok */
static int add_entry(int fd, zentry *e, const char *path, const struct stat *st, int isdir)
{
	unsigned long start = (unsigned long)lseek(fd, 0L, SEEK_CUR);
	dos_time(st->st_mtime, &e->dtime, &e->ddate);
	e->made_by = MADE_BY;
	e->flags = 0;
	e->offset = start;
	e->extattr = isdir ? 0x10 : (st->st_mode & 0200) ? 0 : 1;
	e->crc = e->csize = e->usize = 0;
	e->method = 0;
	if (isdir) {
		write_local(fd, e);
		return 0;
	}
	{
		int in = open(path, O_RDONLY);
		static unsigned char buf[16384];
		long n;
		unsigned long size = (unsigned long)st->st_size;
		if (in < 0) { fprintf(stderr, "zip: %s: %s\n", path, strerror(errno)); return -1; }
		e->usize = size;
		if (z_level == 0 || no_compress(path) || size == 0) {
			/* stored */
			unsigned long crc = 0, done = 0;
			write_local(fd, e);
			while ((n = read(in, buf, sizeof buf)) > 0) {
				crc = zl_crc32(crc, buf, n);
				write_full(fd, buf, n);
				done += n;
			}
			e->crc = crc;
			e->csize = e->usize = done;
		} else if (size <= 65536) {
			/* small file: compress in memory, keep whichever is smaller */
			unsigned char *data = malloc(size + 1), *packed = malloc(size + 1);
			membuf m;
			zdef *z;
			if (!data || !packed || read_full(in, data, (long)size) < 0) {
				fprintf(stderr, "zip: %s: read error\n", path);
				free(data); free(packed); close(in);
				return -1;
			}
			e->crc = zl_crc32(0, data, (long)size);
			m.p = packed; m.n = 0; m.cap = size;
			z = zd_new(z_level, mem_fn, &m);
			if (z && zd_write(z, data, (long)size) == 0 && zd_finish(z) == 0 && m.n < size) {
				e->method = 8;
				e->csize = m.n;
				write_local(fd, e);
				write_full(fd, packed, (long)m.n);
			} else {
				e->method = 0;
				e->csize = size;
				write_local(fd, e);
				write_full(fd, data, (long)size);
			}
			if (z) zd_free(z);
			free(data);
			free(packed);
		} else {
			/* large file: deflate as it streams, then fix the header */
			outctx o;
			zdef *z;
			unsigned long crc = 0, done = 0;
			e->method = 8;
			write_local(fd, e);
			o.fd = fd; o.n = 0; o.err = 0;
			z = zd_new(z_level, out_fn, &o);
			if (!z) { fprintf(stderr, "zip: out of memory\n"); close(in); return -1; }
			while ((n = read(in, buf, sizeof buf)) > 0) {
				crc = zl_crc32(crc, buf, n);
				done += n;
				zd_write(z, buf, n);
			}
			zd_finish(z);
			zd_free(z);
			if (o.err) { fprintf(stderr, "zip: write error\n"); close(in); return -1; }
			e->crc = crc;
			e->usize = done;
			e->csize = o.n;
			{
				long end = (long)lseek(fd, 0L, SEEK_CUR);
				lseek(fd, (long)start, SEEK_SET);
				write_local(fd, e);
				lseek(fd, end, SEEK_SET);
			}
		}
		close(in);
	}
	return 0;
}

/* copy an entry unchanged from the old archive */
static int copy_entry(int in, int out, zentry *e)
{
	unsigned char lh[30], buf[8192];
	unsigned long left;
	unsigned long start = (unsigned long)lseek(out, 0L, SEEK_CUR);
	lseek(in, (long)e->offset, SEEK_SET);
	if (read_full(in, lh, 30) < 0 || get32(lh) != SIG_LOCAL) return -1;
	lseek(in, (long)(get16(lh + 26) + get16(lh + 28)), SEEK_CUR);
	e->offset = start;
	e->flags &= ~8;                         /* sizes are known now: no data descriptor */
	write_local(out, e);
	left = e->csize;
	while (left > 0) {
		long n = left < sizeof buf ? (long)left : (long)sizeof buf;
		if (read_full(in, buf, n) < 0) return -1;
		write_full(out, buf, n);
		left -= n;
	}
	return 0;
}

static void write_central(int fd, zentry *ents, int n)
{
	unsigned long start = (unsigned long)lseek(fd, 0L, SEEK_CUR), size;
	unsigned char h[46], end[22];
	int k, count = 0;
	for (k = 0; k < n; k++) {
		zentry *e = &ents[k];
		if (!e->name) continue;
		put32(h, SIG_CENTRAL);
		put16(h + 4, e->made_by ? e->made_by : MADE_BY);
		put16(h + 6, 20);
		put16(h + 8, e->flags);
		put16(h + 10, e->method);
		put16(h + 12, e->dtime);
		put16(h + 14, e->ddate);
		put32(h + 16, e->crc);
		put32(h + 20, e->csize);
		put32(h + 24, e->usize);
		put16(h + 28, strlen(e->name));
		put16(h + 30, 0);
		put16(h + 32, 0);
		put16(h + 34, 0);
		put16(h + 36, 0);
		put32(h + 38, e->extattr);
		put32(h + 42, e->offset);
		write_full(fd, h, 46);
		write_full(fd, e->name, strlen(e->name));
		count++;
	}
	size = (unsigned long)lseek(fd, 0L, SEEK_CUR) - start;
	put32(end, SIG_END);
	put16(end + 4, 0); put16(end + 6, 0);
	put16(end + 8, count); put16(end + 10, count);
	put32(end + 12, size);
	put32(end + 16, start);
	put16(end + 20, 0);
	write_full(fd, end, 22);
}

/* files to add, expanded */
typedef struct { char *path, *name; int isdir; struct stat st; } addfile;
static addfile *adds;
static int nadds, capadds;

static int z_excluded(const char *name)
{
	int i;
	for (i = 0; i < z_nexcl; i++)
		if (wild_match(z_excl[i], name) || wild_match(z_excl[i], base_name(name))) return 1;
	return 0;
}

static void collect(const char *path)
{
	struct stat st;
	char name[1024];
	if (stat(path, &st) < 0) { fprintf(stderr, "zip: %s: %s\n", path, strerror(errno)); errors = 18; return; }
	if (S_ISDIR(st.st_mode) && !z_rec) {
		/* like Info-ZIP: a directory without -r adds just its entry */
		zip_name(path, name, sizeof name, 1);
	} else zip_name(path, name, sizeof name, S_ISDIR(st.st_mode));
	if (z_excluded(name) || z_excluded(path)) return;
	if (name[0] && !(S_ISDIR(st.st_mode) && (z_nodirs || z_junk))) {
		if (nadds == capadds) {
			capadds = capadds ? capadds * 2 : 64;
			adds = realloc(adds, capadds * sizeof(addfile));
			if (!adds) { fprintf(stderr, "zip: out of memory\n"); exit(16); }
		}
		adds[nadds].path = strdup(path);
		adds[nadds].name = strdup(name);
		adds[nadds].isdir = S_ISDIR(st.st_mode);
		adds[nadds].st = st;
		nadds++;
	}
	if (S_ISDIR(st.st_mode) && z_rec) {
		DIR *d = opendir(path);
		struct dirent *de;
		if (!d) { fprintf(stderr, "zip: %s: %s\n", path, strerror(errno)); return; }
		while ((de = readdir(d)) != 0) {
			char sub[1024];
			if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
			path_join(sub, sizeof sub, path, de->d_name);
			collect(sub);
		}
		closedir(d);
	}
}

static int zip_main(int argc, char **argv)
{
	char archive[1024], tmpname[1100];
	int i, k, nold = 0, old = -1, out, in_excl = 0;
	zentry *olds = 0, *all;
	int nall = 0;
	struct stat ast;

	z_excl = calloc(argc + 1, sizeof(char *));
	archive[0] = 0;
	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (in_excl && a[0] != '-') { z_excl[z_nexcl++] = argv[i]; continue; }
		if (a[0] == '-' && a[1]) {
			const char *o;
			in_excl = 0;
			for (o = a + 1; *o; o++) {
				switch (*o) {
				case 'r': z_rec = 1; break;
				case 'j': z_junk = 1; break;
				case 'q': f_quiet = 1; break;
				case 'v': f_verbose = 1; break;
				case 'd': z_delete = 1; break;
				case 'D': z_nodirs = 1; break;
				case 'x': in_excl = 1; break;
				default:
					if (*o >= '0' && *o <= '9') z_level = *o - '0';
					else goto usage;
				}
			}
			continue;
		}
		if (!archive[0]) {
			snprintf(archive, sizeof archive, "%s", a);
			if (!strchr(base_name(archive), '.')) strcat(archive, ".zip");
			continue;
		}
		if (z_delete) {
			if (nadds == capadds) { capadds = capadds ? capadds * 2 : 64; adds = realloc(adds, capadds * sizeof(addfile)); }
			adds[nadds].name = strdup(a);
			adds[nadds].path = 0;
			nadds++;
		} else collect(a);
	}
	if (!archive[0] || (!nadds && !z_delete)) goto usage;

	if (stat(archive, &ast) == 0) {
		old = open(archive, O_RDONLY);
		if (old < 0) { fprintf(stderr, "zip: %s: %s\n", archive, strerror(errno)); return 15; }
		olds = read_directory(old, &nold, archive);
		if (!olds) return 3;
	} else if (z_delete) {
		fprintf(stderr, "zip: %s: not found\n", archive);
		return 13;
	}
	all = calloc(nold + nadds + 1, sizeof(zentry));
	if (!all) { fprintf(stderr, "zip: out of memory\n"); return 4; }

	/* write a new archive next to the old one, then replace it */
	if (old >= 0) {
		const char *b = base_name(archive);
		snprintf(tmpname, sizeof tmpname, "%.*sZI%05d.TMP", (int)(b - archive), archive, (int)(getpid() % 100000));
	} else snprintf(tmpname, sizeof tmpname, "%s", archive);
	out = open(tmpname, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (out < 0) { fprintf(stderr, "zip: %s: %s\n", tmpname, strerror(errno)); return 15; }

	for (k = 0; k < nold; k++) {
		int replaced = 0, j;
		for (j = 0; j < nadds; j++) {
			if (z_delete ? wild_match(adds[j].name, olds[k].name) : !strcmp(adds[j].name, olds[k].name)) {
				replaced = 1;
				break;
			}
		}
		if (replaced && z_delete) {
			if (!f_quiet) printf("deleting: %s\n", olds[k].name);
			continue;
		}
		if (replaced) continue;
		all[nall] = olds[k];
		if (copy_entry(old, out, &all[nall]) < 0) {
			fprintf(stderr, "zip: %s: cannot copy from the old archive\n", olds[k].name);
			errors = 3;
			continue;
		}
		nall++;
	}
	if (!z_delete) {
		for (i = 0; i < nadds; i++) {
			int was = 0;
			for (k = 0; k < nold; k++) if (!strcmp(adds[i].name, olds[k].name)) was = 1;
			all[nall].name = adds[i].name;
			if (adds[i].st.st_dev == ast.st_dev && adds[i].st.st_ino == ast.st_ino && old >= 0) continue;
			if (add_entry(out, &all[nall], adds[i].path, &adds[i].st, adds[i].isdir) < 0) { errors = 18; continue; }
			if (!f_quiet) {
				zentry *e = &all[nall];
				printf("%s %s ", was ? "updating:" : "  adding:", e->name);
				if (adds[i].isdir) printf("(stored 0%%)\n");
				else if (e->method == 8)
					printf("(deflated %d%%)\n", e->usize ? (int)(100 - e->csize * 100.0 / e->usize + 0.5) : 0);
				else printf("(stored 0%%)\n");
			}
			nall++;
		}
	}
	write_central(out, all, nall);
	if (close(out) < 0) { fprintf(stderr, "zip: write error\n"); unlink(tmpname); return 14; }
	if (old >= 0) {
		close(old);
		if (unlink(archive) < 0 || rename(tmpname, archive) < 0) {
			fprintf(stderr, "zip: cannot replace %s (new archive left in %s)\n", archive, tmpname);
			return 15;
		}
	}
	return errors;
usage:
	fprintf(stderr,
	        "usage: zip [-rjqdD0-9] [-x pattern...] archive[.zip] file...\n"
	        "  -r recurse into directories   -j junk (don't record) paths\n"
	        "  -d delete entries             -D no directory entries\n"
	        "  -0 store only   -1 fastest .. -9 best   -x exclude   -q quiet\n");
	return 16;
}

int main(int argc, char **argv)
{
	const char *b = base_name(argv[0]);
	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	if (!strncasecmp(b, "unzip", 5)) { prog = "unzip"; return unzip_main(argc, argv); }
	return zip_main(argc, argv);
}
