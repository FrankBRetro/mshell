/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * selftest - run every MSHELL command once to check that it starts and
 *            does its basic job
 *   selftest [-kv] [-l logfile] [name...]
 *
 * The tests run in a scratch folder (STEST.TMP in $TMPDIR, $TMP, $TEMP
 * or the current folder) with a few small files.  Each command's output
 * goes to a file and is checked for its exit code and an expected piece
 * of text.  With names, only the tests of those commands run.
 *
 * Every step is written to the log (SELFTEST.LOG in the current folder)
 * and the log is closed again straight away, so after a crash or a hang
 * its last "RUN" line names the command that did it.
 *
 *   -d  only log how this program sees its standard handles (diagnosis)
 *   -k  keep the scratch folder
 *   -v  show the output of every test, not only of failures
 *   -l  log to this file instead ("-l -" for no log)
 *
 * Exit status: the number of failed tests (0 = all passed).
 */
#include "common.h"
#include <fcntl.h>
#include <sys/wait.h>
#include "tosproc.h"

#define ANY   (-1)          /* any exit code: it only has to start */

typedef struct {
	const char *cmd;        /* command line ("quotes" group words) */
	const char *in;         /* standard input file, 0 = empty */
	int         rc;         /* expected exit code, or ANY */
	const char *want;       /* text the output must contain, or 0 */
	const char *made;       /* file that must exist afterwards, or 0 */
	const char *gone;       /* file that must not exist afterwards, or 0 */
	const char *out;        /* standard output goes here instead, or 0 */
} test;

