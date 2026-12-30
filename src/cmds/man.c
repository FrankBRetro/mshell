/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * man - format and display manual pages
 *   man [-w] [section] name
 *   man -k keyword
 *
 * Pages are looked up as <dir>/man<s>/<name>.<s> (troff -man source,
 * formatted here) or <dir>/cat<s>/<name>.<s> (preformatted text) in
 * each directory of $MANPATH, then in "man" next to this program and
 * a few standard places.  Output goes through $PAGER (default "less")
 * when it is a terminal.
 */
#include "common.h"
#include <ctype.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <signal.h>

#define MAXDIRS 16
static char *mandirs[MAXDIRS];
static int nmandirs;

/* ------------------------------------------------------------------ */
/* output buffer and attributes                                        */
/* ------------------------------------------------------------------ */
enum { A_ROMAN, A_BOLD, A_ITAL };
#define M_BOLD  '\001'
#define M_ITAL  '\002'
#define M_ROMAN '\003'

static char *obuf;
static long olen, ocap;
static int fancy;          /* emit highlight escapes */
static int vt52;
static int width = 80;

static void oadd(const char *s, long n)
{
	if (olen + n + 1 > ocap) {
		ocap = (olen + n + 1) * 2;
		obuf = realloc(obuf, ocap);
		if (!obuf) { fprintf(stderr, "man: out of memory\n"); exit(2); }
	}
	memcpy(obuf + olen, s, n);
	olen += n;
	obuf[olen] = 0;
}
static void oputs(const char *s) { oadd(s, strlen(s)); }

/* emit text containing M_* markers, translated to escapes */
static void emit_marked(const char *s)
{
	int cur = A_ROMAN;
	for (; *s; s++) {
		if (*s == M_BOLD || *s == M_ITAL || *s == M_ROMAN) {
			int want = *s == M_BOLD ? A_BOLD : *s == M_ITAL ? A_ITAL : A_ROMAN;
			if (want != cur && fancy) {
				if (vt52) oputs(want == A_ROMAN ? "\033q" : (cur == A_ROMAN ? "\033p" : ""));
				else oputs(want == A_BOLD ? "\033[0;1m" : want == A_ITAL ? "\033[0;4m" : "\033[0m");
			}
			cur = want;
			continue;
		}
		oadd(s, 1);
	}
	if (cur != A_ROMAN && fancy) oputs(vt52 ? "\033q" : "\033[0m");
}

static int vis_len(const char *s)
{
	int n = 0;
	for (; *s; s++) if (*s != M_BOLD && *s != M_ITAL && *s != M_ROMAN) n++;
	return n;
}

/* ------------------------------------------------------------------ */
/* filling                                                             */
/* ------------------------------------------------------------------ */
static char line[1024];          /* current output line (marked) */
static int line_vis;             /* visible length incl. indent  */
static int indent = 7;           /* current left margin           */
static int base_indent = 7;
static int temp_indent = -1;     /* first-line indent for .TP tags */
static int nofill;
static int pending_tag;          /* next text line is a .TP tag  */
static int tp_width = 7;
static int font = A_ROMAN;       /* current inline font          */
static int blank_pending;
static int just_heading;        /* nothing written since .SH */

static void put_spaces(char *dst, int n)
{
	int l = strlen(dst);
	while (n-- > 0 && l < (int)sizeof line - 2) dst[l++] = ' ';
	dst[l] = 0;
}

static void flush_line(void)
{
	if (line_vis > 0 || line[0]) {
		emit_marked(line);
		oputs("\n");
		just_heading = 0;
	}
	line[0] = 0;
	line_vis = 0;
	temp_indent = -1;
}

static void blank_line(void)
{
	flush_line();
	if (just_heading) return;
	if (olen > 0 && !(olen >= 2 && obuf[olen - 1] == '\n' && obuf[olen - 2] == '\n')) oputs("\n");
}

