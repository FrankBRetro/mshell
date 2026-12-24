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

#include "sysbase.c"                 /* cookies, AES object flags (shared with SYS:C) */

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
		free(as->target);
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
			if (as) { free(as->target); *as = a_assigns[--a_nassign]; }
		} else {
			if (!as) {
				if (a_nassign >= A_MAXASSIGN) { fprintf(stderr, "ASSIGN: too many assigns\n"); free(val.s); return A_ERROR; }
				as = &a_assigns[a_nassign++];
				snprintf(as->name, sizeof as->name, "%s", name);
				as->target = 0;
			}
			free(as->target);
			as->target = xstrdup(val.s);
		}
		free(val.s);
	}
	if (a_save_assigns() < 0) { fprintf(stderr, "ASSIGN: can't save %sASSIGN.LST\n", a_base); return A_ERROR; }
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
static int c_setfont(rargs *r, const char *al) { (void)r; (void)al; return c_notavail("SETFONT", "choose the font in MShell's View menu"); }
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
#define CMDI(n, t, f, h) { n, t, f, 1, h },
#define CMDB(n, t, f, h) { n, t, f, 0, h },
#define CMDX(n, t, f, h) { n, t, 0, 2, h },
static const acmd a_cmds[] = {
#include "cmdtab.h"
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