static const test tests[] = {
	/* cmd                               in          rc   want            made          gone    out */
	{ "echo hello world",                0,          0,   "hello world",  0,            0,      0 },
	{ "pwd",                             0,          0,   "STEST",        0,            0,      0 },
	{ "ls",                              0,          0,   "fruit.txt",    0,            0,      0 },
	{ "ls -l",                           0,          0,   "fruit.txt",    0,            0,      0 },
	{ "ls -al d",                        0,          0,   "x.txt",        0,            0,      0 },
	{ "cat fruit.txt",                   0,          0,   "banana",       0,            0,      0 },
	{ "cat",                             "fruit.txt",0,   "cherry",       0,            0,      0 },
	{ "less fruit.txt",                  0,          0,   "banana",       0,            0,      0 },
	{ "grep apple fruit.txt",            0,          0,   "apple",        0,            0,      0 },
	{ "grep -c apple fruit.txt",         0,          0,   "2",            0,            0,      0 },
	{ "grep -q kiwi fruit.txt",          0,          1,   0,              0,            0,      0 },
	{ "sort fruit.txt",                  0,          0,   "apple\napple\nbanana\ncherry", 0, 0, 0 },
	{ "sort -r fruit.txt",               0,          0,   "cherry\nbanana", 0,          0,      0 },
	{ "uniq sorted.txt",                 0,          0,   "apple\nbanana\n", 0,         0,      0 },
	{ "uniq -c sorted.txt",              0,          0,   "2 apple",      0,            0,      0 },
	{ "cut -d , -f 2 nums.csv",          0,          0,   "one\ntwo",     0,            0,      0 },
	{ "mkdir newdir",                    0,          0,   0,              "newdir",     0,      0 },
	{ "cp fruit.txt copy.txt",           0,          0,   0,              "copy.txt",   0,      0 },
	{ "mv copy.txt moved.txt",           0,          0,   0,              "moved.txt",  "copy.txt", 0 },
	{ "chmod 644 moved.txt",             0,          0,   0,              0,            0,      0 },
	{ "rm moved.txt",                    0,          0,   0,              0,            "moved.txt", 0 },
	{ "find . -name x.txt",              0,          0,   "x.txt",        0,            0,      0 },
	{ "du -s .",                         0,          0,   0,              0,            0,      0 },
	{ "df",                              0,          ANY, 0,              0,            0,      0 },
	{ "xargs echo",                      "fruit.txt",0,   "banana apple", 0,            0,      0 },
	{ "cd d ls",                         0,          0,   "x.txt",        0,            0,      0 },
	{ "time echo timed",                 0,          0,   "timed",        0,            0,      0 },
	{ "man ls",                          0,          0,   "ls",           0,            0,      0 },
	{ "vi",                              0,          1,   "terminal",     0,            0,      0 },
	{ "gzip -c fruit.txt",               0,          0,   0,              "fruit.gz",   0,      "fruit.gz" },
	{ "gzip -t fruit.gz",                0,          0,   0,              0,            0,      0 },
	{ "zcat fruit.gz",                   0,          0,   "banana",       0,            0,      0 },
	{ "gunzip -c fruit.gz",              0,          0,   "cherry",       0,            0,      0 },
	{ "tar -cf t.tar fruit.txt d",       0,          0,   0,              "t.tar",      0,      0 },
	{ "tar -tf t.tar",                   0,          0,   "fruit.txt",    0,            0,      0 },
	{ "tar -xf t.tar -C newdir",         0,          0,   0,              "newdir/d/x.txt", 0,  0 },
	{ "zip -q z.zip fruit.txt nums.csv", 0,          0,   0,              "z.zip",      0,      0 },
	{ "unzip -l z.zip",                  0,          0,   "nums.csv",     0,            0,      0 },
	{ "unzip -t z.zip",                  0,          0,   0,              0,            0,      0 },
	{ "ps",                              0,          0,   "PID",          0,            0,      0 },
	{ "top -b -n 1",                     0,          0,   0,              0,            0,      0 },
	{ "uptime",                          0,          0,   0,              0,            0,      0 },
	{ "w",                               0,          0,   0,              0,            0,      0 },
	/* the shells themselves: builtins, an external command, a pipeline */
	{ "msh -c \"echo one\"",             0,          0,   "one",          0,            0,      0 },
	{ "msh -c \"ls d\"",                 0,          0,   "x.txt",        0,            0,      0 },
	{ "msh -c \"cat fruit.txt | sort | uniq\"", 0,   0,   "apple\nbanana", 0,           0,      0 },
	{ "msh -c \"false || echo two\"",    0,          0,   "two",          0,            0,      0 },
	{ "msh -c \"echo x > m.txt\"",       0,          0,   0,              "m.txt",      0,      0 },
	{ "ash -c \"Echo three\"",           0,          0,   "three",        0,            0,      0 },
	{ "ash -c \"List d\"",               0,          0,   "x.txt",        0,            0,      0 },
	{ "ash -c \"Version\"",              0,          ANY, 0,              0,            0,      0 },
};
#define NTESTS ((int)(sizeof tests / sizeof tests[0]))

static int f_keep, f_verbose, f_nolog, f_diag;
static char logpath[512], self_dir[512], prog_buf[600];

/* one line in the log, closed again at once so it survives a crash */
static void logf_(const char *fmt, const char *a, const char *b)
{
	FILE *f;
	if (!logpath[0]) return;
	if (!(f = fopen(logpath, "a"))) return;
	fprintf(f, fmt, a ? a : "", b ? b : "");
	fclose(f);
}

static void write_file(const char *name, const char *text)
{
	FILE *f = fopen(name, "w");
	if (f) { fputs(text, f); fclose(f); }
}

static int exists(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0;
}

/* does text contain want, ignoring case (TOS file names vary)? */
static int contains(const char *text, const char *want)
{
	size_t n = strlen(want);
	for (; *text; text++) if (!strncasecmp(text, want, n)) return 1;
	return 0;
}

/* split a command line into words; "..." groups (no other quoting) */
static int split(const char *line, char *buf, char **av, int max)
{
	int n = 0;
	strcpy(buf, line);
	while (*buf && n < max - 1) {
		while (*buf == ' ') buf++;
		if (!*buf) break;
		if (*buf == '"') {
			av[n++] = ++buf;
			while (*buf && *buf != '"') buf++;
		} else {
			av[n++] = buf;
			while (*buf && *buf != ' ') buf++;
		}
		if (*buf) *buf++ = 0;
	}
	av[n] = 0;
	return n;
}

