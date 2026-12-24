/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * tar - create, list and extract tape archives
 *   tar -c [-zvhp] [-f archive] [-C dir] [--exclude=pat] file...
 *   tar -t [-zv] [-f archive] [member...]
 *   tar -x [-zvkOp] [-f archive] [-C dir] [member...]
 * The old style without "-" (tar xvf file.tar) works too.
 *
 * POSIX ustar format, GNU long names and pax path headers are read.
 * gzip-compressed archives are recognised automatically when reading;
 * -z (or a .tgz / .tar.gz / .taz archive name) compresses when creating.
 * On TOS drives, names that do not fit 8.3 are shortened on extraction.
 */
#define CMD_STACK 65536L         /* deep folders, big buffers on the stack */
#include "common.h"
#include "archutil.h"
#include "zlite.h"
#include <dirent.h>
#include <pwd.h>
#include <grp.h>

#define BLOCK 512
#define RECORD (20 * BLOCK)

static int mode;                          /* 'c', 't', 'x' */
static int f_gzip, f_verbose, f_keep, f_stdout, f_deref, f_perm, f_absolute;
static const char *archive = "-";
static const char *chdir_to;
static const char **excludes;
static int nexcl;
static int errors;

/* ------------------------------------------------------------------ */
/* archive I/O: plain file or gzip stream                              */
/* ------------------------------------------------------------------ */
static int afd = -1;
static gzw *gw;
static gzr *gr;
static long blocks_out;
static dev_t arch_dev;
static ino_t arch_ino;

static void die(const char *msg)
{
	fprintf(stderr, "tar: %s\n", msg);
	exit(2);
}

static void out_block(const void *b)
{
	if (gw) { if (gzw_write(gw, b, BLOCK) < 0) die("write error"); }
	else if (write_full(afd, b, BLOCK) < 0) die("write error");
	blocks_out++;
}

/* read exactly one block; 0 at end of archive */
static int in_block(unsigned char *b)
{
	long got = 0;
	while (got < BLOCK) {
		long n = gr ? gzr_read(gr, b + got, BLOCK - got) : read(afd, b + got, BLOCK - got);
		if (n < 0) {
			fprintf(stderr, "tar: %s\n", gr ? gzr_error(gr) : strerror(errno));
			exit(2);
		}
		if (n == 0) break;
		got += n;
	}
	if (got == 0) return 0;
	if (got < BLOCK) { fprintf(stderr, "tar: unexpected end of archive\n"); exit(2); }
	return 1;
}

static int ends_with(const char *s, const char *suf)
{
	size_t a = strlen(s), b = strlen(suf);
	return a >= b && !strcasecmp(s + a - b, suf);
}

static void open_archive(void)
{
	if (mode == 'c') {
		if (!strcmp(archive, "-")) afd = 1;
		else {
			afd = open(archive, O_WRONLY | O_CREAT | O_TRUNC, 0666);
			if (afd < 0) { fprintf(stderr, "tar: %s: %s\n", archive, strerror(errno)); exit(2); }
			if (ends_with(archive, ".tgz") || ends_with(archive, ".gz") || ends_with(archive, ".taz"))
				f_gzip = 1;
		}
		{
			struct stat st;
			if (fstat(afd, &st) == 0 && S_ISREG(st.st_mode)) { arch_dev = st.st_dev; arch_ino = st.st_ino; }
		}
		if (f_gzip) {
			gw = gzw_open(afd, 6, 0, 0);
			if (!gw) die("cannot start compression (out of memory?)");
		}
	} else {
		if (!strcmp(archive, "-")) afd = 0;
		else {
			afd = open(archive, O_RDONLY);
			if (afd < 0) { fprintf(stderr, "tar: %s: %s\n", archive, strerror(errno)); exit(2); }
		}
		/* gzip is detected by its signature, -z or not */
		gr = gzr_open(afd, 1);
		if (!gr) die("out of memory");
		if (!gzr_is_gzip(gr) && f_gzip) die("archive is not gzip-compressed");
	}
}

static void close_archive(void)
{
	if (mode == 'c') {
		static unsigned char zero[BLOCK];
		out_block(zero);
		out_block(zero);
		while (blocks_out % (RECORD / BLOCK)) out_block(zero);
		if (gw && gzw_close(gw) < 0) die("write error");
		if (afd > 1) close(afd);
	} else {
		gzr_close(gr);
		if (afd > 0) close(afd);
	}
}

