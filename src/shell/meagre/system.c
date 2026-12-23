/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * system.c - MeagREDOS system commands on MiNT: Assign, Avail, Break,
 * ChangeTaskPri, Clip, CPU, DiskChange, Format, Info, Install, Relabel,
 * Reboot, RequestChoice, RequestFile, RequestString, SetClock, Status,
 * Uptime, Version, WBRun, IconX ... and the command table.
 */

static const char a_verstr[] = "$VER: ash " VERSION " (11.11.2026)";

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
static int a_cookie(const char *id, long *val)
{
	a_cookie_id = ((long)id[0] << 24) | ((long)id[1] << 16) | ((long)id[2] << 8) | id[3];
	if (!Supexec(a_find_cookie_super)) return 0;
	*val = a_cookie_val;
	return 1;
}
static long a_tos_version_super(void) { return *(unsigned short *)(*(long *)0x4f2L + 2); }
static long a_phystop_super(void) { return *(long *)0x42eL; }
static long a_ramtop_super(void) { return *(long *)0x5a4L; }
#endif

static const char *a_version_string(void)
{
	static char v[64];
#ifdef __MINT__
	long mint = 0, tos = Supexec(a_tos_version_super);
	if (a_cookie("MiNT", &mint)) snprintf(v, sizeof v, "MiNT %ld.%ld, TOS %lx.%02lx", (mint >> 8) & 0xff, mint & 0xff, (tos >> 8) & 0xff, tos & 0xff);
	else snprintf(v, sizeof v, "TOS %lx.%02lx", (tos >> 8) & 0xff, tos & 0xff);
#else
	snprintf(v, sizeof v, "host test build");
#endif
	return v;
}

/* ---------------------------------------------------------------- */
/* ASSIGN                                                            */
/* ---------------------------------------------------------------- */
static void a_abs_display(const char *host, char *out, int max)
{
	char cwd[512], full[700];
	/* a directory: let the system resolve "..", links etc. */
	if (a_is_dir(host) && getcwd(cwd, sizeof cwd) && chdir(host) == 0) {
		int ok = getcwd(full, sizeof full) != 0;
		if (chdir(cwd) < 0) { /* can't happen: we were just there */ }
		if (ok) { a_display(full, out, max); return; }
	}
	if (host[0] == '/' || (host[0] && host[1] == ':')) snprintf(full, sizeof full, "%s", host);
	else if (getcwd(cwd, sizeof cwd)) {
		if (!strcmp(host, ".")) snprintf(full, sizeof full, "%s", cwd);
		else snprintf(full, sizeof full, "%s/%s", cwd, host);
	} else snprintf(full, sizeof full, "%s", host);
	a_display(full, out, max);
}

static void a_assign_list(int vols, int dirs, int devs)
{
	int i;
	long map = a_drvmap();
	if (vols) {
		printf("Volumes:\n");
		for (i = 2; i < 26; i++) {
			char lab[64];
			if ((map & (1L << i)) && a_drive_label('A' + i, lab, sizeof lab)) printf("%s [Mounted] (%c:)\n", lab, 'A' + i);
		}
	}
	if (dirs) {
		if (!a_assigns_loaded) a_load_assigns();
		printf("\nDirectories:\n");
		printf("%-14s %s\n", "SYS", a_base);
		printf("%-14s %sENV/\n", "ENV", a_base);
		printf("%-14s %sENV/\n", "ENVARC", a_base);
		printf("%-14s %sBIN/\n", "UNIX", a_base);
		printf("%-14s %s\n", "RAM", a_ramdir());
		if (!(map & (1L << ('S' - 'A')))) printf("%-14s %sS/\n", "S", a_base);
		if (!(map & (1L << ('L' - 'A')))) printf("%-14s %sL/\n", "L", a_base);
		if (!(map & (1L << ('T' - 'A')))) printf("%-14s %s\n", "T", a_tmpdir());
		for (i = 0; i < a_nassign; i++) {
			const char *t = a_assigns[i].target, *semi;
			printf("%-14s ", a_assigns[i].name);
			while ((semi = strchr(t, ';')) != 0) { printf("%.*s\n%-14s + ", (int)(semi - t), t, ""); t = semi + 1; }
			printf("%s\n", t);
		}
	}
	if (devs) {
		printf("\nDevices:\n");
		for (i = 0; i < 26; i++) if (map & (1L << i)) printf("%c: ", 'A' + i);
		printf("\nDF0: DF1: = A: B:,  DH0: DH1: ... = C: D: ...\n");
	}
}

static int c_assign(rargs *r, const char *al)
{
	const char *nm = ra_str(r, "NAME");
	strlist *t = ra_multi(r, "TARGET");
	char name[32];
	a_assign *as;
	int i;
	(void)al;
	if (!nm || ra_sw(r, "LIST")) {
		int v = ra_sw(r, "VOLS"), d = ra_sw(r, "DIRS"), dv = ra_sw(r, "DEVICES");
		if (!v && !d && !dv) v = d = dv = 1;
		a_assign_list(v, d, dv);
		return 0;
	}
	snprintf(name, sizeof name, "%s", nm);
	if (name[0] && name[strlen(name) - 1] == ':') name[strlen(name) - 1] = 0;
	if (!name[0] || strchr(name, '/') || strchr(name, ':')) { a_fault("ASSIGN", 210); return A_ERROR; }
	if (strlen(name) == 1) {
		fprintf(stderr, "ASSIGN: %s: is a drive letter (single-letter names always mean drives here)\n", name);
		return A_ERROR;
	}
	a_load_assigns();
	as = a_find_assign(name, strlen(name));
	if (ra_sw(r, "EXISTS")) {
		char buf[420];
		if (as) { printf("%s: %s\n", as->name, as->target); return 0; }
		if (a_builtin_device(name, strlen(name), buf, sizeof buf)) { printf("%s: %s\n", name, buf); return 0; }
		return A_WARN;
	}
	if (!t || !t->n || ra_sw(r, "DISMOUNT")) {                     /* "ASSIGN NAME:" removes it */
		if (!as) { fprintf(stderr, "ASSIGN: can't cancel %s:\n", name); return A_WARN; }
		*as = a_assigns[--a_nassign];
		a_save_assigns();
		return 0;
	}
	{
		str val;
		sinit(&val);
		if ((ra_sw(r, "ADD") || ra_sw(r, "REMOVE")) && as) sadds(&val, as->target);
		for (i = 0; i < t->n; i++) {
			char *h = a_path_or_fault(t->v[i], "ASSIGN"), disp[400];
			if (!h) { free(val.s); return A_ERROR; }
			if (!ra_sw(r, "DEFER") && !ra_sw(r, "PATH") && !ra_sw(r, "REMOVE") && !a_is_dir(h)) {
				fprintf(stderr, "Can't find %s\n", t->v[i]);
				a_result2 = 205;
				free(h); free(val.s);
				return A_ERROR;
			}
			a_abs_display(h, disp, sizeof disp);
			free(h);
			if (ra_sw(r, "REMOVE")) {
				char *p = strstr(val.s, disp);
				if (p) {
					size_t l = strlen(disp);
					if (p[l] == ';') l++;
					else if (p > val.s && p[-1] == ';') { p--; l++; }
					memmove(p, p + l, strlen(p + l) + 1);
					val.len = strlen(val.s);
				}
				continue;
			}
			if (val.len) sadd(&val, ';');
			sadds(&val, disp);
		}
		if (!val.len) {
			if (as) *as = a_assigns[--a_nassign];
		} else {
			if (!as) {
				if (a_nassign >= A_MAXASSIGN) { fprintf(stderr, "ASSIGN: too many assigns\n"); free(val.s); return A_ERROR; }
				as = &a_assigns[a_nassign++];
				snprintf(as->name, sizeof as->name, "%s", name);
			}
			snprintf(as->target, sizeof as->target, "%s", val.s);
		}
		free(val.s);
	}
	if (a_save_assigns() < 0) { fprintf(stderr, "ASSIGN: can't save %sASSIGN.LST\n", a_base); return A_ERROR; }
	return 0;
}