static void start_line_if_needed(void)
{
	if (line_vis == 0 && line[0] == 0) {
		int ind = temp_indent >= 0 ? temp_indent : indent;
		put_spaces(line, ind);
		line_vis = ind;
	}
}

static void add_word(const char *w)
{
	int wl = vis_len(w);
	if (blank_pending) { blank_line(); blank_pending = 0; }
	if (line_vis > 0 && line[0] && line_vis + 1 + wl > width - 1 && !nofill) flush_line();
	if (line_vis == 0 && line[0] == 0) start_line_if_needed();
	else if (line_vis > (temp_indent >= 0 ? temp_indent : indent) || nofill) {
		int l = strlen(line);
		if (l < (int)sizeof line - 2) { line[l] = ' '; line[l + 1] = 0; line_vis++; }
	}
	if (strlen(line) + strlen(w) < sizeof line - 2) {
		strcat(line, w);
		line_vis += wl;
	}
}

/* ------------------------------------------------------------------ */
/* inline escapes: \fB \fI \fR \fP \- \(xx \e \& etc.                   */
/* ------------------------------------------------------------------ */
static void translate(const char *in, char *out, int max)
{
	int n = 0, prev = A_ROMAN;
	const char *p = in;
	char fc[3] = { M_ROMAN, M_BOLD, M_ITAL };
	if (font != A_ROMAN && n < max - 1) out[n++] = fc[font];
	while (*p && n < max - 4) {
		if (*p != '\\') { out[n++] = *p++; continue; }
		p++;
		switch (*p) {
		case 'f': {
			int nf = font;
			p++;
			if (*p == 'B') nf = A_BOLD;
			else if (*p == 'I') nf = A_ITAL;
			else if (*p == 'R') nf = A_ROMAN;
			else if (*p == 'P') nf = prev;
			if (*p) p++;
			prev = font;
			font = nf;
			out[n++] = fc[font];
			break;
		}
		case '-': out[n++] = '-'; p++; break;
		case 'e': case '\\': out[n++] = '\\'; p++; break;
		case '&': case '|': case '^': p++; break;
		case ' ': case '~': out[n++] = '\x1f'; p++; break;   /* unbreakable space */
		case '(':
			if (p[1] && p[2]) {
				if (!strncmp(p + 1, "em", 2)) { out[n++] = '-'; out[n++] = '-'; }
				else if (!strncmp(p + 1, "bu", 2)) out[n++] = '*';
				else if (!strncmp(p + 1, "co", 2)) { out[n++] = '('; out[n++] = 'c'; out[n++] = ')'; }
				else if (!strncmp(p + 1, "lq", 2) || !strncmp(p + 1, "rq", 2)) out[n++] = '"';
				else if (!strncmp(p + 1, "aq", 2)) out[n++] = '\'';
				else out[n++] = '?';
				p += 3;
			} else p++;
			break;
		case '"': while (*p) p++; break;          /* comment */
		case 0: break;
		default: out[n++] = *p++; break;
		}
	}
	out[n] = 0;
}

/* fill text into words */
static void add_text(const char *raw)
{
	char t[1024], word[512];
	const char *p;
	int wn = 0;
	translate(raw, t, sizeof t);
	if (nofill) {
		char *q;
		for (q = t; *q; q++) if (*q == '\x1f') *q = ' ';
		if (blank_pending) { blank_line(); blank_pending = 0; }
		flush_line();
		put_spaces(line, indent);
		strcat(line, t);
		line_vis = indent + vis_len(t);
		flush_line();
		return;
	}
	for (p = t; ; p++) {
		if (*p == ' ' || *p == '\t' || *p == 0) {
			if (wn) {
				char *q;
				word[wn] = 0;
				for (q = word; *q; q++) if (*q == '\x1f') *q = ' ';
				add_word(word);
				wn = 0;
			}
			if (!*p) break;
		} else if (wn < (int)sizeof word - 1) word[wn++] = *p;
	}
}