/* ------------------------------------------------------------------ */
/* headers                                                             */
/* ------------------------------------------------------------------ */
struct hdr {
	char name[100], mode[8], uid[8], gid[8], size[12], mtime[12], chksum[8];
	char type, linkname[100], magic[6], version[2], uname[32], gname[32];
	char devmajor[8], devminor[8], prefix[155], pad[12];
};

static void octal(char *f, int len, unsigned long long v)
{
	int i;
	f[len - 1] = 0;
	for (i = len - 2; i >= 0; i--) { f[i] = '0' + (v & 7); v >>= 3; }
}

static unsigned long long from_octal(const char *f, int len)
{
	unsigned long long v = 0;
	int i = 0;
	if ((unsigned char)f[0] == 0x80) {           /* GNU base-256 for big sizes */
		for (i = 1; i < len; i++) v = (v << 8) | (unsigned char)f[i];
		return v;
	}
	while (i < len && (f[i] == ' ' || f[i] == 0)) i++;
	for (; i < len && f[i] >= '0' && f[i] <= '7'; i++) v = v * 8 + (f[i] - '0');
	return v;
}

static void set_checksum(struct hdr *h)
{
	unsigned char *p = (unsigned char *)h;
	unsigned long sum = 0;
	int i;
	memset(h->chksum, ' ', 8);
	for (i = 0; i < BLOCK; i++) sum += p[i];
	octal(h->chksum, 7, sum);
	h->chksum[7] = ' ';
}

static int checksum_ok(const struct hdr *h)
{
	const unsigned char *p = (const unsigned char *)h;
	unsigned long want = (unsigned long)from_octal(h->chksum, 8), u = 0;
	long sgn = 0;
	int i;
	for (i = 0; i < BLOCK; i++) {
		int c = (i >= 148 && i < 156) ? ' ' : p[i];
		u += (unsigned char)c;
		sgn += (signed char)c;
	}
	return want == u || (long)want == sgn;
}

/* ------------------------------------------------------------------ */
/* create                                                              */
/* ------------------------------------------------------------------ */
static int excluded(const char *name)
{
	int i;
	for (i = 0; i < nexcl; i++)
		if (wild_match(excludes[i], name) || wild_match(excludes[i], base_name(name))) return 1;
	return 0;
}

/* archive name: forward slashes, no drive, no leading slash */
static void member_name(const char *path, char *out, size_t max, int dir)
{
	const char *p = path;
	size_t n = 0;
	if (!f_absolute) {
		if (isalpha((unsigned char)p[0]) && p[1] == ':') p += 2;
		while (*p == '/' || *p == '\\') p++;
		while (p[0] == '.' && (p[1] == '/' || p[1] == '\\')) p += 2;
	}
	for (; *p && n < max - 2; p++) out[n++] = *p == '\\' ? '/' : *p;
	while (n > 0 && out[n - 1] == '/') n--;
	if (dir && n) out[n++] = '/';
	out[n] = 0;
}

static void write_long_name(const char *name, char type)
{
	struct hdr h;
	size_t len = strlen(name) + 1, done;
	memset(&h, 0, sizeof h);
	strcpy(h.name, "././@LongLink");
	octal(h.mode, 8, 0644); octal(h.uid, 8, 0); octal(h.gid, 8, 0);
	octal(h.size, 12, len); octal(h.mtime, 12, 0);
	h.type = type;
	memcpy(h.magic, "ustar ", 6); memcpy(h.version, " ", 2);
	set_checksum(&h);
	out_block(&h);
	for (done = 0; done < len; done += BLOCK) {
		unsigned char b[BLOCK];
		memset(b, 0, BLOCK);
		memcpy(b, name + done, len - done < BLOCK ? len - done : BLOCK);
		out_block(b);
	}
}