/* ---------------------------------------------------------------- */
/* AVAIL / INFO                                                      */
/* ---------------------------------------------------------------- */
#ifdef __MINT__
static long a_free_mem(short type, long *largest)
{
	void *blk[48];
	long tot = 0;
	int n = 0;
	*largest = Mxalloc(-1L, type);
	if (*largest < 0) *largest = 0;
	while (n < 48) {
		long sz = Mxalloc(-1L, type), p;
		if (sz < 16) break;
		p = Mxalloc(sz, type);
		if (p <= 0) break;
		blk[n++] = (void *)p;
		tot += sz;
	}
	while (n--) Mfree(blk[n]);
	return tot;
}
#endif

static int c_avail(rargs *r, const char *al)
{
	long chip_free = 0, chip_max = 0, chip_big = 0, fast_free = 0, fast_max = 0, fast_big = 0;
	(void)al;
#ifdef __MINT__
	{
		long top = Supexec(a_ramtop_super);
		chip_free = a_free_mem(0, &chip_big);
		chip_max = Supexec(a_phystop_super);
		fast_free = a_free_mem(1, &fast_big);
		fast_max = top > 0x1000000L ? top - 0x1000000L : 0;
		if (fast_max < fast_free) fast_max = fast_free;
	}
#else
	{
		sysinfo_t si;
		sys_info(&si);
		chip_max = si.mem_total > 0 ? si.mem_total : 0;
		chip_free = si.mem_free > 0 ? si.mem_free : 0;
		chip_big = chip_free;
	}
#endif
	if (ra_sw(r, "CHIP")) { printf("%ld\n", chip_free); return 0; }
	if (ra_sw(r, "FAST")) { printf("%ld\n", fast_free); return 0; }
	if (ra_sw(r, "TOTAL")) { printf("%ld\n", chip_free + fast_free); return 0; }
	printf("Type   Available    In-Use   Maximum   Largest\n");
	printf("chip  %10ld%10ld%10ld%10ld\n", chip_free, chip_max - chip_free, chip_max, chip_big);
	printf("fast  %10ld%10ld%10ld%10ld\n", fast_free, fast_max - fast_free, fast_max, fast_big);
	printf("total %10ld%10ld%10ld%10ld\n", chip_free + fast_free, chip_max + fast_max - chip_free - fast_free,
	       chip_max + fast_max, chip_big > fast_big ? chip_big : fast_big);
	printf("(chip = ST RAM, fast = TT/alternate RAM)\n");
	return 0;
}

static void a_kmg(double bytes, char *out)
{
	if (bytes < 10000.0 * 1024) sprintf(out, "%.0fK", bytes / 1024);
	else if (bytes < 10000.0 * 1024 * 1024) sprintf(out, "%.0fM", bytes / (1024.0 * 1024));
	else sprintf(out, "%.0fG", bytes / (1024.0 * 1024 * 1024));
}

static int a_info_drive(int letter)
{
	double total, freeb;
	char s1[16], s2[16], s3[16], lab[64];
#ifdef __MINT__
	_DISKINFO di;
	if (Dfree(&di, letter - 'A' + 1) < 0) {
		printf("%c:      No disk present\n", letter);
		return 0;
	}
	total = (double)di.b_total * di.b_secsiz * di.b_clsiz;
	freeb = (double)di.b_free * di.b_secsiz * di.b_clsiz;
#else
	struct statvfs sv;
	if (statvfs("/", &sv) < 0) return -1;
	total = (double)sv.f_blocks * sv.f_frsize;
	freeb = (double)sv.f_bavail * sv.f_frsize;
#endif
	a_kmg(total, s1); a_kmg(total - freeb, s2); a_kmg(freeb, s3);
	if (!a_drive_label(letter, lab, sizeof lab)) strcpy(lab, "");
	printf("%c:     %7s %7s %7s %3d%%    0  Read/Write %s\n", letter, s1, s2, s3,
	       total > 0 ? (int)((total - freeb) * 100 / total) : 0, lab);
	return 0;
}

static int c_info(rargs *r, const char *al)
{
	const char *dev = ra_str(r, "DEVICE");
	long map = a_drvmap();
	int i;
	(void)al;
	printf("\nMounted disks:\nUnit      Size    Used    Free Full Errs   Status   Name\n");
	if (dev) {
		char *h = a_path_or_fault(dev, "INFO");
		int letter;
		if (!h) return A_ERROR;
		letter = (h[1] == ':') ? toupper((unsigned char)h[0]) : 'C';
		free(h);
		a_info_drive(letter);
	} else {
		for (i = 2; i < 26; i++) if ((map & (1L << i)) && i != 'U' - 'A') a_info_drive('A' + i);
		printf("(floppies A: B: are shown with INFO DF0: / INFO A:)\n");
	}
	printf("\n");
	return 0;
}

/* ---------------------------------------------------------------- */
/* processes: STATUS / BREAK / CHANGETASKPRI / UPTIME                */
/* ---------------------------------------------------------------- */
static void a_proc_name(const procinfo *p, char *out, int max)
{
	const char *b = a_file_part(p->name);
	snprintf(out, max, "%s", b);
}

static int c_status(rargs *r, const char *al)
{
	procinfo *p;
	int n = proc_list(&p), i, found = 0, full = ra_sw(r, "FULL");
	long only = ra_num(r, "PROCESS", -1);
	const char *com = ra_str(r, "COMMAND");
	(void)al;
	if (n < 0) { fprintf(stderr, "STATUS: can't read the process table\n"); return A_ERROR; }
	for (i = 0; i < n; i++) {
		char nm[80];
		a_proc_name(&p[i], nm, sizeof nm);
		if (com) {
			char base[80], *dot;
			snprintf(base, sizeof base, "%s", nm);
			if ((dot = strrchr(base, '.')) != 0) *dot = 0;
			if (a_eq(base, com) || a_eq(nm, com)) { printf("%d\n", p[i].pid); found = 1; }
			continue;
		}
		if (only >= 0 && p[i].pid != only) continue;
		found = 1;
		printf("Process %3d: ", p[i].pid);
		if (full) {
			printf("Pri %3d ", p[i].pri);
			if (p[i].mem >= 0) printf("Mem %6ldK ", (p[i].mem + 1023) / 1024); else printf("Mem      - ");
		}
		printf("Loaded as command: %s\n", nm);
	}
	free(p);
	if (!found) {
		if (only >= 0) printf("Process %ld does not exist\n", only);
		return A_WARN;
	}
	return 0;
}

static int c_break(rargs *r, const char *al)
{
	long pid = ra_num(r, "PROCESS", -1);
	int sig = SIGINT;
	(void)al;
	if (ra_sw(r, "D")) sig = SIGQUIT;
	if (ra_sw(r, "E")) sig = SIGUSR1;
	if (ra_sw(r, "F")) sig = SIGUSR2;
	if (ra_sw(r, "ALL") || ra_sw(r, "C")) sig = SIGINT;
	if (pid <= 0) { fprintf(stderr, "BREAK: process number needed\n"); return A_ERROR; }
	if (sh_kill((pid_t)pid, sig) < 0) {
		fprintf(stderr, "BREAK: process %ld does not exist\n", pid);
		return A_WARN;
	}
	return 0;
}

static int c_changetaskpri(rargs *r, const char *al)
{
	long pri = ra_num(r, "PRI", 0), pid = ra_num(r, "PROCESS", 0);
	int nice_v;
	(void)al;
	if (pri < -128 || pri > 127) { fprintf(stderr, "CHANGETASKPRI: priority must be -128 .. 127\n"); return A_ERROR; }
	/* MeagREDOS priority (higher = more CPU) to a nice value (-20 .. 20) */
	nice_v = (int)(-pri);
	if (nice_v < -20) nice_v = -20;
	if (nice_v > 20) nice_v = 20;
	if (setpriority(PRIO_PROCESS, (int)pid, nice_v) < 0) {
		fprintf(stderr, "CHANGETASKPRI: %s\n", a_fault_text(a_errno_code(errno)));
		return A_ERROR;
	}
	return 0;
}