/* the program for a command: next to us, in our parent folder (the
 * shells), then on $PATH */
static const char *locate(const char *name)
{
	static const char *ext[] = { ".ttp", ".tos", ".prg", "", 0 };
	char dir[512];
	int pass, i;
	strcpy(dir, self_dir);
	for (pass = 0; pass < 2 && dir[0]; pass++) {
		for (i = 0; ext[i]; i++) {
			char nm[64];
			snprintf(nm, sizeof nm, "%s%s", name, ext[i]);
			path_join(prog_buf, sizeof prog_buf, dir, nm);
			if (exists(prog_buf)) return prog_buf;
		}
		/* the parent folder */
		{
			char *b = (char *)base_name(dir);
			if (b <= dir + 1) break;
			b[-1] = 0;
		}
	}
	{
		const char *p = find_exe(name);
		if (p) { snprintf(prog_buf, sizeof prog_buf, "%s", p); return prog_buf; }
	}
	return 0;
}

/* run argv with stdin from in and stdout+stderr to out; the status in
 * wait() form, or -1 if it couldn't be started */
static int run(const char *prog, char **av, const char *in, const char *out)
{
	int s0, s1, s2, fi, fo, st;
	fflush(stdout); fflush(stderr);
	fi = open(in, O_RDONLY);
	fo = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (fi < 0 || fo < 0) {
		if (fi >= 0) close(fi);
		if (fo >= 0) close(fo);
		return -1;
	}
	s0 = dup(0); s1 = dup(1); s2 = dup(2);
	dup2(fi, 0); dup2(fo, 1); dup2(fo, 2);
	close(fi); close(fo);
	st = tp_run_wait(prog, av);
	dup2(s0, 0); dup2(s1, 1); dup2(s2, 2);
	close(s0); close(s1); close(s2);
	return st;
}

static char *slurp(const char *name)
{
	FILE *f = fopen(name, "rb");
	long n = 0, cap = 1024;
	char *b = malloc(cap + 1);
	int c;
	if (!b) return 0;
	if (f) {
		while ((c = getc(f)) != EOF) {
			if (c == '\r') continue;           /* TOS line ends */
			if (n == cap) { char *nb = realloc(b, cap * 2 + 1); if (!nb) break; b = nb; cap *= 2; }
			b[n++] = (char)c;
		}
		fclose(f);
	}
	b[n] = 0;
	return b;
}

/* show the first lines of a test's output, indented */
static void show(const char *text, int lines)
{
	const char *p = text;
	while (*p && lines-- > 0) {
		const char *e = strchr(p, '\n');
		int l = e ? (int)(e - p) : (int)strlen(p);
		printf("        | %.*s\n", l > 70 ? 70 : l, p);
		if (!e) break;
		p = e + 1;
	}
}

static int wanted(const test *t, int argc, char **argv, int first)
{
	char w[32];
	int i, l;
	if (first >= argc) return 1;
	for (l = 0; t->cmd[l] && t->cmd[l] != ' ' && l < 31; l++) w[l] = t->cmd[l];
	w[l] = 0;
	for (i = first; i < argc; i++) if (!strcasecmp(argv[i], w)) return 1;
	return 0;
}