/* ------------------------------------------------------------------ */
/* macro arguments, with "quoted strings"                               */
/* ------------------------------------------------------------------ */
static int split_args(char *s, char **av, int max)
{
	int n = 0;
	while (*s && n < max) {
		while (*s == ' ' || *s == '\t') s++;
		if (!*s) break;
		if (*s == '"') {
			av[n++] = ++s;
			while (*s && *s != '"') s++;
		} else {
			av[n++] = s;
			while (*s && *s != ' ' && *s != '\t') s++;
		}
		if (*s) *s++ = 0;
	}
	return n;
}

/* .B .I .BR .IR .RB .RI .BI .IB : alternate fonts, no spaces between */
static void alt_fonts(int f1, int f2, char **av, int ac, int join)
{
	char buf[1024], tmp[512];
	int i, save = font;
	char fc[3] = { M_ROMAN, M_BOLD, M_ITAL };
	buf[0] = 0;
	for (i = 0; i < ac; i++) {
		int f = (i % 2 == 0) ? f1 : f2;
		size_t l = strlen(buf);
		font = f;
		translate(av[i], tmp, sizeof tmp);
		if (l + strlen(tmp) + 3 >= sizeof buf) break;
		if (!join && i) strcat(buf, " ");
		strcat(buf, tmp);
		buf[strlen(buf) + 1] = 0;
		buf[strlen(buf)] = fc[A_ROMAN];
	}
	font = save;
	/* add as words (spaces inside args become hard spaces) */
	{
		char *p;
		for (p = buf; *p; p++) if (*p == ' ' && join) *p = '\x1f';
	}
	{
		char word[1024];
		int wn = 0;
		const char *p;
		for (p = buf; ; p++) {
			if (*p == ' ' || *p == 0) {
				if (wn) {
					char *q;
					word[wn] = 0;
					for (q = word; *q; q++) if (*q == '\x1f') *q = ' ';
					add_word(word);
					wn = 0;
				}
				if (!*p) break;
			} else if (wn < (int)sizeof word - 1) word[wn++] = *p;
		}
	}
}

/* ------------------------------------------------------------------ */
/* the formatter                                                       */
/* ------------------------------------------------------------------ */
static char th_name[64], th_sec[16], th_date[64], th_src[64], th_title[64];

static void heading_line(void)
{
	char left[100], buf[300];
	int pad, l;
	snprintf(left, sizeof left, "%s(%s)", th_name, th_sec);
	l = strlen(left);
	pad = width - 2 * l - (int)strlen(th_title);
	if (pad < 2) pad = 2;
	snprintf(buf, sizeof buf, "%s%*s%s%*s%s\n\n", left, pad / 2, "", th_title,
	         pad - pad / 2, "", left);
	oputs(buf);
}

static void footer_line(void)
{
	char buf[300];
	int pad;
	flush_line();
	pad = width - (int)strlen(th_src) - (int)strlen(th_date) - (int)strlen(th_name) - (int)strlen(th_sec) - 3;
	if (pad < 2) pad = 2;
	snprintf(buf, sizeof buf, "\n%s%*s%s%*s%s(%s)\n", th_src, pad / 2, "", th_date,
	         pad - pad / 2, "", th_name, th_sec);
	oputs(buf);
}