static int c_uptime(rargs *r, const char *al)
{
	sysinfo_t si;
	long s;
	(void)r; (void)al;
	sys_info(&si);
	if (si.uptime < 0) { fprintf(stderr, "UPTIME: not known\n"); return A_WARN; }
	s = si.uptime;
	printf("Up %ld day%s, %02ld:%02ld:%02ld\n", s / 86400, s / 86400 == 1 ? "" : "s", (s / 3600) % 24, (s / 60) % 60, s % 60);
	return 0;
}

/* ---------------------------------------------------------------- */
/* VERSION / CPU                                                     */
/* ---------------------------------------------------------------- */
static int a_find_ver(const char *host, char *out, int max)
{
	int fd = open(host, O_RDONLY), n, keep = 0;
	char buf[4096 + 8];
	if (fd < 0) return -1;
	out[0] = 0;
	while ((n = read(fd, buf + keep, 4096)) > 0) {
		int i, len = n + keep;
		for (i = 0; i + 5 <= len; i++) {
			if (!memcmp(buf + i, "$VER:", 5)) {
				int j = i + 5, k = 0;
				while (j < len && buf[j] == ' ') j++;
				if (len - j < 120) {               /* string may cross the buffer */
					int more = read(fd, buf + len, sizeof buf - len - 1);
					if (more > 0) len += more;
				}
				while (j < len && buf[j] && buf[j] != '\n' && buf[j] != '\r' && k < max - 1) out[k++] = buf[j++];
				out[k] = 0;
				close(fd);
				return 0;
			}
		}
		keep = len < 5 ? len : 5;
		memmove(buf, buf + len - keep, keep);
	}
	close(fd);
	return -1;
}

/* Tutorial: the safe guided tour (UNIX:tutorial, in a practice folder) */
static int c_tutorial(rargs *r, const char *al)
{
	char *prog = a_unix_prog("tutorial"), n[24];
	long step = ra_num(r, "STEP", 0);
	str o;
	int rc;
	(void)al;
	if (!prog) { fprintf(stderr, "Tutorial: UNIX:tutorial is missing\n"); return A_ERROR; }
	sinit(&o);
	a_shq(&o, prog);
	sadds(&o, " ash");
	if (step > 0) { sprintf(n, " %ld", step); sadds(&o, n); }
	rc = run_line(o.s);
	free(o.s);
	free(prog);
	return rc ? A_WARN : 0;
}

/* RX: a STREX script (ARexx's RX: RX on the PATH, or in the folder STREX names) */
static int c_rx(rargs *r, const char *al)
{
	const char *name = ra_str(r, "NAME"), *args = ra_str(r, "ARGS");
	char *prog = find_rx();
	str o;
	int rc;
	(void)al;
	if (!prog) { fprintf(stderr, "RX: STREX's RX isn't on the path\n"); return A_ERROR; }
	sinit(&o);
	a_shq(&o, prog);
	sadd(&o, ' ');
	a_shq(&o, name);
	if (args && *args) { sadd(&o, ' '); sadds(&o, args); }
	rc = run_line(o.s);
	free(o.s);
	free(prog);
	return rc;
}

/* SelfTest: MSHELL's selftest with ASH's own tests (ALL: everything,
 * PERF: the speed checks) */
static int c_selftest(rargs *r, const char *al)
{
	char *prog = a_unix_prog("selftest");
	str o;
	int rc;
	(void)al;
	if (!prog) { fprintf(stderr, "SelfTest: UNIX:selftest is missing\n"); return A_ERROR; }
	sinit(&o);
	a_shq(&o, prog);
	if (ra_sw(r, "PERF")) sadds(&o, " -p");
	else if (!ra_sw(r, "ALL")) sadds(&o, " ash");
	rc = run_line(o.s);
	free(o.s);
	free(prog);
	return rc ? A_WARN : 0;
}

static int c_version(rargs *r, const char *al)
{
	const char *nm = ra_str(r, "NAME");
	char v[200];
	long want_v = ra_num(r, "VERSION", -1), want_r = ra_num(r, "REVISION", -1);
	(void)al;
	if (!nm) {
		printf("%s\n%s\n", a_version_string(), a_verstr + 6);
		return 0;
	}
	if (!ra_sw(r, "FILE") && a_find_cmd(nm)) snprintf(v, sizeof v, "%s %s (ash)", a_find_cmd(nm)->name, VERSION);
	else {
		char *h = a_find_program(nm);
		if (!h) h = a_path(nm);
		if (!h || a_find_ver(h, v, sizeof v) < 0) {
			fprintf(stderr, "Could not find version information for '%s'\n", nm);
			free(h);
			return A_FAIL;
		}
		free(h);
	}
	printf("%s\n", v);
	if (want_v >= 0) {
		/* "name 1.12 (date)": compare with VERSION / REVISION */
		const char *p = v;
		long ver, rev = 0;
		while (*p && !isdigit((unsigned char)*p)) p++;
		ver = strtol(p, (char **)&p, 10);
		if (*p == '.') rev = strtol(p + 1, 0, 10);
		if (ver < want_v || (ver == want_v && want_r >= 0 && rev < want_r)) return A_WARN;
	}
	return 0;
}

static int c_cpu(rargs *r, const char *al)
{
	int i, any = 0;
	(void)al;
	for (i = 0; i < r->n; i++) if (r->set[i]) any = 1;
#ifdef __MINT__
	{
		long cpu = 0, fpu = 0;
		const char *f = "";
		a_cookie("_CPU", &cpu);
		if (a_cookie("_FPU", &fpu)) {
			switch ((fpu >> 16) & 0xffff) {
			case 0: break;
			case 1: f = " SFP004"; break;
			case 2: case 3: case 4: case 5: f = " 68881"; break;
			case 6: case 7: f = " 68882"; break;
			case 8: case 9: f = " 68040 FPU"; break;
			default: f = " FPU"; break;
			}
		}
		printf("System: 680%02ld%s\n", cpu, f);
	}
#else
	printf("System: host build\n");
#endif
	if (any) { fprintf(stderr, "CPU: MiNT manages the caches; they can't be changed from here\n"); return A_WARN; }
	return 0;
}

/* ---------------------------------------------------------------- */
/* disks: FORMAT / INSTALL / DISKCHANGE / RELABEL                    */
/* ---------------------------------------------------------------- */
static int a_drive_of(const char *arg)
{
	char *h = a_path(arg);
	int d = -1;
	if (h && isalpha((unsigned char)h[0]) && h[1] == ':') d = toupper((unsigned char)h[0]);
	free(h);
	return d;
}

static __attribute__((unused)) int a_confirm(const char *msg)
{
	char ans[16];
	printf("%s", msg);
	fflush(stdout);
	if (a_read_answer(ans, sizeof ans) < 0 || got_int) { got_int = 0; return 0; }
	return 1;
}