/* ------------------------------------------------------------------ */
/* -d: how this program sees its standard handles (for chasing lost    */
/* output under MagiC); everything goes to the log                     */
/* ------------------------------------------------------------------ */
#ifdef __MINT__
#include <mint/basepage.h>
static long dg_hdl, dg_out[12];
static long dg_super(void)
{
	/* MagiC's structures: basepage p_procdata (0x60), PROCDATA magic
	 * 'Proc' and pr_handle at 662 (6 bytes each), FD fd_refcnt (4),
	 * fd_mode (6), fd_dev (8), fd_ddev (0x0c), fd_multi1 (0x30),
	 * fd_xdata (0x48); UPIPE owner (0), refcnt (4), pipe_len (8),
	 * pipe_waiting (10) */
	long bp = (long)_base, pd, fd, up;
	memset(dg_out, 0, sizeof dg_out);
	pd = *(long *)(bp + 0x60);
	dg_out[0] = pd;
	if (!pd || (pd & 1) || *(long *)pd != 0x50726F63L) return 0;
	fd = *(long *)(pd + 662 + dg_hdl * 6);
	dg_out[1] = fd;
	dg_out[2] = *(unsigned short *)(pd + 662 + dg_hdl * 6 + 4);   /* fh_flag */
	if (!fd || (fd & 1)) return 1;
	dg_out[3] = *(short *)(fd + 4);
	dg_out[4] = *(unsigned short *)(fd + 6);
	dg_out[5] = *(long *)(fd + 8);
	dg_out[6] = *(long *)(fd + 0x0c);
	dg_out[7] = *(long *)(fd + 0x30);
	up = *(long *)(fd + 0x48);
	dg_out[8] = up;
	if (up && !(up & 1) && up < 0x10000000L) {
		dg_out[9] = *(long *)up;
		dg_out[10] = *(short *)(up + 4);
		dg_out[11] = *(unsigned short *)(up + 8);
	}
	return 2;
}
#endif

static void diag(void)
{
	char line[300];
	int fd;
	sprintf(line, "diag: %s, pid %d, parent %d, basepage %lx\n", is_magic() ? "MagiC" : "MiNT",
	        (int)getpid(), (int)getppid(),
#ifdef __MINT__
	        (long)_base
#else
	        0L
#endif
	        );
	logf_("%s%s", line, 0);
	for (fd = 0; fd < 3; fd++) {
		struct stat st;
		int r = fstat(fd, &st);
		sprintf(line, "diag: fd %d: fstat %d mode %o ino %ld dev %ld, isatty %d\n", fd, r,
		        r == 0 ? (unsigned)st.st_mode : 0, r == 0 ? (long)st.st_ino : 0L,
		        r == 0 ? (long)st.st_dev : 0L, isatty(fd));
		logf_("%s%s", line, 0);
#ifdef __MINT__
		if (is_magic()) {
			long k;
			dg_hdl = fd;
			k = Supexec(dg_super);
			sprintf(line, "diag: fd %d: procdata %lx FD %lx fh_flag %lx | refcnt %ld mode %lx dev %lx ddev %lx multi1 %lx xdata %lx | upipe owner %lx refcnt %ld len %ld (%ld)\n",
			        fd, dg_out[0], dg_out[1], dg_out[2], dg_out[3], dg_out[4], dg_out[5], dg_out[6],
			        dg_out[7], dg_out[8], dg_out[9], dg_out[10], dg_out[11], k);
			logf_("%s%s", line, 0);
		}
#endif
	}
#ifdef __MINT__
	{
		long before = Foutstat(1), w, after, w2;
		static const char msg[] = "selftest -d: this line went to standard output by Fwrite\r\n";
		w = Fwrite(1, sizeof msg - 1, msg);
		after = Foutstat(1);
		w2 = Fwrite(2, 47, "selftest -d: and this one to the error output\r\n");
		sprintf(line, "diag: Foutstat(1) %ld, Fwrite(1) %ld, Foutstat(1) %ld, Fwrite(2) %ld\n",
		        before, w, after, w2);
		logf_("%s%s", line, 0);
		if (is_magic()) {
			dg_hdl = 1;
			Supexec(dg_super);
			sprintf(line, "diag: fd 1 after: upipe refcnt %ld len %ld\n", dg_out[10], dg_out[11]);
			logf_("%s%s", line, 0);
		}
	}
#endif
	{
		struct stat st;
		long w;
		int r, e;
		if (fstat(1, &st) == 0) {
			sprintf(line, "diag: fstat(1): st_blksize %ld st_blocks %ld st_size %ld\n",
			        (long)st.st_blksize, (long)st.st_blocks, (long)st.st_size);
			logf_("%s%s", line, 0);
		}
		errno = 0;
		w = write(1, "selftest -d: write() of 30 b\r\n", 30);
		sprintf(line, "diag: write(1, 30) = %ld errno %d\n", w, errno);
		logf_("%s%s", line, 0);
		errno = 0;
		r = printf("selftest -d: and this one by printf\n");
		e = errno;
		w = fflush(stdout);
		sprintf(line, "diag: printf = %d (errno %d), fflush = %ld, ferror %d, errno %d\n",
		        r, e, w, ferror(stdout), errno);
		logf_("%s%s", line, 0);
		clearerr(stdout);
		r = fputs("selftest -d: fputs + fflush\n", stdout);
		w = fflush(stdout);
		sprintf(line, "diag: fputs = %d, fflush = %ld, ferror %d, errno %d\n", r, w, ferror(stdout), errno);
		logf_("%s%s", line, 0);
	}
	logf_("diag: done\n%s%s", 0, 0);
}

