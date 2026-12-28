/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * open - as a double click on the desktop
 *   open [where] program [args...]
 *   open [where] file...            with the program that the desktop has for it
 *   open [where] folder...          a window of the desktop
 *   open -w N | -n | -r low         only the workspace
 *   open -l                         which workspaces there are, and what is in them
 * Where: -w N in workspace N, -n in a new one, -r low|medium|high|number in a new one with
 * that resolution, -s in a window (SpriNTtoMac); -b: we stay in this workspace.
 *
 * close - the opposite
 *   close program... | close folder... | close -w N... | close -a (the desktop's windows)
 *
 * Programs are started by the AES, by themselves: not a job of the shell.  The
 * rest do the desktop and the AES, by their STREX ports; REXXD, which knows the ports,
 * is started if it isn't there yet.  One program, built twice (OPEN.TTP, CLOSE.TTP).
 */
#include "common.h"
#include <gem.h>
#include <osbind.h>
#include <mintbind.h>
#include <support.h>
#include "../term/rexxst.h"

extern char **environ;

/* extended shel_write (AES 4): the program with its folder and environment */
typedef struct {
	char *newcmd;
	long psetlimit;
	long prenice;
	char *defdir;
	char *env;
} shelw_ext;

/* the whole path, as TOS has it: C:\DIR\NAME */
static void whole(const char *name, char *out, int max)
{
	char s[300];
	int n;

	_unx2dos(name, s, sizeof s);
	if (s[0] && s[1] == ':' && s[2] == '\\') { strncpy(out, s, max - 1); out[max - 1] = 0; }
	else {
		out[0] = s[0] && s[1] == ':' ? (char)(s[0] & ~32) : (char)('A' + Dgetdrv());
		out[1] = ':';
		if (s[0] == '\\') strcpy(out + 2, s);
		else {
			if (Dgetpath(out + 2, out[0] - 'A' + 1) < 0) out[2] = 0;
			n = strlen(out);
			if (out[n - 1] != '\\') { out[n++] = '\\'; out[n] = 0; }
			if (n + strlen(s) < (size_t)max) strcpy(out + n, s[1] == ':' ? s + 2 : s);
		}
	}
	/* U:\C\DIR is C:\DIR */
	if ((out[0] | 32) == 'u' && out[2] == '\\' && out[3] && (out[4] == '\\' || !out[4]) && ((out[3] | 32) >= 'a' && (out[3] | 32) <= 'z')) {
		char drive = (char)(out[3] & ~32);
		memmove(out + 2, out + 4, strlen(out + 4) + 1);
		out[0] = drive;
		if (!out[2]) strcpy(out + 2, "\\");
	}
	while ((n = strlen(out)) > 3 && out[n - 1] == '\\') out[n - 1] = 0;
	while (n > 2 && out[n - 1] == '.' && out[n - 2] == '\\') { out[n > 4 ? n - 2 : n - 1] = 0; n = strlen(out); }
}

static int start(const char *prog, char **args, int mode)
{
	char path[300], dir[300], tail[128], *env, *e, **p;
	shelw_ext sw;
	long size = 2;
	int n = 0, l, ok;

	whole(prog, path, sizeof path);
	for (; args && *args && n + (l = strlen(*args)) < 124; args++) {
		if (n) tail[1 + n++] = ' ';
		memcpy(tail + 1 + n, *args, l);
		n += l;
	}
	tail[1 + n] = 0;
	tail[0] = (char)n;
	whole(".", dir, sizeof dir - 1);
	if (dir[strlen(dir) - 1] != '\\') strcat(dir, "\\");
	for (p = environ; *p; p++) size += strlen(*p) + 1;
	env = (char *)malloc(size);
	if (env) {
		for (e = env, p = environ; *p; p++) { strcpy(e, *p); e += strlen(*p) + 1; }
		*e = 0;
	}
	if (appl_init() < 0) return 0;
	sw.newcmd = path;
	sw.psetlimit = sw.prenice = 0;
	sw.defdir = dir;
	sw.env = env;
	ok = shel_write(1 | 0x0400 | (env ? 0x0800 : 0), 1, mode, (char *)&sw, tail);
	if (!ok) ok = shel_write(1, 1, mode, path, tail);      /* an older AES */
	appl_exit();
	return ok;
}

/* a command to a port; -1 if that port isn't there */
static long port_ask(const char *port, const char *cmd, char **res)
{
	char *r = 0;
	long rc = 0, len = 0;
	int ok = rxs_send(port, cmd, strlen(cmd), res != 0, &rc, &r, &len, 0) == RXS_SENT;

	if (res) *res = r;
	return ok ? rc : -1;
}

static int is_there(void)
{
	int id;

	if (appl_init() < 0) return 1;
	id = appl_find("REXXD   ");
	appl_exit();
	return id >= 0;
}

static void rexxd(void)
{
	char s[300];
	const char *p = 0, *d = getenv("STREX");
	int i;

	if (is_there()) return;
	if (d && *d && strcasecmp(d, "off")) {
		snprintf(s, sizeof s, "%s/rexxd", d);
		p = find_exe(s);
	}
	if (!p) p = find_exe("rexxd");
	if (!p) {
		for (i = 0; i < 24 && !p; i++) {
			if (i == 1) i = 2;                      /* not the floppy B */
			if (!(Dsetdrv(Dgetdrv()) >> i & 1) || i == 0) continue;
			sprintf(s, "%c:\\STREX\\REXXD.PRG", 'A' + i);
			p = find_exe(s);
		}
	}
	if (!p || !start(p, 0, 0)) return;
	for (i = 0; i < 40 && !is_there(); i++) usleep(100000L);
}

static int asked;

/* a command to the AES */
static long to_aes(const char *cmd, char **res)
{
	long rc = -1;
	int try;

	if (!asked) { rexxd(); asked = 1; }
	for (try = 0; try < 25 && (rc = port_ask("AES.1", cmd, res)) < 0; try++) usleep(200000L);
	if (rc < 0) { fprintf(stderr, "no answer from the AES (SpriNT's is needed, and STREX's REXXD.PRG)\n"); exit(1); }
	return rc;
}

/* the workspace that is shown, where the user is */
static int shown(void)
{
	char *res = 0;
	int n = to_aes("WORKSPACE", &res) == 0 && res ? atoi(res) : 1;

	free(res);
	return n > 0 ? n : 1;
}

/* a command to the desktop of workspace n */
static long desktop(int n, const char *cmd)
{
	char port[12];
	long rc = -1;
	int try;

	sprintf(port, "DESK.%d", n);
	for (try = 0; try < 100; try++) {               /* a new one takes a while */
		if ((rc = port_ask(port, cmd, 0)) >= 0) return rc;
		usleep(200000L);
	}
	fprintf(stderr, "no answer from the desktop of workspace %d\n", n);
	return -1;
}

static int is_program(const char *p)
{
	static const char *const progs[] = { ".prg", ".app", ".ttp", ".tos", ".gtp", ".acc", 0 };
	const char *dot = p ? strrchr(base_name(p), '.') : 0;
	int k;

	for (k = 0; dot && progs[k]; k++) if (!strcasecmp(dot, progs[k])) return 1;
	return 0;
}

/* open -l */
static int list(void)
{
	char *spaces = 0, *apps = 0, *p, *q, *e, name[40], flag;
	int n, id, w, h, colours, ws, at, any;

	to_aes("WORKSPACES", &spaces);
	to_aes("APPS", &apps);
	for (p = spaces; p && *p; p = e) {
		e = strchr(p, '\n');
		if (e) *e++ = 0; else e = p + strlen(p);
		at = 0;
		if (sscanf(p, "%d %c %d %d %d %n", &n, &flag, &w, &h, &colours, &at) < 5) continue;
		printf("%c %d  %dx%d, %d colours  %s\n", flag == 'A' ? '*' : ' ', n, w, h, colours, at ? p + at : "");
		for (q = apps, any = 0; q && *q; q = strchr(q, '\n') ? strchr(q, '\n') + 1 : 0) {
			char f[4];
			if (sscanf(q, "%d %d %3s %39s", &id, &ws, f, name) != 4 || ws != n) continue;
			printf(any++ ? ", %s" : "       %s", name);
		}
		if (any) putchar('\n');
	}
	free(spaces); free(apps);
	return 0;
}

/* a new workspace; its number */
static int new_one(const char *rez, int small)
{
	char cmd[60], *res = 0;
	int n;

	if (rez || small) snprintf(cmd, sizeof cmd, "WORKSPACE NEW %.20s%s", rez ? rez : "MEDIUM", small ? " SMALL" : "");
	else strcpy(cmd, "WORKSPACE NEW");
	n = to_aes(cmd, &res) == 0 && res ? atoi(res) : 0;
	free(res);
	if (!n) { fprintf(stderr, "open: no new workspace (not enough memory, or not this resolution)\n"); exit(1); }
	return n;
}

static int close_main(int argc, char **argv)
{
	struct stat st;
	char path[300], cmd[340];
	int i, err = 0;
	long rc;

	if (argc < 2) goto usage;
	if (!strcmp(argv[1], "-a") && argc == 2) return desktop(shown(), "CLOSE ALL") != 0;
	if (!strcmp(argv[1], "-w")) {
		if (argc < 3) goto usage;
		for (i = 2; i < argc; i++) {
			if (atoi(argv[i]) < 2) { fprintf(stderr, "close: %s: workspace 1 stays\n", argv[i]); err = 1; continue; }
			sprintf(cmd, "WORKSPACE CLOSE %d", atoi(argv[i]));
			if (to_aes(cmd, 0)) { fprintf(stderr, "close: workspace %s: not there, or it could not be closed\n", argv[i]); err = 1; }
		}
		return err;
	}
	if (argv[1][0] == '-') goto usage;
	for (i = 1; i < argc; i++) {
		if (stat(argv[i], &st) == 0 && S_ISDIR(st.st_mode)) {
			whole(argv[i], path, sizeof path);
			snprintf(cmd, sizeof cmd, "CLOSE \"%s\"", path);
			rc = desktop(shown(), cmd);
			if (rc > 0) fprintf(stderr, "close: %s: no window with it\n", argv[i]);
		} else {
			char *dot;
			snprintf(path, sizeof path, "%.60s", base_name(argv[i]));
			if (is_program(path) && (dot = strrchr(path, '.')) != 0) *dot = 0;
			snprintf(cmd, sizeof cmd, "QUIT %s", path);
			rc = to_aes(cmd, 0);
			if (rc == 5) fprintf(stderr, "close: %s cannot be asked to end (killall ends it)\n", path);
			else if (rc) fprintf(stderr, "close: %s: no such program or folder\n", argv[i]);
		}
		if (rc) err = 1;
	}
	return err;
usage:
	fprintf(stderr, "usage: close program... | close folder... | close -w N... | close -a\n");
	return 2;
}

static int open_main(int argc, char **argv)
{
	struct stat st;
	char path[300], cmd[600];
	const char *p, *rez = 0;
	int i, k, to = 0, make = 0, small = 0, stay = 0, home = 0, err = 0, app;
	long rc;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "--")) { i++; break; }
		if (!strcmp(argv[i], "-l")) return list();
		if (!strcmp(argv[i], "-n")) make = 1;
		else if (!strcmp(argv[i], "-b")) stay = 1;
		else if (!strcmp(argv[i], "-s")) make = small = 1;
		else if (!strcmp(argv[i], "-r") && i + 1 < argc) { make = 1; rez = argv[++i]; }
		else if (!strcmp(argv[i], "-w") && i + 1 < argc && (to = atoi(argv[i + 1])) > 0) i++;
		else goto usage;
	}
	if (i >= argc && !to && !make) goto usage;

	p = i < argc && (stat(argv[i], &st) < 0 || !S_ISDIR(st.st_mode)) ? find_exe(argv[i]) : 0;
	app = is_program(p);
	if (app && !to && !make) {
		if (start(p, argv + i + 1, 0)) return 0;
		fprintf(stderr, "open: %s: the AES could not start it\n", argv[i]);
		return 1;
	}
	for (k = i; k < (app ? 0 : argc); k++)          /* before a workspace is made for nothing */
		if (stat(argv[k], &st) < 0) { fprintf(stderr, "open: %s: %s\n", argv[k], strerror(errno)); return 1; }
	home = shown();
	if (make) to = new_one(rez, small);
	else if (!to) to = home;
	else if (!stay && to != home) {
		sprintf(cmd, "WORKSPACE %d", to);
		if (to_aes(cmd, 0)) { fprintf(stderr, "open: there is no workspace %d\n", to); return 1; }
	}
	if (app) {
		int n;
		whole(p, path, sizeof path);
		n = snprintf(cmd, sizeof cmd, "RUN \"%s\"", path);
		for (i++; i < argc && n + strlen(argv[i]) + 2 < sizeof cmd; i++) n += sprintf(cmd + n, " %s", argv[i]);
		rc = desktop(to, cmd);
		if (rc > 0) fprintf(stderr, "open: %s: the desktop could not start it (%ld)\n", path, rc);
		err = rc != 0;
	} else for (; i < argc; i++) {
		whole(argv[i], path, sizeof path);
		snprintf(cmd, sizeof cmd, "OPEN \"%s\"", path);
		rc = desktop(to, cmd);
		if (rc) err = 1;
		if (rc > 0) fprintf(stderr, "open: %s: the desktop could not open it (%ld)\n", argv[i], rc);
		if (rc < 0) break;
	}
	if (stay && make) {
		sprintf(cmd, "WORKSPACE %d", home);
		to_aes(cmd, 0);
	}
	return err;
usage:
	fprintf(stderr, "usage: open [-w N | -n | -r low|medium|high] [-b] [program [args...] | file... | folder...]\n"
	                "       open -l    lists the workspaces\n");
	return 2;
}

int main(int argc, char **argv)
{
	int r = strncasecmp(base_name(argv[0]), "close", 5) ? open_main(argc, argv) : close_main(argc, argv);

	rxs_client_exit();
	return r;
}