static int c_format(rargs *r, const char *al)
{
	int d = a_drive_of(ra_str(r, "DRIVE"));
	(void)al;
	if (d != 'A' && d != 'B') { fprintf(stderr, "FORMAT: only floppy drives DF0: (A:) and DF1: (B:) can be formatted\n"); return A_ERROR; }
#ifdef __MINT__
	{
		const char *name = ra_str(r, "NAME");
		int dev = d - 'A', hd = ra_sw(r, "HD"), spt = hd ? 18 : 9, sides = 2, tracks = 80, t, s, rc = 0;
		char msg[120];
		unsigned char *buf;
		int bps, res, nfats, ndirs, spf, rootsecs, ls, last;
		unsigned char media;
		snprintf(msg, sizeof msg, "Insert disk to be initialized in drive %c: (DF%d:) and press RETURN, or ^C to stop ", d, dev);
		if (!a_confirm(msg)) { printf("\n"); return A_WARN; }
		buf = (unsigned char *)Mxalloc(spt * 1024L + 1024, 0);
		if ((long)buf <= 0) { a_fault("FORMAT", 103); return A_FAIL; }
		Dlock(1, dev);
		if (!ra_sw(r, "QUICK")) {
			for (t = 0; t < tracks && !rc; t++) {
				printf("\rFormatting cylinder %d, %d to go ", t, tracks - t - 1);
				fflush(stdout);
				for (s = 0; s < sides; s++) {
					long e = Flopfmt(buf, 0L, dev, spt, t, s, 1, 0x87654321L, 0xE5E5);
					if (e < 0) { printf("\nFORMAT: error %ld on cylinder %d side %d\n", e, t, s); rc = A_FAIL; break; }
				}
				if (got_int) { got_int = 0; printf("\n***Break\n"); rc = A_WARN; }
			}
			printf("\n");
		}
		if (!rc) {
			printf("Initializing disk...\n");
			memset(buf, 0, 512);
			Protobt(buf, (long)time(0) & 0xffffffL, hd ? 4 : 3, 0);
			bps = buf[11] | (buf[12] << 8);
			res = buf[14] | (buf[15] << 8);
			nfats = buf[16];
			ndirs = buf[17] | (buf[18] << 8);
			media = buf[21];
			spf = buf[22] | (buf[23] << 8);
			if (bps != 512 || !nfats || !spf) { fprintf(stderr, "FORMAT: unexpected boot sector layout\n"); rc = A_FAIL; }
			if (!rc && Flopwr(buf, 0L, dev, 1, 0, 0, 1) < 0) { fprintf(stderr, "FORMAT: can't write the boot sector\n"); rc = A_FAIL; }
			rootsecs = (ndirs * 32 + 511) / 512;
			last = res + nfats * spf + rootsecs;
			for (ls = res; ls < last && !rc; ls++) {
				memset(buf, 0, 512);
				if ((ls - res) % spf == 0 && ls < res + nfats * spf) { buf[0] = media; buf[1] = 0xff; buf[2] = 0xff; }
				if (ls == res + nfats * spf && name && *name) {    /* volume label in the root directory */
					int k;
					memset(buf, ' ', 11);
					for (k = 0; k < 11 && name[k]; k++) buf[k] = toupper((unsigned char)name[k]);
					buf[11] = 0x08;
				}
				if (Flopwr(buf, 0L, dev, ls % spt + 1, ls / (spt * sides), (ls / spt) % sides, 1) < 0) {
					fprintf(stderr, "FORMAT: write error on sector %d\n", ls);
					rc = A_FAIL;
				}
			}
		}
		Dlock(0, dev);
		Mfree(buf);
		return rc;
	}
#else
	(void)r;
	fprintf(stderr, "FORMAT: only on the Atari\n");
	return A_ERROR;
#endif
}

static int c_install(rargs *r, const char *al)
{
	int d = a_drive_of(ra_str(r, "DRIVE"));
	(void)al;
	if (d < 0) { a_fault("INSTALL", 218); return A_ERROR; }
	if ((d != 'A' && d != 'B') && !ra_sw(r, "CHECK")) {
		fprintf(stderr, "INSTALL: only floppy boot sectors are changed; CHECK works on any drive\n");
		return A_ERROR;
	}
#ifdef __MINT__
	{
		unsigned short *w = (unsigned short *)Mxalloc(1024, 0);
		unsigned short sum = 0;
		int i, dev = d - 'A';
		long e;
		if ((long)w <= 0) { a_fault("INSTALL", 103); return A_FAIL; }
		e = (d == 'A' || d == 'B') ? Floprd(w, 0L, dev, 1, 0, 0, 1) : Rwabs(0, w, 1, 0, dev);
		if (e < 0) { fprintf(stderr, "INSTALL: can't read the boot sector of %c: (error %ld)\n", d, e); Mfree(w); return A_FAIL; }
		for (i = 0; i < 256; i++) sum += w[i];
		if (ra_sw(r, "CHECK")) {
			Mfree(w);
			if (sum == 0x1234) { printf("Executable boot sector (boot code or a boot sector virus)\n"); return A_WARN; }
			printf("No boot code - a normal disk\n");
			return 0;
		}
		if (sum != 0x1234) { printf("No boot code on %c: - nothing to change\n", d); Mfree(w); return 0; }
		w[255]++;                                  /* checksum no longer 0x1234: not executable */
		e = Flopwr(w, 0L, dev, 1, 0, 0, 1);
		Mfree(w);
		if (e < 0) { fprintf(stderr, "INSTALL: can't write the boot sector (write protected?)\n"); return A_FAIL; }
		printf("Boot code on %c: switched off\n", d);
		return 0;
	}
#else
	(void)r;
	fprintf(stderr, "INSTALL: only on the Atari\n");
	return A_ERROR;
#endif
}

static int c_diskchange(rargs *r, const char *al)
{
	int d = a_drive_of(ra_str(r, "DEVICE"));
	(void)al;
	if (d < 0) { a_fault("DISKCHANGE", 218); return A_ERROR; }
#ifdef __MINT__
	if (Dlock(1, d - 'A') < 0) { fprintf(stderr, "DISKCHANGE: this MiNT can't force a disk change\n"); return A_WARN; }
	Dlock(0, d - 'A');
#endif
	return 0;
}

static int c_relabel(rargs *r, const char *al)
{
	int d = a_drive_of(ra_str(r, "DRIVE"));
	const char *nm = ra_str(r, "NAME");
	(void)al;
	if (d < 0) { a_fault("RELABEL", 218); return A_ERROR; }
#ifdef __MINT__
	{
		char root[8], old[64], path[80];
		long e;
		sprintf(root, "%c:\\", d);
		e = Dwritelabel(root, nm);
		if (e == 0) return 0;
		/* older kernels: a file with the volume label attribute */
		if (a_drive_label(d, old, sizeof old)) {
			snprintf(path, sizeof path, "%c:\\%s", d, old);
			Fdelete(path);
		}
		snprintf(path, sizeof path, "%c:\\%.11s", d, nm);
		e = Fcreate(path, 0x08);
		if (e < 0) { fprintf(stderr, "RELABEL: can't set the label (error %ld)\n", e); return A_ERROR; }
		Fclose((short)e);
	}
#else
	(void)nm;
	fprintf(stderr, "RELABEL: only on the Atari\n");
	return A_ERROR;
#endif
	return 0;
}

static int c_setclock(rargs *r, const char *al)
{
	(void)al;
#ifdef __MINT__
	if (ra_sw(r, "LOAD")) {
		unsigned long t = Gettime();
		Tsetdate((unsigned short)(t >> 16));
		Tsettime((unsigned short)(t & 0xffff));
		return 0;
	}
	if (ra_sw(r, "SAVE") || ra_sw(r, "RESET")) {
		Settime(((unsigned long)Tgetdate() << 16) | (unsigned short)Tgettime());
		return 0;
	}
	fprintf(stderr, "SETCLOCK: LOAD, SAVE or RESET?\n");
	return A_ERROR;
#else
	(void)r;
	fprintf(stderr, "SETCLOCK: only on the Atari\n");
	return A_ERROR;
#endif
}

#ifdef __MINT__
static int a_cold;
static long a_reset_super(void)
{
	void (*reset)(void) = *(void (* volatile *)(void))0x4L;
	if (a_cold) {
		*(volatile long *)0x420L = 0;          /* memvalid */
		*(volatile long *)0x43aL = 0;          /* memval2 */
		*(volatile long *)0x51aL = 0;          /* memval3 */
	}
	reset();
	return 0;
}
#endif