static void usage(void)
{
	fprintf(stderr, "usage: selftest [-dkv] [-l logfile] [command...]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	char base[512], work[600], start[512], buf[512], *av[16], num[16];
	const char *d, *me;
	int i, first, nrun = 0, npass = 0, nfail = 0, nmiss = 0;
	char failed[1024] = "";

	for (first = 1; first < argc && argv[first][0] == '-' && argv[first][1]; first++) {
		const char *o = argv[first] + 1;
		if (!strcmp(argv[first], "--")) { first++; break; }
		for (; *o; o++) {
			if (*o == 'k') f_keep = 1;
			else if (*o == 'd') f_diag = 1;
			else if (*o == 'v') f_verbose = 1;
			else if (*o == 'l') {
				if (o[1] || first + 1 >= argc) usage();
				first++;
				if (strcmp(argv[first], "-")) snprintf(logpath, sizeof logpath, "%s", argv[first]);
				else f_nolog = 1;
				goto next;
			} else usage();
		}
		next: ;
	}

	if (!getcwd(start, sizeof start)) strcpy(start, ".");
	if (!logpath[0] && !f_nolog)
		path_join(logpath, sizeof logpath, start, "SELFTEST.LOG");
	if (f_nolog) logpath[0] = 0;
	else if (logpath[0] != '/' && logpath[0] != '\\' && !strchr(logpath, ':')) {
		path_join(buf, sizeof buf, start, logpath);
		strcpy(logpath, buf);
	}
	if (logpath[0]) { FILE *f = fopen(logpath, "w"); if (f) fclose(f); }
	if (f_diag) { diag(); return 0; }

	/* where are we?  the commands are next to us */
	me = strchr(argv[0], '/') || strchr(argv[0], '\\') || strchr(argv[0], ':') ? argv[0] : find_exe(argv[0]);
	if (me) {
		snprintf(self_dir, sizeof self_dir, "%s", me);
		*(char *)base_name(self_dir) = 0;
		if ((i = strlen(self_dir)) > 1) self_dir[i - 1] = 0;
	}

	/* scratch folder with a few files */
	d = getenv("TMPDIR");
	if (!d || !*d) d = getenv("TMP");
	if (!d || !*d) d = getenv("TEMP");
	snprintf(base, sizeof base, "%s", d && *d ? d : start);
	path_join(work, sizeof work, base, "STEST.TMP");
	if (exists(work)) {
		char *rav[4] = { "rm", "-r", work, 0 };
		const char *rm = locate("rm");
		if (rm) tp_run_wait(rm, rav);
	}
	if (mkdir(work, 0777) < 0 && !exists(work)) {
		fprintf(stderr, "selftest: cannot make %s: %s\n", work, strerror(errno));
		return 255;
	}
	if (chdir(work) < 0) {
		fprintf(stderr, "selftest: cannot enter %s: %s\n", work, strerror(errno));
		return 255;
	}
	write_file("fruit.txt", "banana\napple\ncherry\napple\n");
	write_file("sorted.txt", "apple\napple\nbanana\n");
	write_file("nums.csv", "1,one\n2,two\n");
	write_file("empty", "");
	mkdir("d", 0777);
	write_file("d/x.txt", "in d\n");
	setenv("PAGER", "", 1);           /* man: no pager */
	if (!getenv("MANPATH") && self_dir[0]) {
		/* not started from MSTerm: the MAN folder next to BIN */
		char m[600], *b2;
		snprintf(m, sizeof m, "%s", self_dir);
		b2 = (char *)base_name(m);
		if (b2 > m + 1) {
			b2[-1] = 0;
			path_join(buf, sizeof buf, m, "MAN");
			if (exists(buf)) setenv("MANPATH", buf, 1);
		}
	}

	printf("selftest: %s, commands from %s\n", is_magic() ? "MagiC" : "MiNT", self_dir[0] ? self_dir : "$PATH");
	printf("          working in %s", work);
	if (logpath[0]) printf(", log %s", logpath);
	printf("\n");
	logf_("selftest in %s%s\n", work, is_magic() ? " (MagiC)" : "");

	for (i = 0; i < NTESTS; i++) {
		const test *t = &tests[i];
		char line[256], *outtext, why[160];
		const char *prog;
		int st, ok = 1;

		if (!wanted(t, argc, argv, first)) continue;
		nrun++;
		split(t->cmd, line, av, 16);
		sprintf(num, "%2d/%d", i + 1, NTESTS);
		printf("[%s] %-38s ", num, t->cmd);
		fflush(stdout);

		prog = locate(av[0]);
		if (!prog) {
			printf("MISSING\n");
			logf_("MISSING %s\n", t->cmd, 0);
			nmiss++;
			nfail++;
			continue;
		}
		logf_("RUN  %s  (%s)\n", t->cmd, prog);
		st = run(prog, av, t->in ? t->in : "empty", t->out ? t->out : "OUTPUT");
		outtext = slurp(t->out ? "empty" : "OUTPUT");
		why[0] = 0;
		if (st == -1) { ok = 0; strcpy(why, "could not start"); }
		else if (WIFSIGNALED(st)) { ok = 0; sprintf(why, "killed by signal %d", WTERMSIG(st)); }
		else if (t->rc != ANY && WEXITSTATUS(st) != t->rc) {
			ok = 0; sprintf(why, "exit %d, expected %d", WEXITSTATUS(st), t->rc);
		} else if (t->want && outtext && !contains(outtext, t->want)) {
			ok = 0; strcpy(why, "output is missing \"");
			strncat(why, t->want, 40);
			strcat(why, "\"");
		} else if (t->made && !exists(t->made)) {
			ok = 0; sprintf(why, "%.60s was not made", t->made);
		} else if (t->gone && exists(t->gone)) {
			ok = 0; sprintf(why, "%.60s is still there", t->gone);
		}
		for (st = 0; why[st]; st++) if (why[st] == '\n') why[st] = '/';
		if (ok) {
			npass++;
			printf("ok\n");
			logf_("ok   %s\n", t->cmd, 0);
		} else {
			nfail++;
			printf("FAIL: %s\n", why);
			logf_("FAIL %s: %s\n", t->cmd, why);
			if (strlen(failed) + strlen(t->cmd) < sizeof failed - 4) {
				char w[32];
				int l;
				for (l = 0; t->cmd[l] && t->cmd[l] != ' ' && l < 31; l++) w[l] = t->cmd[l];
				w[l] = 0;
				if (!strstr(failed, w)) { strcat(failed, " "); strcat(failed, w); }
			}
		}
		if (outtext && (f_verbose || !ok)) show(outtext, f_verbose ? 20 : 4);
		free(outtext);
	}

	if (chdir(base) < 0 && chdir(start) < 0) ;
	if (!f_keep) {
		char *rav[4] = { "rm", "-r", work, 0 };
		const char *rm = locate("rm");
		if (rm) tp_run_wait(rm, rav);
	}

	printf("\n%d tests: %d passed, %d failed", nrun, npass, nfail);
	if (nmiss) printf(" (%d commands missing)", nmiss);
	printf("\n");
	if (nfail) printf("failed:%s\n", failed);
	sprintf(buf, "%d", nfail);
	{
		char pb[16];
		sprintf(pb, "%d", npass);
		logf_("done: %s passed, %s failed\n", pb, buf);
	}
	return nfail > 255 ? 255 : nfail;
}