static void request(char *ln)
{
	char *av[16], name[8];
	int ac, k = 0;
	char *p = ln + 1;
	while (*p == ' ') p++;
	while (*p && *p != ' ' && *p != '\t' && k < 7) name[k++] = *p++;
	name[k] = 0;
	ac = split_args(p, av, 16);

	if (!strcmp(name, "\\\"") || name[0] == '\\') return;     /* comment */
	if (!strcmp(name, "TH")) {
		strncpy(th_name, ac > 0 ? av[0] : "", sizeof th_name - 1);
		strncpy(th_sec, ac > 1 ? av[1] : "", sizeof th_sec - 1);
		strncpy(th_date, ac > 2 ? av[2] : "", sizeof th_date - 1);
		strncpy(th_src, ac > 3 ? av[3] : "", sizeof th_src - 1);
		strncpy(th_title, ac > 4 ? av[4] : "", sizeof th_title - 1);
		heading_line();
		return;
	}
	if (!strcmp(name, "SH") || !strcmp(name, "SS")) {
		char t[256], txt[256] = "";
		int i, save = font;
		flush_line();
		if (olen > 0 && !(obuf[olen - 1] == '\n' && olen > 1 && obuf[olen - 2] == '\n')) oputs("\n");
		blank_pending = 0;
		for (i = 0; i < ac; i++) { if (i) strcat(txt, " "); strncat(txt, av[i], sizeof txt - strlen(txt) - 2); }
		font = A_ROMAN;
		translate(txt, t, sizeof t);
		font = save;
		indent = base_indent = 7;
		line[0] = 0;
		put_spaces(line, name[1] == 'S' ? 3 : 0);
		{
			size_t l = strlen(line);
			line[l] = M_BOLD; line[l + 1] = 0;
		}
		strcat(line, t);
		line_vis = 1;
		flush_line();
		just_heading = 1;
		pending_tag = 0;
		tp_width = 7;
		return;
	}
	if (!strcmp(name, "PP") || !strcmp(name, "P") || !strcmp(name, "LP")) {
		flush_line();
		indent = base_indent;
		blank_pending = 1;
		pending_tag = 0;
		tp_width = 7;
		return;
	}
	if (!strcmp(name, "TP")) {
		flush_line();
		blank_pending = 1;
		if (ac > 0 && atoi(av[0]) > 0) tp_width = atoi(av[0]);
		pending_tag = 1;
		return;
	}
	if (!strcmp(name, "IP")) {
		int w = ac > 1 ? atoi(av[1]) : 7;
		flush_line();
		blank_pending = 1;
		if (w <= 0) w = 7;
		indent = base_indent;
		if (ac > 0 && av[0][0]) {
			char t[256];
			translate(av[0], t, sizeof t);
			if (blank_pending) { blank_line(); blank_pending = 0; }
			put_spaces(line, base_indent);
			strcat(line, t);
			line_vis = base_indent + vis_len(t);
			if (line_vis >= base_indent + w - 1) flush_line();
			else { put_spaces(line, base_indent + w - line_vis); line_vis = base_indent + w; }
		}
		indent = base_indent + w;
		return;
	}
	if (!strcmp(name, "RS")) { flush_line(); base_indent += ac > 0 ? atoi(av[0]) : 7; indent = base_indent; return; }
	if (!strcmp(name, "RE")) { flush_line(); base_indent -= 7; if (base_indent < 7) base_indent = 7; indent = base_indent; return; }
	if (!strcmp(name, "br")) { flush_line(); return; }
	if (!strcmp(name, "sp")) { blank_line(); return; }
	if (!strcmp(name, "nf") || !strcmp(name, "EX")) { flush_line(); nofill = 1; return; }
	if (!strcmp(name, "fi") || !strcmp(name, "EE")) { flush_line(); nofill = 0; return; }
	if (!strcmp(name, "B"))  { alt_fonts(A_BOLD, A_BOLD, av, ac, 0); goto after_text; }
	if (!strcmp(name, "I"))  { alt_fonts(A_ITAL, A_ITAL, av, ac, 0); goto after_text; }
	if (!strcmp(name, "BR")) { alt_fonts(A_BOLD, A_ROMAN, av, ac, 1); goto after_text; }
	if (!strcmp(name, "RB")) { alt_fonts(A_ROMAN, A_BOLD, av, ac, 1); goto after_text; }
	if (!strcmp(name, "IR")) { alt_fonts(A_ITAL, A_ROMAN, av, ac, 1); goto after_text; }
	if (!strcmp(name, "RI")) { alt_fonts(A_ROMAN, A_ITAL, av, ac, 1); goto after_text; }
	if (!strcmp(name, "BI")) { alt_fonts(A_BOLD, A_ITAL, av, ac, 1); goto after_text; }
	if (!strcmp(name, "IB")) { alt_fonts(A_ITAL, A_BOLD, av, ac, 1); goto after_text; }
	return;                                     /* unknown request: ignore */
after_text:
	if (pending_tag == 2) {
		/* the tag line of a .TP has been written: move to the body indent */
		pending_tag = 0;
		if (line_vis >= base_indent + tp_width - 1) flush_line();
		else { put_spaces(line, base_indent + tp_width - line_vis); line_vis = base_indent + tp_width; }
		indent = base_indent + tp_width;
	}
}