static int c_reboot(rargs *r, const char *al)
{
	(void)al;
	if (!ra_sw(r, "FORCE")) {
		char ans[8];
		printf("Reboot the computer now? Unsaved work in every program is lost. (y/n) ");
		fflush(stdout);
		a_read_answer(ans, sizeof ans);
		if (ans[0] != 'y' && ans[0] != 'Y') return A_WARN;
	}
#ifdef __MINT__
	sync();
	a_cold = ra_sw(r, "COLD");
	Supexec(a_reset_super);
#else
	printf("(host build: not rebooting)\n");
#endif
	return 0;
}

/* ---------------------------------------------------------------- */
/* GEM: REQUESTCHOICE / REQUESTFILE / REQUESTSTRING / CLIP / WBRUN    */
/* ---------------------------------------------------------------- */
static __attribute__((unused)) void a_alert_text(str *o, const char *s, int maxw, int maxl)
{
	int lines = 0, col = 0;
	const char *p = s;
	while (*p && lines < maxl) {
		const char *w = p;
		int l;
		while (*p && *p != ' ' && *p != '\n') p++;
		l = p - w;
		if (col && col + 1 + l > maxw) { sadd(o, '|'); lines++; col = 0; if (lines >= maxl) break; }
		if (col) { sadd(o, ' '); col++; }
		while (w < p && col < maxw) {
			char c = *w++;
			sadd(o, c == '[' ? '(' : c == ']' ? ')' : c == '|' ? '!' : c);
			col++;
		}
		if (*p == '\n') { sadd(o, '|'); lines++; col = 0; }
		if (*p) p++;
	}
}

static int a_gem_open(void)
{
#ifdef __MINT__
	return appl_init() >= 0;
#else
	return 0;
#endif
}

static int c_requestchoice(rargs *r, const char *al)
{
	strlist *g = ra_multi(r, "GADGETS"), gad;
	int i, choice = 0;
	(void)al;
	linit(&gad);
	for (i = 0; g && i < g->n; i++) {
		const char *p = g->v[i];
		while (*p) {
			const char *e = strchr(p, '|');
			int l = e ? (int)(e - p) : (int)strlen(p);
			char *x = xmalloc(l + 1);
			memcpy(x, p, l); x[l] = 0;
			ladd(&gad, x);
			p = e ? e + 1 : p + l;
		}
	}
	if (!gad.n) ladd(&gad, xstrdup("OK"));
	if (gad.n > 3) { fprintf(stderr, "REQUESTCHOICE: GEM alerts have at most 3 buttons\n"); lfree(&gad); return A_ERROR; }
	if (a_gem_open()) {
#ifdef __MINT__
		str a;
		sinit(&a);
		sadds(&a, "[2][");
		a_alert_text(&a, ra_str(r, "BODY"), 30, 5);
		sadds(&a, "][");
		for (i = 0; i < gad.n; i++) { if (i) sadd(&a, '|'); { char b[12]; snprintf(b, sizeof b, "%.10s", gad.v[i]); sadds(&a, b); } }
		sadd(&a, ']');
		choice = form_alert(gad.n == 1 ? 1 : 0, a.s);
		appl_exit();
		free(a.s);
#endif
	} else {
		char ans[16];
		printf("%s\n%s\n", ra_str(r, "TITLE"), ra_str(r, "BODY"));
		for (i = 0; i < gad.n; i++) printf("  %d) %s\n", i + 1, gad.v[i]);
		printf("Choice? ");
		fflush(stdout);
		a_read_answer(ans, sizeof ans);
		choice = atoi(ans);
		if (choice < 1 || choice > gad.n) choice = gad.n;
	}
	/* MeagREDOS numbering: the rightmost gadget is 0, the others 1, 2, ... */
	printf("%d\n", choice == gad.n ? 0 : choice);
	lfree(&gad);
	return 0;
}

static int c_requestfile(rargs *r, const char *al)
{
	const char *drawer = ra_str(r, "DRAWER"), *file = ra_str(r, "FILE"), *pat = ra_str(r, "PATTERN");
	const char *title = ra_str(r, "TITLE");
	char result[600];
	int ok = 0;
	(void)al;
	result[0] = 0;
	if (a_gem_open()) {
#ifdef __MINT__
		char path[300], name[64], host[400];
		short btn = 0;
		char *h = a_path(drawer ? drawer : "");
		int i;
		if (h && (h[0] == '.' && !h[1])) { free(h); h = 0; }
		if (!h || _unx2dos(h, host, sizeof host) < 0) {
			host[0] = 'A' + Dgetdrv(); host[1] = ':';
			Dgetpath(host + 2, 0);
		}
		free(h);
		{
			char tpat[32] = "*.*";
			if (pat) {
				int k = 0;
				const char *p;
				for (p = pat; *p && k < 30; p++) {
					if (*p == '#' && p[1] == '?') { tpat[k++] = '*'; p++; }
					else if (*p != '(' && *p != ')' && *p != '~' && *p != '#') tpat[k++] = *p;
				}
				tpat[k] = 0;
			}
			snprintf(path, sizeof path, "%s%s%s", host, host[strlen(host) - 1] == '\\' ? "" : "\\", tpat);
		}
		snprintf(name, sizeof name, "%.12s", file ? file : "");
		for (i = 0; name[i]; i++) name[i] = toupper((unsigned char)name[i]);
		wind_update(BEG_UPDATE);
		if (fsel_exinput(path, name, &btn, (char *)(title ? title : "Select a file")) && btn == 1) {
			char *bs = strrchr(path, '\\'), full[600];
			if (bs) bs[1] = 0;
			snprintf(full, sizeof full, "%s%s", path, ra_sw(r, "DRAWERSONLY") ? "" : name);
			a_display(full, result, sizeof result);
			ok = 1;
		}
		wind_update(END_UPDATE);
		appl_exit();
#endif
	} else {
		printf("%s: ", title ? title : "File");
		fflush(stdout);
		ok = a_read_answer(result, sizeof result) > 0;
	}
	(void)file; (void)pat; (void)drawer;
	if (!ok) return A_WARN;
	printf("\"%s\"\n", result);
	return 0;
}

#ifdef __MINT__
enum { RS_BOX, RS_TITLE, RS_BODY, RS_EDIT, RS_OK, RS_CANCEL, RS_N };
static OBJECT rs_tree[RS_N];
static TEDINFO rs_ted;
static char rs_text[61], rs_tmpl[61], rs_valid[61];

static void rs_obj(int i, int type, int flags, long spec, int x, int y, int w, int h)
{
	rs_tree[i].ob_next = i == RS_N - 1 ? RS_BOX : i + 1;
	rs_tree[i].ob_head = rs_tree[i].ob_tail = -1;
	rs_tree[i].ob_type = type;
	rs_tree[i].ob_flags = flags;
	rs_tree[i].ob_state = 0;
	rs_tree[i].ob_spec.index = spec;
	rs_tree[i].ob_x = x; rs_tree[i].ob_y = y; rs_tree[i].ob_width = w; rs_tree[i].ob_height = h;
}
#endif