static void fill_header(struct hdr *h, const char *name, const struct stat *st, char type, const char *link)
{
	size_t len = strlen(name);
	memset(h, 0, sizeof *h);
	if (len <= 100) memcpy(h->name, name, len);
	else {
		/* ustar: split into prefix / name at a slash */
		size_t cut = len - 1;
		while (cut > 0 && (name[cut] != '/' || len - cut - 1 > 100 || cut > 155)) cut--;
		if (cut > 0 && cut <= 155 && len - cut - 1 <= 100 && len - cut - 1 > 0) {
			memcpy(h->prefix, name, cut);
			memcpy(h->name, name + cut + 1, len - cut - 1);
		} else {
			write_long_name(name, 'L');
			memcpy(h->name, name, 100);
		}
	}
	octal(h->mode, 8, st->st_mode & 07777);
	octal(h->uid, 8, st->st_uid & 07777777);
	octal(h->gid, 8, st->st_gid & 07777777);
	octal(h->size, 12, type == '0' ? (unsigned long long)st->st_size : 0);
	octal(h->mtime, 12, (unsigned long long)st->st_mtime);
	h->type = type;
	if (link) {
		if (strlen(link) > 100) write_long_name(link, 'K');
		memcpy(h->linkname, link, strlen(link) < 100 ? strlen(link) : 100);
	}
	memcpy(h->magic, "ustar", 6);
	memcpy(h->version, "00", 2);
	{
		struct passwd *pw = getpwuid(st->st_uid);
		struct group *gr2 = getgrgid(st->st_gid);
		if (pw) strncpy(h->uname, pw->pw_name, 31);
		if (gr2) strncpy(h->gname, gr2->gr_name, 31);
	}
	octal(h->devmajor, 8, 0);
	octal(h->devminor, 8, 0);
	set_checksum(h);
}

static void add_path(const char *path)
{
	struct stat st;
	char name[1024];
	struct hdr h;
	int r = f_deref ? stat(path, &st) : lstat(path, &st);

	if (r < 0) {
		fprintf(stderr, "tar: %s: %s\n", path, strerror(errno));
		errors = 2;
		return;
	}
	if (excluded(path)) return;
	if (arch_ino && st.st_dev == arch_dev && st.st_ino == arch_ino) {
		fprintf(stderr, "tar: %s: file is the archive; not dumped\n", path);
		return;
	}
	if (S_ISDIR(st.st_mode)) {
		DIR *d;
		struct dirent *e;
		member_name(path, name, sizeof name, 1);
		if (name[0]) {
			fill_header(&h, name, &st, '5', 0);
			out_block(&h);
			if (f_verbose) fprintf(f_stdout || afd == 1 ? stderr : stdout, "%s\n", name);
		}
		d = opendir(path);
		if (!d) { fprintf(stderr, "tar: %s: %s\n", path, strerror(errno)); errors = 2; return; }
		while ((e = readdir(d)) != 0) {
			char sub[1024];
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			path_join(sub, sizeof sub, path, e->d_name);
			add_path(sub);
		}
		closedir(d);
		return;
	}
	member_name(path, name, sizeof name, 0);
#ifdef S_ISLNK
	if (S_ISLNK(st.st_mode)) {
		char target[1024];
		int l = readlink(path, target, sizeof target - 1);
		if (l < 0) { fprintf(stderr, "tar: %s: %s\n", path, strerror(errno)); errors = 2; return; }
		target[l] = 0;
		fill_header(&h, name, &st, '2', target);
		out_block(&h);
		if (f_verbose) fprintf(afd == 1 ? stderr : stdout, "%s\n", name);
		return;
	}
#endif
	if (!S_ISREG(st.st_mode)) {
		fprintf(stderr, "tar: %s: not a regular file; skipped\n", path);
		return;
	}
	{
		int fd = open(path, O_RDONLY);
		unsigned char buf[BLOCK * 16];
		long left = (long)st.st_size;
		if (fd < 0) { fprintf(stderr, "tar: %s: %s\n", path, strerror(errno)); errors = 2; return; }
		fill_header(&h, name, &st, '0', 0);
		out_block(&h);
		if (f_verbose) fprintf(afd == 1 ? stderr : stdout, "%s\n", name);
		while (left > 0) {
			long want = left < (long)sizeof buf ? left : (long)sizeof buf, n, k;
			n = read(fd, buf, want);
			if (n <= 0) {
				/* file shrank: pad with zeros so the archive stays valid */
				fprintf(stderr, "tar: %s: file shrank; padding with zeros\n", path);
				memset(buf, 0, sizeof buf);
				n = want;
				errors = 1;
			}
			if (n % BLOCK) memset(buf + n, 0, BLOCK - n % BLOCK);
			for (k = 0; k < n; k += BLOCK) out_block(buf + k);
			left -= n;
		}
		close(fd);
	}
}

/* ------------------------------------------------------------------ */
/* list / extract                                                      */
/* ------------------------------------------------------------------ */
static char **members;
static int nmembers;
static char *member_used;