static void text_line(char *ln)
{
	if (!*ln && !nofill) { blank_line(); return; }
	add_text(ln);
}

static void format_page(FILE *f)
{
	char ln[1024];
	while (fgets(ln, sizeof ln, f)) {
		char *e = ln + strlen(ln);
		while (e > ln && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		if (pending_tag == 1) {
			/* this line is the tag of a .TP paragraph */
			flush_line();
			if (blank_pending) { blank_line(); blank_pending = 0; }
			indent = base_indent;
			pending_tag = 2;
			if (ln[0] == '.' || ln[0] == '\'') request(ln);
			else {
				add_text(ln);
				if (line_vis >= base_indent + tp_width - 1) flush_line();
				else { put_spaces(line, base_indent + tp_width - line_vis); line_vis = base_indent + tp_width; }
				indent = base_indent + tp_width;
				pending_tag = 0;
			}
			continue;
		}
		if (ln[0] == '.' || ln[0] == '\'') request(ln);
		else text_line(ln);
	}
	if (th_name[0]) footer_line();
	else flush_line();
}

/* ------------------------------------------------------------------ */
/* finding pages                                                       */
/* ------------------------------------------------------------------ */
static void add_dir(const char *d)
{
	struct stat st;
	int i;
	if (nmandirs >= MAXDIRS || !*d) return;
	if (stat(d, &st) < 0 || !S_ISDIR(st.st_mode)) return;
	for (i = 0; i < nmandirs; i++) if (!strcmp(mandirs[i], d)) return;
	mandirs[nmandirs++] = strdup(d);
}

static void setup_dirs(const char *argv0)
{
	const char *mp = getenv("MANPATH");
	char dir[512];
	if (mp && *mp) {
		const char *seps = (strchr(mp, ';') || strchr(mp, ',')) ? ";," : ":";
		const char *p = mp;
		while (*p) {
			int n = 0;
			if (seps[0] == ':' && isalpha((unsigned char)p[0]) && p[1] == ':' && (p[2] == '\\' || p[2] == '/')) {
				dir[n++] = *p++; dir[n++] = *p++;
			}
			while (*p && !strchr(seps, *p) && n < (int)sizeof dir - 1) dir[n++] = *p++;
			dir[n] = 0;
			add_dir(dir);
			if (*p) p++;
		}
	}
	if (argv0 && *argv0) {
		const char *b = base_name(argv0);
		int l = b - argv0;
		char d2[512];
		if (l > 0) {
			memcpy(dir, argv0, l);
			dir[l] = 0;
			snprintf(d2, sizeof d2, "%sman", dir);
			add_dir(d2);
			snprintf(d2, sizeof d2, "%s..%cman", dir, argv0[l - 1]);
			add_dir(d2);
		}
	}
	add_dir("man");
	add_dir("/usr/share/man");
	add_dir("/usr/man");
	add_dir("/usr/local/man");
}

/* the section folders a man directory has (man1, cat1 ...), read once:
 * no looking for pages in folders that aren't there */
static char *subdirs[MAXDIRS];
static int has_sub(int d, const char *name)
{
	const char *p;
	char sub[16];
	size_t l, i;
	for (i = 0; name[i] && i < sizeof sub - 1; i++) sub[i] = (char)tolower((unsigned char)name[i]);
	sub[i] = 0;
	l = i;
	if (!subdirs[d]) {
		DIR *dir = opendir(mandirs[d]);
		struct dirent *e;
		size_t n = 1, cap = 256;
		char *b = malloc(cap);
		if (!b) return 1;                         /* no memory: look anyway */
		b[0] = '\n'; b[1] = 0;
		while (dir && (e = readdir(dir)) != 0) {
			size_t k = strlen(e->d_name), i;
			if (strncasecmp(e->d_name, "man", 3) && strncasecmp(e->d_name, "cat", 3)) continue;
			if (n + k + 2 > cap) { char *nb = realloc(b, cap * 2 + k); if (!nb) break; b = nb; cap = cap * 2 + k; }
			for (i = 0; i < k; i++) b[n++] = (char)tolower((unsigned char)e->d_name[i]);
			b[n++] = '\n';
			b[n] = 0;
		}
		if (dir) closedir(dir);
		subdirs[d] = b;
	}
	for (p = subdirs[d]; (p = strstr(p, sub)) != 0; p++)
		if (p[-1] == '\n' && p[l] == '\n') return 1;
	return 0;
}

/* find a page; returns 1 = roff source, 2 = preformatted, 0 = none */
static int find_page(const char *sec, const char *name, char *path, int max)
{
	/* section a: the MeagREDOS commands of msh's MeagRE personality,
	 * looked at first when that personality is in use */
	const char *pers = getenv("MSH_PERSONALITY");
	const char *secs = (pers && !strcasecmp(pers, "meagre")) ? "a18235467" : "18235467a";
	int d;
	const char *s;
	for (d = 0; d < nmandirs; d++) {
		for (s = sec ? sec : secs; *s; s++) {
			char sname[4] = { *s, 0, 0, 0 };
			char sub[600];
			struct stat st;
			if (sec) { strncpy(sname, sec, 3); sname[3] = 0; }
			snprintf(sub, sizeof sub, "man%s", sname);
			if (has_sub(d, sub)) {
				path_join(path, max, mandirs[d], sub);
				snprintf(sub, sizeof sub, "%s/%s.%s", path, name, sname);
				if (stat(sub, &st) == 0) { strncpy(path, sub, max - 1); path[max - 1] = 0; return 1; }
			}
			snprintf(sub, sizeof sub, "cat%s", sname);
			if (has_sub(d, sub)) {
				path_join(path, max, mandirs[d], sub);
				snprintf(sub, sizeof sub, "%s/%s.%s", path, name, sname);
				if (stat(sub, &st) == 0) { strncpy(path, sub, max - 1); path[max - 1] = 0; return 2; }
			}
			if (sec) break;
		}
	}
	return 0;
}

/* man -k: search NAME sections */
static int apropos(const char *kw)
{
	int d, found = 0;
	for (d = 0; d < nmandirs; d++) {
		DIR *dir = opendir(mandirs[d]);
		struct dirent *e;
		if (!dir) continue;
		while ((e = readdir(dir)) != 0) {
			char sub[600];
			DIR *sd;
			struct dirent *pe;
			if (strncmp(e->d_name, "man", 3) || !e->d_name[3]) continue;
			path_join(sub, sizeof sub, mandirs[d], e->d_name);
			sd = opendir(sub);
			if (!sd) continue;
			while ((pe = readdir(sd)) != 0) {
				char file[800], ln[512];
				FILE *f;
				int in_name = 0;
				if (pe->d_name[0] == '.') continue;
				path_join(file, sizeof file, sub, pe->d_name);
				f = fopen(file, "r");
				if (!f) continue;
				while (fgets(ln, sizeof ln, f)) {
					if (!strncmp(ln, ".SH", 3)) {
						if (in_name) break;
						in_name = strstr(ln, "NAME") != 0;
						continue;
					}
					if (in_name && ln[0] != '.') {
						char t[512], *q, *r;
						const char *k;
						translate(ln, t, sizeof t);
						for (q = r = t; *q; q++)
							if (*q != M_BOLD && *q != M_ITAL && *q != M_ROMAN && *q != '\n') *r++ = *q;
						*r = 0;
						for (k = t; *k; k++) if (!strncasecmp(k, kw, strlen(kw))) break;
						if (*k) {
							char nm[64], *dot;
							strncpy(nm, pe->d_name, sizeof nm - 1);
							nm[sizeof nm - 1] = 0;
							dot = strrchr(nm, '.');
							if (dot) { *dot = 0; printf("%s (%s)", nm, dot + 1); }
							else printf("%s", nm);
							{
								const char *dash = strstr(t, " - ");
								printf(" - %s\n", dash ? dash + 3 : t);
							}
							found = 1;
						}
						break;
					}
				}
				fclose(f);
			}
			closedir(sd);
		}
		closedir(dir);
	}
	if (!found) { fprintf(stderr, "%s: nothing appropriate.\n", kw); return 1; }
	return 0;
}

/* ------------------------------------------------------------------ */
/* pager                                                               */
/* ------------------------------------------------------------------ */
static const char *exe_ext[] = { "", ".ttp", ".tos", ".prg", ".app", 0 };

static char *find_program(const char *name)
{
	static char cand[600];
	const char *p = getenv("PATH");
	char dir[256];
	int i;
	struct stat st;
	if (strchr(name, '/') || strchr(name, '\\') || strchr(name, ':')) {
		for (i = 0; exe_ext[i]; i++) {
			snprintf(cand, sizeof cand, "%s%s", name, exe_ext[i]);
			if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) return cand;
		}
		return 0;
	}
	if (!p) p = ".";
	while (*p) {
		const char *seps = (strchr(p, ';') || strchr(p, ',')) ? ";," : ":";
		int n = 0;
		if (seps[0] == ':' && isalpha((unsigned char)p[0]) && p[1] == ':' && (p[2] == '\\' || p[2] == '/')) {
			dir[n++] = *p++; dir[n++] = *p++;
		}
		while (*p && !strchr(seps, *p) && n < (int)sizeof dir - 1) dir[n++] = *p++;
		dir[n] = 0;
		if (*p) p++;
		if (!n) strcpy(dir, ".");
		for (i = 0; exe_ext[i]; i++) {
			char nm[300];
			snprintf(nm, sizeof nm, "%s%s", name, exe_ext[i]);
			path_join(cand, sizeof cand, dir, nm);
			if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) return cand;
		}
	}
	return 0;
}