static int c_requeststring(rargs *r, const char *al)
{
	const char *body = ra_str(r, "BODY"), *title = ra_str(r, "TITLE"), *init = ra_str(r, "TEXT");
	char result[64];
	int ok = 0;
	(void)al;
	result[0] = 0;
	if (a_gem_open()) {
#ifdef __MINT__
		short x, y, w, h, btn;
		int i;
		static char tbuf[50], bbuf[50];
		snprintf(tbuf, sizeof tbuf, "%.44s", title ? title : "Enter text");
		snprintf(bbuf, sizeof bbuf, "%.44s", body);
		snprintf(rs_text, sizeof rs_text, "%.40s", init ? init : "");
		memset(rs_tmpl, '_', 40); rs_tmpl[40] = 0;
		memset(rs_valid, 'X', 40); rs_valid[40] = 0;
		memset(&rs_ted, 0, sizeof rs_ted);
		rs_ted.te_ptext = rs_text; rs_ted.te_ptmplt = rs_tmpl; rs_ted.te_pvalid = rs_valid;
		rs_ted.te_font = 3; rs_ted.te_color = 0x1180; rs_ted.te_txtlen = 41; rs_ted.te_tmplen = 41;
		rs_obj(RS_BOX, G_BOX, 0, 0x00021100L, 0, 0, 48, 9);
		rs_tree[RS_BOX].ob_next = -1; rs_tree[RS_BOX].ob_head = RS_TITLE; rs_tree[RS_BOX].ob_tail = RS_CANCEL;
		rs_tree[RS_BOX].ob_state = OUTLINED;
		rs_obj(RS_TITLE, G_STRING, 0, (long)tbuf, 2, 1, 44, 1);
		rs_obj(RS_BODY, G_STRING, 0, (long)bbuf, 2, 3, 44, 1);
		rs_obj(RS_EDIT, G_FTEXT, EDITABLE, (long)&rs_ted, 4, 5, 40, 1);
		rs_obj(RS_OK, G_BUTTON, SELECTABLE | DEFAULT | EXIT, (long)"OK", 26, 7, 8, 1);
		rs_obj(RS_CANCEL, G_BUTTON, SELECTABLE | EXIT | LASTOB, (long)"Cancel", 36, 7, 10, 1);
		for (i = 0; i < RS_N; i++) rsrc_obfix(rs_tree, i);
		wind_update(BEG_UPDATE);
		wind_update(BEG_MCTRL);
		form_center(rs_tree, &x, &y, &w, &h);
		form_dial(FMD_START, 0, 0, 0, 0, x, y, w, h);
		objc_draw(rs_tree, RS_BOX, 8, x, y, w, h);
		btn = form_do(rs_tree, RS_EDIT) & 0x7fff;
		form_dial(FMD_FINISH, 0, 0, 0, 0, x, y, w, h);
		wind_update(END_MCTRL);
		wind_update(END_UPDATE);
		appl_exit();
		if (btn == RS_OK) { snprintf(result, sizeof result, "%s", rs_text); ok = 1; }
#endif
	} else {
		printf("%s ", body);
		fflush(stdout);
		a_read_answer(result, sizeof result);
		ok = 1;
	}
	(void)title; (void)init;
	if (!ok) return A_WARN;
	printf("%s\n", result);
	return 0;
}

/* the GEM clipboard: SCRAP.TXT in the clipboard folder */
static int a_clip_file(char *out, int max)
{
#ifdef __MINT__
	char dir[260];
	dir[0] = 0;
	if (appl_init() >= 0) {
		scrp_read(dir);
		if (!dir[0]) {
			strcpy(dir, "C:\\CLIPBRD");
			Dcreate(dir);
			scrp_write(dir);
		}
		appl_exit();
	}
	if (!dir[0]) strcpy(dir, "C:\\CLIPBRD");
	snprintf(out, max, "%s%sSCRAP.TXT", dir, dir[strlen(dir) - 1] == '\\' ? "" : "\\");
#else
	snprintf(out, max, "%s/SCRAP.TXT", a_tmpdir());
#endif
	return 0;
}

static int c_clip(rargs *r, const char *al)
{
	char fn[300];
	long unit = ra_num(r, "UNIT", 0);
	(void)al;
	if (unit != 0) { fprintf(stderr, "CLIP: GEM has one clipboard (unit 0)\n"); return A_ERROR; }
	a_clip_file(fn, sizeof fn);
	if (ra_sw(r, "COUNT")) { printf("%d\n", a_exists(fn) ? 1 : 0); return 0; }
	if (ra_sw(r, "PUT") || ra_str(r, "TEXT")) {
		FILE *f = fopen(fn, "w");
		const char *t = ra_str(r, "TEXT");
		if (!f) { a_fault_errno("CLIP"); return A_ERROR; }
		if (t) fputs(t, f);
		else {
			char buf[512];
			size_t n;
			while ((n = fread(buf, 1, sizeof buf, stdin)) > 0) fwrite(buf, 1, n, f);
		}
		fclose(f);
		return 0;
	}
	{
		FILE *f = fopen(fn, "r");
		int c;
		if (!f) return A_WARN;
		while ((c = getc(f)) != EOF) putchar(c);
		fclose(f);
	}
	return 0;
}

static int c_wbrun(rargs *r, const char *al)
{
	strlist *m = ra_multi(r, "ARGS");
	char *h = a_path_or_fault(ra_str(r, "PROG"), "WBRUN"), *p, **argv;
	int i, rc;
	(void)al;
	if (!h) return A_ERROR;
	p = find_program(h);
	free(h);
	if (!p) { fprintf(stderr, "WBRUN: can't find %s\n", ra_str(r, "PROG")); return A_ERROR; }
	argv = xmalloc((m->n + 2) * sizeof(char *));
	argv[0] = p;
	for (i = 0; i < m->n; i++) argv[i + 1] = m->v[i];
	argv[m->n + 1] = 0;
	rc = gem_launch(p, argv) < 0 ? A_ERROR : 0;
	if (rc) fprintf(stderr, "WBRUN: the AES could not start %s\n", ra_str(r, "PROG"));
	free(argv);
	free(p);
	return rc;
}

static int c_iconx(rargs *r, const char *al)
{
	(void)al;
	return a_execute_file(ra_str(r, "FILE"), "");
}

/* commands that have nothing to do on MiNT: they succeed quietly so
 * MeagRE start-up scripts run, or say why they can't */
static int c_noop(rargs *r, const char *al) { (void)r; (void)al; return 0; }

static int c_loadwb(rargs *r, const char *al) { (void)r; (void)al; return 0; }

static int c_notavail(const char *what, const char *why)
{
	fprintf(stderr, "%s: %s\n", what, why);
	return A_WARN;
}
static int c_lock(rargs *r, const char *al) { (void)r; (void)al; return c_notavail("LOCK", "MiNT has no software write-protection for drives"); }
static int c_mount(rargs *r, const char *al)
{
	(void)al;
	if (!ra_multi(r, "DEVICE")->n) { a_assign_list(0, 0, 1); return 0; }
	return c_notavail("MOUNT", "MiNT mounts its drives itself (see ASSIGN for names)");
}
static int c_dismount(rargs *r, const char *al) { (void)r; (void)al; return c_notavail("DISMOUNT", "MiNT drives can't be dismounted from here"); }
static int c_setfont(rargs *r, const char *al) { (void)r; (void)al; return c_notavail("SETFONT", "choose the font in MSTerm's View menu"); }
static int c_setkeyboard(rargs *r, const char *al) { (void)r; (void)al; return c_notavail("SETKEYBOARD", "the keyboard layout comes from TOS or the desktop"); }
static int c_addbuffers(rargs *r, const char *al)
{
	(void)al;
	printf("%s has 0 buffers (TOS and MiNT manage their own caches)\n", ra_str(r, "DRIVE"));
	return 0;
}