static int wanted(const char *name)
{
	int i;
	if (!nmembers) return 1;
	for (i = 0; i < nmembers; i++) {
		size_t l = strlen(members[i]);
		if (wild_match(members[i], name) ||
		    (!strncmp(members[i], name, l) && (name[l] == '/' || name[l] == 0))) {
			member_used[i] = 1;
			return 1;
		}
	}
	return 0;
}

static void skip_data(unsigned long long size)
{
	unsigned char b[BLOCK];
	unsigned long long n = (size + BLOCK - 1) / BLOCK;
	while (n-- > 0) if (!in_block(b)) { fprintf(stderr, "tar: unexpected end of archive\n"); exit(2); }
}

/* read the data of a GNU long name / pax header into a malloc'ed string */
static char *read_data(unsigned long long size)
{
	char *s;
	unsigned long long got = 0;
	if (size > 1L << 20) die("header too large");
	s = malloc((size_t)size + BLOCK + 1);
	if (!s) die("out of memory");
	while (got < size) {
		if (!in_block((unsigned char *)s + got)) die("unexpected end of archive");
		got += BLOCK;
	}
	s[size] = 0;
	return s;
}

static void list_entry(const struct hdr *h, const char *name, const char *link, unsigned long long size)
{
	if (f_verbose) {
		char perm[11], date[20], owner[80];
		unsigned long m = (unsigned long)from_octal(h->mode, 8);
		time_t t = (time_t)from_octal(h->mtime, 12);
		struct tm *tm = localtime(&t);
		const char *rwx = "rwxrwxrwx";
		int i;
		perm[0] = h->type == '5' ? 'd' : h->type == '2' ? 'l' : h->type == '1' ? 'h' : '-';
		for (i = 0; i < 9; i++) perm[i + 1] = (m & (0400 >> i)) ? rwx[i] : '-';
		perm[10] = 0;
		if (tm) strftime(date, sizeof date, "%Y-%m-%d %H:%M", tm);
		else strcpy(date, "?");
		snprintf(owner, sizeof owner, "%s/%s", h->uname[0] ? h->uname : "0", h->gname[0] ? h->gname : "0");
		printf("%s %-12s %9llu %s %s", perm, owner, size, date, name);
		if (h->type == '2') printf(" -> %s", link);
		if (h->type == '1') printf(" link to %s", link);
		putchar('\n');
	} else puts(name);
}

static mode_t umask_now(void);

static void extract_entry(const struct hdr *h, const char *name, const char *linkto, unsigned long long size)
{
	char path[1024];
	int renamed;
	unsigned long m = (unsigned long)from_octal(h->mode, 8);
	time_t mt = (time_t)from_octal(h->mtime, 12);
	struct utimbuf ut;
	struct stat st;
	char type = h->type ? h->type : '0';

	if (f_stdout) {
		if (type == '0' || type == '7') {
			unsigned char b[BLOCK];
			unsigned long long left = size;
			while (left > 0) {
				if (!in_block(b)) die("unexpected end of archive");
				fwrite(b, 1, left < BLOCK ? (size_t)left : BLOCK, stdout);
				left -= left < BLOCK ? left : BLOCK;
			}
		} else skip_data(size);
		return;
	}
	if (safe_path(name, path, sizeof path, &renamed) < 0) {
		if (strcmp(name, "./") && strcmp(name, ".")) fprintf(stderr, "tar: %s: unsafe member name; skipped\n", name);
		skip_data(size);
		return;
	}
	if (f_verbose) {
		if (renamed) printf("%s -> %s\n", name, path);
		else puts(name);
	} else if (renamed) fprintf(stderr, "tar: %s: stored as %s (8.3 names)\n", name, path);
	make_parents(path);

	if (type == '5') {
		if (mkdir(path, 0777) < 0 && (stat(path, &st) < 0 || !S_ISDIR(st.st_mode))) {
			fprintf(stderr, "tar: %s: %s\n", path, strerror(errno));
			errors = 2;
		}
		if (f_perm) chmod(path, m & 07777);
		skip_data(size);
		return;
	}
	if (f_keep && lstat(path, &st) == 0) {
		fprintf(stderr, "tar: %s: already exists; not replaced\n", path);
		skip_data(size);
		return;
	}
	if (type == '2' || type == '1') {
		int r;
		char lpath[1024];
		int lr;
		unlink(path);
		r = type == '2' ? symlink(linkto, path) : -1;
		if (type == '1' && safe_path(linkto, lpath, sizeof lpath, &lr) == 0) {
			r = link(lpath, path);
			if (r < 0) {
				/* no hard links here: copy the file */
				int in = open(lpath, O_RDONLY), out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
				char buf[4096];
				long n;
				if (in >= 0 && out >= 0) {
					while ((n = read(in, buf, sizeof buf)) > 0) write_full(out, buf, n);
					r = 0;
				}
				if (in >= 0) close(in);
				if (out >= 0) close(out);
			}
		}
		if (r < 0) {
			fprintf(stderr, "tar: %s: cannot create %s link to %s\n", path,
			        type == '2' ? "symbolic" : "hard", linkto);
			errors = 1;
		}
		skip_data(size);
		return;
	}
	if (type != '0' && type != '7') {
		fprintf(stderr, "tar: %s: unsupported entry type '%c'; skipped\n", name, type);
		skip_data(size);
		return;
	}
	{
		int fd;
		unsigned char b[BLOCK];
		unsigned long long left = size;
		unlink(path);
		fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
		if (fd < 0) {
			fprintf(stderr, "tar: %s: %s\n", path, strerror(errno));
			errors = 2;
			skip_data(size);
			return;
		}
		while (left > 0) {
			long n = left < BLOCK ? (long)left : BLOCK;
			if (!in_block(b)) die("unexpected end of archive");
			if (write_full(fd, b, n) < 0) { fprintf(stderr, "tar: %s: write error\n", path); errors = 2; break; }
			left -= n;
		}
		while (left > 0) {       /* write failed: still consume the data */
			long n = left < BLOCK ? (long)left : BLOCK;
			if (!in_block(b)) break;
			left -= n;
		}
		close(fd);
	}
	ut.actime = ut.modtime = mt;
	utime(path, &ut);
	if (f_perm) chmod(path, m & 07777);
	else chmod(path, m & 0777 & ~umask_now());
}