static void show(void)
{
	const char *pager = getenv("PAGER");
	char pbuf[256], *av[16];
	char *prog;
	int ac, fd[2];
	pid_t pid;

	if (!isatty(1) || (pager && !*pager)) { fwrite(obuf, 1, olen, stdout); return; }
	if (!pager) pager = "less";
	strncpy(pbuf, pager, sizeof pbuf - 1);
	pbuf[sizeof pbuf - 1] = 0;
	{
		char *t = strtok(pbuf, " ");
		for (ac = 0; t && ac < 15; t = strtok(0, " ")) av[ac++] = t;
		av[ac] = 0;
	}
	if (ac == 0 || (prog = find_program(av[0])) == 0) {
		fwrite(obuf, 1, olen, stdout);
		return;
	}
	fflush(stdout);
	if (is_magic()) {
		/* MagiC: no parallel Pexec, so the page goes through a file
		 * which the pager reads as its standard input */
		char tmp[300];
		int t, s0;
		long r = -1;
		tp_tmpname(tmp, sizeof tmp, "MAN", 0);
		t = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
		if (t < 0 || write(t, obuf, olen) != olen) {
			if (t >= 0) { close(t); unlink(tmp); }
			fwrite(obuf, 1, olen, stdout);
			return;
		}
		close(t);
		t = open(tmp, O_RDONLY);
		s0 = dup(0);
		if (t >= 0) { dup2(t, 0); close(t); r = tp_spawn(0, prog, av); }
		if (s0 >= 0) { dup2(s0, 0); close(s0); }
		unlink(tmp);
		if (r < 0) fwrite(obuf, 1, olen, stdout);
		return;
	}
	if (pipe(fd) < 0) {
		fwrite(obuf, 1, olen, stdout);
		return;
	}
	{
		pid = vfork();
		if (pid == 0) {
			dup2(fd[0], 0);
			close(fd[0]);
			close(fd[1]);
			execv(prog, av);
			_exit(127);
		}
	}
	close(fd[0]);
	if (pid < 0) { close(fd[1]); fwrite(obuf, 1, olen, stdout); return; }
	{
		long done = 0;
		signal(SIGPIPE, SIG_IGN);
		while (done < olen) {
			long n = write(fd[1], obuf + done, olen - done);
			if (n <= 0) break;
			done += n;
		}
	}
	close(fd[1]);
	while (waitpid(pid, 0, 0) < 0 && errno == EINTR) ;      /* ^Z and fg wake us, too */
}