/* ---------------------------------------------------------------- */
/* the command table                                                 */
/* ---------------------------------------------------------------- */
static const acmd a_cmds[] = {
	{ "AddBuffers",   "DRIVE/A,BUFFERS/N", c_addbuffers, 0, "show disk buffers" },
	{ "AddDataTypes", "FILES/M,QUIET/S,REFRESH/S,LIST/S", c_noop, 0, "(nothing to do on MiNT)" },
	{ "Alias",        "NAME,STRING/F", c_alias, 1, "set or list aliases" },
	{ "Ask",          "PROMPT/A", c_ask, 1, "ask yes/no (yes: return code 5)" },
	{ "Assign",       "NAME,TARGET/M,LIST/S,EXISTS/S,DISMOUNT/S,DEFER/S,PATH/S,ADD/S,REMOVE/S,VOLS/S,DIRS/S,DEVICES/S", c_assign, 0, "logical device names" },
	{ "Avail",        "CHIP/S,FAST/S,TOTAL/S,FLUSH/S", c_avail, 0, "free memory" },
	{ "BG",           "JOB", c_bg, 1, "continue a stopped job in the background" },
	{ "BindDrivers",  "", c_noop, 0, "(nothing to do on MiNT)" },
	{ "Break",        "PROCESS/A/N,ALL/S,C/S,D/S,E/S,F/S", c_break, 0, "send a break (^C) to a process" },
	{ "CD",           "DIR", c_cd, 1, "show or change the current directory" },
	{ "ChangeTaskPri","PRI=PRIORITY/A/N,PROCESS/K/N", c_changetaskpri, 0, "change a process's priority" },
	{ "Clip",         "U=UNIT/N/K,W=WAIT/S,G=GET/S,P=PUT=S=SET/S,C=COUNT/S,TEXT", c_clip, 0, "the GEM clipboard" },
	{ "ConClip",      "", c_noop, 0, "(nothing to do on MiNT)" },
	{ "Copy",         "FROM/M,TO/A,ALL/S,QUIET/S,BUF=BUFFER/K/N,CLONE/S,DATES/S,NOPRO/S,COM/S,NOREQ/S", c_copy, 0, "copy files and directories" },
	{ "CountLines",   "NAME/A/M", c_countlines, 0, "count the lines of files" },
	{ "CPU",          "CACHE/S,BURST/S,NOCACHE/S,NOBURST/S,DATACACHE/S,NODATACACHE/S,INSTCACHE/S,NOINSTCACHE/S,COPYBACK/S,NOCOPYBACK/S,FASTROM/S,NOFASTROM/S,TRAP/S,NOTRAP/S", c_cpu, 0, "processor information" },
	{ "Cut",          "STRING/A,C=CHAR/K,W=WORD/K,S=SEPARATOR/K", c_cut, 0, "cut characters or words from a string" },
	{ "Date",         "DAY,DATE,TIME,TO=VER/K", c_date, 0, "show or set the date and time" },
	{ "Delete",       "FILE/M/A,ALL/S,QUIET/S,FORCE/S", c_delete, 0, "delete files and directories" },
	{ "Dir",          "DIR,OPT/K,ALL/S,DIRS/S,FILES/S,INTER/S", c_dir, 0, "list a directory" },
	{ "DiskChange",   "DEVICE/A", c_diskchange, 0, "tell the system a disk was changed" },
	{ "Dismount",     "DEVICE/A", c_dismount, 0, "(not available on MiNT)" },
	{ "Echo",         "/M,NOLINE/S,FIRST/K/N,LEN/K/N,TO/K", c_echo, 1, "print text" },
	{ "Ed",           "FROM/A,SIZE/N,WITH/K,WINDOW/K,TABS/N,WIDTH=COLS/N,HEIGHT=ROWS/N", c_ed, 0, "edit a file ($EDITOR or vi)" },
	{ "Edit",         "FROM/A,TO,WITH/K,VER/K,OPT/K,WIDTH/N,PREVIOUS/N", c_ed, 0, "edit a file ($EDITOR or vi)" },
	{ "Else",         "", c_else, 1, "IF ... ELSE ... ENDIF" },
	{ "EndCLI",       "", c_endcli, 1, "close this shell" },
	{ "EndIf",        "", c_endif, 1, "end an IF block" },
	{ "EndShell",     "", c_endcli, 1, "close this shell" },
	{ "EndSkip",      "", c_lab, 1, "end of a SKIP" },
	{ "Eval",         "VALUE1/A,OP,VALUE2/M,TO/K,LFORMAT/K", c_eval, 0, "integer arithmetic" },
	{ "Execute",      "FILE/A,ARGS/F", c_execute, 1, "run a script" },
	{ "FailAt",       "RCLIM/N", c_failat, 1, "return code that stops a script" },
	{ "Fault",        "/N/M", c_fault, 1, "explain error numbers" },
	{ "FG",           "JOB", c_fg, 1, "bring a job to the foreground" },
	{ "FileNote",     "FILE/A,COMMENT,ALL/S,QUIET/S", c_filenote, 0, "attach a comment to a file" },
	{ "FileSize",     "FILE/A/M", c_filesize, 0, "size of files in bytes" },
	{ "FixFonts",     "", c_noop, 0, "(nothing to do on MiNT)" },
	{ "Format",       "DRIVE=DEVICE/K/A,NAME/K/A,OFS/S,FFS/S,INTL=INTERNATIONAL/S,NOICONS/S,QUICK/S,HD/S", c_format, 0, "format a floppy disk" },
	{ "Get",          "NAME/A", c_get, 1, "show a local variable" },
	{ "GetEnv",       "NAME/A", c_getenv, 1, "show a global variable" },
	{ "GUnZip",       "FILES/M/A,TO/K,KEEP/S,FORCE/S,TEST/S,LIST/S,QUIET/S,VERBOSE/S", c_gunzip, 0, "unpack .gz files (UNIX:gzip)" },
	{ "GZip",         "FILES/M/A,TO/K,DECOMPRESS=D/S,KEEP/S,FORCE/S,TEST/S,LIST/S,QUIET/S,VERBOSE/S,BEST/S,FAST/S,LEVEL/K/N", c_gzip, 0, "pack files as .gz (UNIX:gzip)" },
	{ "Help",         "", c_help, 1, "list the commands" },
	{ "History",      "NUM/N,CLEAR/S", c_history, 1, "show the command history" },
	{ "IconX",        "FILE/A", c_iconx, 0, "run a script" },
	{ "If",           "NOT/S,WARN/S,ERROR/S,FAIL/S,,EQ/K,GT/K,GE/K,VAL/S,EXISTS/K", c_if, 1, "conditional" },
	{ "Info",         "DEVICE", c_info, 0, "disk information" },
	{ "Install",      "DRIVE/A,NOBOOT/S,CHECK/S,FFS/S", c_install, 0, "check or switch off floppy boot code" },
	{ "IPrefs",       "", c_noop, 0, "(nothing to do on MiNT)" },
	{ "Jobs",         "OPT/F", c_jobs, 1, "list background jobs" },
	{ "Join",         "FILE/M/A,AS=TO/K/A", c_join, 0, "join files into one" },
	{ "Lab",          "LABEL", c_lab, 1, "label for SKIP" },
	{ "List",         "DIR/M,P=PAT/K,KEYS/S,DATES/S,NODATES/S,TO/K,SUB/K,SINCE/K,UPTO/K,QUICK/S,BLOCK/S,NOHEAD/S,FILES/S,DIRS/S,LFORMAT/K,ALL/S", c_list, 0, "list files with details" },
	{ "LoadWB",       "DEBUG/S,DELAY/S,CLEANUP/S,NEWPATH/S", c_loadwb, 0, "(the GEM desktop is always there)" },
	{ "Lock",         "DRIVE/A,ON/S,OFF/S,PASSKEY", c_lock, 0, "(not available on MiNT)" },
	{ "MakeDir",      "NAME/M/A,ALL/S", c_makedir, 0, "make directories" },
	{ "MakeLink",     "FROM/A,TO/A,HARD/S,SOFT/S,FORCE/S", c_makelink, 0, "make a link" },
	{ "MD5Sum",       "FILE/M/A", c_md5sum, 0, "MD5 checksums" },
	{ "Mount",        "DEVICE/M,FROM/K", c_mount, 0, "list devices" },
	{ "Move",         "FROM/M/A,TO/A,QUIET/S", c_move, 0, "move files (also across drives)" },
	{ "NewCLI",       "WINDOW,FROM,TAB/S", c_newshell, 1, "open a new shell in a new window" },
	{ "NewShell",     "WINDOW,FROM,TAB/S", c_newshell, 1, "open a new shell in a new window" },
	{ "Path",         "PATH/M,ADD/S,SHOW/S,RESET/S,REMOVE/S,QUIET/S,HEAD/S", c_path, 1, "the command search path" },
	{ "PathPart",     "DIR/S,FILE/S,ADD/S,PATH/A/M", c_pathpart, 0, "split or join paths" },
	{ "PopCD",        "", c_popcd, 1, "back to the directory saved by PUSHCD" },
	{ "Prompt",       "PROMPT", c_prompt, 1, "set the prompt (%N %S %R)" },
	{ "Protect",      "FILE/A,FLAGS,ADD/S,SUB/S,ALL/S,QUIET/S", c_protect, 0, "set protection bits" },
	{ "PushCD",       "DIR", c_pushcd, 1, "save the directory and change to DIR" },
	{ "Quit",         "RC/N", c_quit, 1, "leave a script" },
	{ "Reboot",       "COLD/S,FORCE/S", c_reboot, 0, "restart the computer" },
	{ "Relabel",      "DRIVE/A,NAME/A", c_relabel, 0, "rename a disk" },
	{ "Rename",       "FROM/A/M,TO=AS/A,QUIET/S", c_rename, 0, "rename files" },
	{ "RequestChoice","TITLE/A,BODY/A,GADGETS/M,PUBSCREEN/K", c_requestchoice, 0, "ask with a GEM alert" },
	{ "RequestFile",  "DRAWER,FILE/K,PATTERN/K,TITLE/K,POSITIVE/K,NEGATIVE/K,ACCEPTPATTERN/K,REJECTPATTERN/K,SAVEMODE/S,MULTISELECT/S,DRAWERSONLY/S,NOICONS/S,PUBSCREEN/K,INITIALVOLUME/K", c_requestfile, 0, "GEM file selector" },
	{ "RequestString","BODY/A,TITLE/K,TEXT=STRING/K,PUBSCREEN/K", c_requeststring, 0, "ask for a line of text" },
	{ "Resident",     "NAME,FILE,REMOVE/S,ADD/S,REPLACE/S,PURE=FORCE/S,SYSTEM/S", c_resident, 1, "list or add resident commands" },
	{ "Run",          "COMMAND/F", c_run, 1, "run a command in the background" },
	{ "Search",       "FROM/M,SEARCH/A,ALL/S,NONUM/S,QUIET/S,QUICK/S,FILE/S,PATTERN/S", c_search, 0, "search files for text" },
	{ "RX",           "NAME/A,ARGS/F", c_rx, 0, "run a STREX (ARexx) script" },
	{ "SelfTest",     "ALL/S,PERF/S", c_selftest, 0, "check that ASH works (UNIX:selftest)" },
	{ "Set",          "NAME,STRING/F", c_set, 1, "set or list local variables" },
	{ "SetClock",     "LOAD/S,SAVE/S,RESET/S", c_setclock, 0, "hardware clock" },
	{ "SetDate",      "FILE/A,DATE,TIME,ALL/S", c_setdate, 0, "set a file's date" },
	{ "SetEnv",       "NAME,SAVE/S,STRING/F", c_setenv, 1, "set or list global variables" },
	{ "SetFont",      "NAME,SIZE/N,SCALE/S,PROP/S,ITALIC/S,BOLD/S,UNDERLINE/S", c_setfont, 0, "(use MSTerm's View menu)" },
	{ "SetKeyboard",  "KEYMAP/A", c_setkeyboard, 0, "(not available on MiNT)" },
	{ "SetPatch",     "QUIET/S,NOCACHE/S,REVERSE/S,SKIPROMUPDATES/M", c_noop, 0, "(nothing to do on MiNT)" },
	{ "Skip",         "LABEL,BACK/S", c_skip, 1, "jump to a LAB in a script" },
	{ "Sort",         "FROM/A,TO/A,COLSTART/K/N,CASE/S,NUMERIC/S", c_sort, 0, "sort the lines of a file" },
	{ "Stack",        "SIZE/N", c_stack, 1, "show or set the stack size" },
	{ "Status",       "PROCESS/N,FULL/S,TCB/S,CLI=ALL/S,COM=COMMAND/K", c_status, 0, "list processes" },
	{ "SwapCD",       "", c_swapcd, 1, "swap with the PUSHCD directory" },
	{ "Tar",          "ARCHIVE/A,FILES/M,CREATE/S,LIST/S,EXTRACT/S,TO/K,GZIP=Z/S,VERBOSE/S,QUIET/S,KEEP/S,EXCLUDE/K", c_tar, 0, "tar archives (UNIX:tar)" },
	{ "Tee",          "FILE/M,APPEND/S", c_tee, 0, "copy input to output and files" },
	{ "Tutorial",     "STEP/N", c_tutorial, 0, "a step-by-step tour of ASH, safe to try" },
	{ "Type",         "FROM/A/M,TO/K,OPT/K,HEX/S,NUMBER/S", c_type, 0, "show the contents of files" },
	{ "UnAlias",      "NAME", c_unalias, 1, "remove an alias" },
	{ "UnSet",        "NAME", c_unset, 1, "remove a local variable" },
	{ "UnSetEnv",     "NAME,SAVE/S", c_unsetenv, 1, "remove a global variable" },
	{ "UnZip",        "ARCHIVE/A,FILES/M,TO/K,LIST/S,VERBOSE/S,TEST/S,PRINT/S,OVERWRITE/S,NEVER/S,NOPATHS/S,QUIET/S,EXCLUDE/K", c_unzip, 0, "list, test or unpack a zip archive (UNIX:unzip)" },
	{ "Uptime",       "", c_uptime, 0, "time since the system started" },
	{ "Version",      "NAME,VERSION/N,REVISION/N,FILE/S,INTERNAL/S,RES/S,FULL/S,UNIT/N", c_version, 0, "version information" },
	{ "Wait",         "TIME/N,SEC=SECS/S,MIN=MINS/S,UNTIL/K", c_wait, 0, "wait some seconds or until a time" },
	{ "WBRun",        "PROG/A,ARGS/M", c_wbrun, 0, "start a program through the AES" },
	{ "Which",        "FILE/A,NORES/S,RES/S,ALL/S", c_which, 1, "where a command comes from" },
	{ "Why",          "", c_why, 1, "why the last command failed" },
	{ "Zip",          "ARCHIVE/A,FILES/M/A,ALL/S,QUIET/S,DELETE/S,NOPATHS/S,LEVEL/K/N,EXCLUDE/K", c_zip, 0, "add files to a zip archive (UNIX:zip)" },
	{ 0, 0, 0, 0, 0 }
};