static void read_archive(void)
{
	struct hdr h;
	char *longname = 0, *longlink = 0, *paxpath = 0, *paxlink = 0;
	int zeros = 0;

	for (;;) {
		char name[1024], link[1024];
		unsigned long long size;
		if (!in_block((unsigned char *)&h)) break;
		if (((unsigned char *)&h)[0] == 0) {
			int i, all = 1;
			for (i = 0; i < BLOCK; i++) if (((unsigned char *)&h)[i]) { all = 0; break; }
			if (all) { if (++zeros >= 2) break; continue; }
		}
		zeros = 0;
		if (!checksum_ok(&h)) {
			fprintf(stderr, "tar: archive damaged (header checksum); stopping\n");
			errors = 2;
			break;
		}
		size = from_octal(h.size, 12);
		if (h.type == 'L') { free(longname); longname = read_data(size); continue; }
		if (h.type == 'K') { free(longlink); longlink = read_data(size); continue; }
		if (h.type == 'x' || h.type == 'g') {
			char *d = read_data(size), *p = d;
			while (p < d + size && *p) {
				char *sp = strchr(p, ' ');
				long len = atol(p);
				if (!sp || len <= 0) break;
				if (h.type == 'x' && !strncmp(sp + 1, "path=", 5)) {
					free(paxpath);
					paxpath = malloc(len);
					snprintf(paxpath, len, "%.*s", (int)(p + len - sp - 7), sp + 6);
				} else if (h.type == 'x' && !strncmp(sp + 1, "linkpath=", 9)) {
					free(paxlink);
					paxlink = malloc(len);
					snprintf(paxlink, len, "%.*s", (int)(p + len - sp - 11), sp + 10);
				} else if (h.type == 'x' && !strncmp(sp + 1, "size=", 5)) {
					/* sizes over 8 GB - not for an Atari */
				}
				p += len;
			}
			free(d);
			continue;
		}
		/* full name */
		if (paxpath) snprintf(name, sizeof name, "%s", paxpath);
		else if (longname) snprintf(name, sizeof name, "%s", longname);
		else if (h.prefix[0] && !memcmp(h.magic, "ustar", 5) && h.magic[5] == 0)
			snprintf(name, sizeof name, "%.155s/%.100s", h.prefix, h.name);
		else snprintf(name, sizeof name, "%.100s", h.name);
		if (paxlink) snprintf(link, sizeof link, "%s", paxlink);
		else if (longlink) snprintf(link, sizeof link, "%s", longlink);
		else snprintf(link, sizeof link, "%.100s", h.linkname);
		free(longname); free(longlink); free(paxpath); free(paxlink);
		longname = longlink = paxpath = paxlink = 0;
		/* GNU dirs may lack the type: a name ending in '/' is a directory */
		if ((h.type == '0' || h.type == 0) && name[0] && name[strlen(name) - 1] == '/') h.type = '5';

		if (!wanted(name) || excluded(name)) { skip_data(h.type == '5' ? 0 : size); continue; }
		if (mode == 't') {
			list_entry(&h, name, link, size);
			skip_data(h.type == '0' || h.type == 0 || h.type == '7' ? size : 0);
		} else extract_entry(&h, name, link, h.type == '0' || h.type == 0 || h.type == '7' ? size : 0);
	}
	{
		int i;
		for (i = 0; i < nmembers; i++)
			if (!member_used[i]) { fprintf(stderr, "tar: %s: not found in archive\n", members[i]); errors = 2; }
	}
}