static void usage(void)
{
	fprintf(stderr, "usage: man [-w] [section] name   (section a: MeagREDOS commands)\n"
	                "       man -k keyword\n");
	exit(2);
}

int main(int argc, char **argv)
{
	char path[600];
	const char *sec = 0, *name;
	int i = 1, where = 0, kind;
	FILE *f;
	const char *term = getenv("TERM");

#ifdef __MINT__
	vt52 = 1;
#endif
	if (term && !strncmp(term, "vt52", 4)) vt52 = 1;
	setup_dirs(argv[0]);

	if (i < argc && !strcmp(argv[i], "--help")) usage();
	if (i < argc && !strcmp(argv[i], "-k")) {
		if (i + 1 >= argc) usage();
		return apropos(argv[i + 1]);
	}
	if (i < argc && !strcmp(argv[i], "-w")) { where = 1; i++; }
	if (i + 1 < argc && (isdigit((unsigned char)argv[i][0]) || !strcmp(argv[i], "a") || !strcmp(argv[i], "A"))) {
		sec = argv[i++];
		if (*sec == 'A') sec = "a";
	}
	if (i >= argc) usage();
	name = argv[i];

	kind = find_page(sec, name, path, sizeof path);
	if (!kind) {
		/* MeagREDOS names are typed in any case: List, LIST */
		static char low[128];
		int k;
		for (k = 0; name[k] && k < 127; k++) low[k] = tolower((unsigned char)name[k]);
		low[k] = 0;
		if (strcmp(low, name)) kind = find_page(sec, low, path, sizeof path);
	}
	if (!kind) {
		if (sec) fprintf(stderr, "No entry for %s in section %s of the manual\n", name, sec);
		else fprintf(stderr, "No manual entry for %s\n", name);
		if (nmandirs == 0) fprintf(stderr, "(no man directories found; set MANPATH)\n");
		return 1;
	}
	if (where) { puts(path); return 0; }

	f = fopen(path, "r");
	if (!f) { fprintf(stderr, "man: %s: %s\n", path, strerror(errno)); return 1; }

	fancy = isatty(1);
	width = isatty(1) ? term_size(1, 0) : 80;
	if (width > 100) width = 100;
	if (width < 40) width = 40;

	if (kind == 2) {
		char buf[4096];
		size_t n;
		while ((n = fread(buf, 1, sizeof buf, f)) > 0) oadd(buf, n);
	} else format_page(f);
	fclose(f);
	show();
	return 0;
}