static const acmd *a_find_cmd(const char *name)
{
	int i;
	for (i = 0; a_cmds[i].name; i++) if (a_eq(a_cmds[i].name, name)) return &a_cmds[i];
	return 0;
}

static void a_list_cmds(void)
{
	int i, col = 0;
	for (i = 0; a_cmds[i].name; i++) {
		printf("%-15s", a_cmds[i].name);
		if (++col == 5) { printf("\n"); col = 0; }
	}
	if (col) printf("\n");
}

static void meagre_complete_cmds(const char *base, strlist *out)
{
	int i;
	for (i = 0; a_cmds[i].name; i++)
		if (!strncasecmp(a_cmds[i].name, base, strlen(base))) {
			/* follow the case the user typed */
			char *n = xstrdup(a_cmds[i].name);
			int k, lower = base[0] && islower((unsigned char)base[0]), upper = base[0] && isupper((unsigned char)base[0]) && (!base[1] || isupper((unsigned char)base[1]));
			for (k = 0; n[k]; k++) n[k] = lower ? tolower((unsigned char)n[k]) : upper ? toupper((unsigned char)n[k]) : n[k];
			ladd(out, n);
		}
	for (i = 0; i < a_nalias; i++)
		if (!strncasecmp(a_alias[i].name, base, strlen(base))) ladd(out, xstrdup(a_alias[i].name));
}