static mode_t umask_now(void)
{
	mode_t m = umask(0);
	umask(m);
	return m;
}

/* ------------------------------------------------------------------ */
static void usage(void)
{
	fprintf(stderr,
	        "usage: tar -c [-zvhpP] [-f archive] [-C dir] [--exclude=pat] file...\n"
	        "       tar -t [-zv] [-f archive] [member...]\n"
	        "       tar -x [-zvkOp] [-f archive] [-C dir] [member...]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	int i = 1, nexcl_max = 0;
	char **files;
	int nfiles = 0;

	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	excludes = calloc(argc + 1, sizeof(char *));
	files = calloc(argc + 1, sizeof(char *));
	(void)nexcl_max;

	/* old style: first argument is a bundle of letters without '-' */
	if (argc > 1 && argv[1][0] != '-') {
		const char *o;
		i = 2;
		for (o = argv[1]; *o; o++) {
			switch (*o) {
			case 'c': case 't': case 'x': mode = *o; break;
			case 'z': f_gzip = 1; break;
			case 'v': f_verbose = 1; break;
			case 'k': f_keep = 1; break;
			case 'O': f_stdout = 1; break;
			case 'h': f_deref = 1; break;
			case 'p': f_perm = 1; break;
			case 'P': f_absolute = 1; break;
			case 'f': if (i >= argc) usage(); archive = argv[i++]; break;
			case 'C': if (i >= argc) usage(); chdir_to = argv[i++]; break;
			default: fprintf(stderr, "tar: unknown option %c\n", *o); usage();
			}
		}
	}
	for (; i < argc; i++) {
		const char *a = argv[i];
		if (!strncmp(a, "--exclude=", 10)) { excludes[nexcl++] = a + 10; continue; }
		if (!strcmp(a, "--exclude") && i + 1 < argc) { excludes[nexcl++] = argv[++i]; continue; }
		if (!strcmp(a, "--help")) usage();
		if (a[0] == '-' && a[1] && strcmp(a, "-")) {
			const char *o;
			for (o = a + 1; *o; o++) {
				switch (*o) {
				case 'c': case 't': case 'x': mode = *o; break;
				case 'z': f_gzip = 1; break;
				case 'v': f_verbose = 1; break;
				case 'k': f_keep = 1; break;
				case 'O': f_stdout = 1; break;
				case 'h': f_deref = 1; break;
				case 'p': f_perm = 1; break;
				case 'P': f_absolute = 1; break;
				case 'f': case 'C': {
					const char *v = o[1] ? o + 1 : (i + 1 < argc ? argv[++i] : 0);
					if (!v) usage();
					if (*o == 'f') archive = v; else chdir_to = v;
					o += strlen(o) - 1;
					break;
				}
				default: fprintf(stderr, "tar: unknown option -%c\n", *o); usage();
				}
			}
			continue;
		}
		files[nfiles++] = (char *)a;
	}
	if (!mode) { fprintf(stderr, "tar: one of -c, -t or -x is needed\n"); usage(); }
	if (mode == 'c' && !nfiles) die("refusing to create an empty archive");
	if (mode == 'c' && !strcmp(archive, "-") && isatty(1)) die("refusing to write an archive to the terminal (use -f)");

	open_archive();                          /* before -C: the name is relative to here */
	if (chdir_to && chdir(chdir_to) < 0) {
		fprintf(stderr, "tar: %s: %s\n", chdir_to, strerror(errno));
		return 2;
	}
	if (mode == 'c') {
		for (i = 0; i < nfiles; i++) add_path(files[i]);
	} else {
		members = files;
		nmembers = nfiles;
		member_used = calloc(nfiles + 1, 1);
		read_archive();
	}
	close_archive();
	fflush(stdout);
	return errors;
}
