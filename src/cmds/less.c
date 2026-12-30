/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * less - a small pager in the style of less(1)
 *   less [-iNS] [+line|+/pattern] [file...]
 *
 * Reads files (or standard input), shows them a screen at a time and
 * reads keys from the terminal (/dev/tty).  Understands VT52 reverse
 * (ESC p / ESC q), ANSI SGR colours/attributes and backspace
 * overstriking, so formatted man pages display with highlighting.
 */
#include "common.h"
#include <ctype.h>
#include <fcntl.h>
#include <termios.h>
#include "suspend.h"

typedef struct { int line, off; char attr; } drow;

static char **lines;
static int nlines;
static drow *rows;
static int nrows, rcap;
static int top;                       /* first displayed row */
static int scr_rows = 25, scr_cols = 80, page;
static int f_icase, f_num, f_chop;
static int vt52;
static int tty = -1;
static struct termios saved;
static char search_pat[128];
static int search_back;
static char **files;
static int nfiles, cur_file;
static const char *cur_name;
static char msg[160];

/* ------------------------------------------------------------------ */
/* loading                                                             */
/* ------------------------------------------------------------------ */
static void free_text(void)
{
	int i;
	for (i = 0; i < nlines; i++) free(lines[i]);
	free(lines);
	lines = 0;
	nlines = 0;
}

static int load(FILE *f)
{
	int cap = 256, len = 0, lcap = 256;
	char *buf = malloc(lcap);
	int c;
	free_text();
	lines = malloc(cap * sizeof(char *));
	if (!buf || !lines) return -1;
	for (;;) {
		c = getc(f);
		if (c == EOF || c == '\n') {
			if (c == EOF && len == 0) break;
			if (len && buf[len - 1] == '\r') len--;
			buf[len] = 0;
			if (nlines == cap) {
				char **n = realloc(lines, cap * 2 * sizeof(char *));
				if (!n) break;
				lines = n;
				cap *= 2;
			}
			lines[nlines++] = strdup(buf);
			len = 0;
			if (c == EOF) break;
			continue;
		}
		if (len + 2 > lcap) {
			char *n = realloc(buf, lcap * 2);
			if (!n) break;
			buf = n;
			lcap *= 2;
		}
		buf[len++] = (char)c;
	}
	free(buf);
	return 0;
}

/* ------------------------------------------------------------------ */
/* layout: split logical lines into screen rows                        */
/* ------------------------------------------------------------------ */

/* length of an escape sequence at s (0 if none); updates *attr */
static int escape_len(const char *s, char *attr)
{
	if (s[0] != 27) return 0;
	if (s[1] == 'p') { *attr = 1; return 2; }
	if (s[1] == 'q') { *attr = 0; return 2; }
	if (s[1] == '[') {
		int i = 2, v = 0, any = 0;
		while (s[i] && (isdigit((unsigned char)s[i]) || s[i] == ';')) {
			if (s[i] == ';') { if (v == 0) *attr = 0; else if (v == 1 || v == 4 || v == 7) *attr = 1; v = 0; }
			else { v = v * 10 + s[i] - '0'; any = 1; }
			i++;
		}
		if (s[i] == 'm') {
			if (!any || v == 0 || v == 22 || v == 24 || v == 27) *attr = 0;
			else if (v == 1 || v == 4 || v == 7) *attr = 1;
			return i + 1;
		}
		return s[i] ? i + 1 : i;
	}
	return s[1] ? 2 : 1;
}

/* width of the visible character at s, chars consumed in *n, overstrike in *bold */
static int char_width(const char *s, int col, int *n, int *bold)
{
	*bold = 0;
	if (s[1] == '\b' && s[2] && s[2] != '\b') {
		/* x\bx = bold, _\bx = underline: both shown highlighted */
		*bold = 1;
		*n = 3;
		while (s[*n] == '\b' && s[*n + 1]) *n += 2;
		return 1;
	}
	*n = 1;
	if (s[0] == '\t') return 8 - (col & 7);
	if ((unsigned char)s[0] < 32 || s[0] == 127) return 2;   /* ^X */
	return 1;
}

static int text_cols(void) { return f_num ? scr_cols - 8 : scr_cols; }

static void add_row(int line, int off, char attr)
{
	if (nrows == rcap) {
		rcap = rcap ? rcap * 2 : 1024;
		rows = realloc(rows, rcap * sizeof(drow));
		if (!rows) { fprintf(stderr, "less: out of memory\n"); exit(2); }
	}
	rows[nrows].line = line;
	rows[nrows].off = off;
	rows[nrows].attr = attr;
	nrows++;
}

static void layout(void)
{
	int l, w = text_cols();
	if (w < 10) w = 10;
	nrows = 0;
	for (l = 0; l < nlines; l++) {
		const char *s = lines[l];
		int i = 0, col = 0, n, bold, cw, e;
		char attr = 0;
		add_row(l, 0, 0);
		if (f_chop) continue;
		while (s[i]) {
			if ((e = escape_len(s + i, &attr)) > 0) { i += e; continue; }
			cw = char_width(s + i, col, &n, &bold);
			if (col + cw > w) { add_row(l, i, attr); col = 0; if (s[i] == '\t') cw = 8; }
			col += cw;
			i += n;
		}
	}
	if (nrows == 0) add_row(-1, 0, 0);
}

/* ------------------------------------------------------------------ */
/* output                                                              */
/* ------------------------------------------------------------------ */
static void out(const char *s) { fputs(s, stdout); }
static void rev_on(void) { out(vt52 ? "\033p" : "\033[7m"); }
static void rev_off(void) { out(vt52 ? "\033q" : "\033[0m"); }
static void clear_eol(void) { out(vt52 ? "\033K" : "\033[K"); }
static void home(void) { out(vt52 ? "\033H" : "\033[H"); }

static void goto_row(int r)
{
	if (vt52) printf("\033Y%c%c", 32 + r, 32);
	else printf("\033[%d;1H", r + 1);
}

static void draw_row(int r)
{
	const char *s;
	int i, col = 0, w = text_cols(), n, bold, cw, e;
	char attr, shown = 0;

	if (r >= nrows || rows[r].line < 0) {
		out("~");
		clear_eol();
		return;
	}
	s = lines[rows[r].line];
	i = rows[r].off;
	attr = rows[r].attr;
	if (f_num) {
		if (i == 0) printf("%6d  ", rows[r].line + 1);
		else out("        ");
	}
	if (attr) { rev_on(); shown = 1; }
	while (s[i]) {
		char a2 = attr;
		if ((e = escape_len(s + i, &a2)) > 0) {
			i += e;
			attr = a2;
			if (attr && !shown) { rev_on(); shown = 1; }
			else if (!attr && shown) { rev_off(); shown = 0; }
			continue;
		}
		cw = char_width(s + i, col, &n, &bold);
		if (col + cw > w) break;
		if (bold && !shown) rev_on();
		if (s[i] == '\t') { int k; for (k = 0; k < cw; k++) putchar(' '); }
		else if (bold) putchar(s[i + n - 1]);
		else if ((unsigned char)s[i] < 32 || s[i] == 127) { putchar('^'); putchar(s[i] == 127 ? '?' : s[i] + 64); }
		else putchar(s[i]);
		if (bold && !shown) rev_off();
		col += cw;
		i += n;
		if (!f_chop && r + 1 < nrows && rows[r + 1].line == rows[r].line && i >= rows[r + 1].off) break;
	}
	if (shown) rev_off();
	clear_eol();
}

static int max_top(void)
{
	int m = nrows - page;
	return m < 0 ? 0 : m;
}

static void status_line(void)
{
	goto_row(scr_rows - 1);
	rev_on();
	if (msg[0]) out(msg);
	else if (top >= max_top()) {
		if (nfiles > 1 && cur_file < nfiles - 1) printf("(END) - Next: %s", files[cur_file + 1]);
		else out("(END)");
	} else {
		int pct = nrows ? (int)((long)(top + page) * 100 / nrows) : 100;
		printf("%s %d%%", cur_name ? cur_name : ":", pct);
	}
	rev_off();
	clear_eol();
	msg[0] = 0;
	fflush(stdout);
}

static void redraw(void)
{
	int r;
	home();
	for (r = 0; r < page; r++) {
		draw_row(top + r);
		putchar('\n');
	}
	status_line();
}

/* ------------------------------------------------------------------ */
/* terminal                                                            */
/* ------------------------------------------------------------------ */
static void tty_raw(void)
{
	struct termios t;
	if (tcgetattr(tty, &saved) < 0) return;
	t = saved;
	t.c_lflag &= ~(ICANON | ECHO);
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	tcsetattr(tty, TCSANOW, &t);
	if (can_suspend()) stop_key(tty, 1);          /* ^Z: getkey() */
}

static void tty_restore(void) { stop_key(tty, 0); tcsetattr(tty, TCSANOW, &saved); }

static int one_key(void);

/* a key; ^Z stops us here, and fg brings us back */
static int getkey(void)
{
	int c;

	while ((c = one_key()) == 26 && can_suspend()) {
		goto_row(scr_rows - 1);
		clear_eol();
		fflush(stdout);
		tty_restore();
		stop_here();
		tty_raw();
		redraw();
	}
	return c;
}

static int one_key(void)
{
	unsigned char c;
	int n;

	do n = read(tty, &c, 1);
	while (n < 0 && errno == EINTR);              /* stopped by somebody else, and back */
	if (n != 1) return 'q';
	if (c == 27) {
		unsigned char k;
		if (read(tty, &k, 1) != 1) return 27;
		if (k == '[' || k == 'O') {
			if (read(tty, &k, 1) != 1) return 27;
			if (k >= '0' && k <= '9') {
				unsigned char t;
				if (read(tty, &t, 1) != 1) return 27;
				if (k == '5') return 'b';
				if (k == '6') return ' ';
				return 0;
			}
		}
		switch (k) {
		case 'A': return 'k';
		case 'B': return 'j';
		case 'C': return 0;
		case 'D': return 0;
		case 'H': return 'g';
		case 'F': return 'G';
		}
		return 0;
	}
	return c;
}

/* read a line at the bottom with the given prompt */
static int prompt_line(const char *prompt, char *buf, int max)
{
	int n = 0, c;
	goto_row(scr_rows - 1);
	out(prompt);
	clear_eol();
	fflush(stdout);
	for (;;) {
		c = getkey();
		if (c == '\r' || c == '\n') break;
		if (c == 27 || c == 3 || c == 7) return -1;
		if ((c == 8 || c == 127)) {
			if (n == 0) return -1;
			n--;
			out("\b \b");
		} else if (c >= 32 && n < max - 1) {
			buf[n++] = (char)c;
			putchar(c);
		}
		fflush(stdout);
	}
	buf[n] = 0;
	return n;
}

/* ------------------------------------------------------------------ */
/* searching                                                           */
/* ------------------------------------------------------------------ */
static void plain(const char *s, char *outb, int max)
{
	int i = 0, n = 0, e;
	char a = 0;
	while (s[i] && n < max - 1) {
		if ((e = escape_len(s + i, &a)) > 0) { i += e; continue; }
		if (s[i + 1] == '\b' && s[i + 2]) { i += 2; continue; }
		outb[n++] = s[i++];
	}
	outb[n] = 0;
}

static int contains(const char *hay, const char *needle)
{
	size_t nl = strlen(needle);
	for (; *hay; hay++) {
		if (f_icase ? !strncasecmp(hay, needle, nl) : !strncmp(hay, needle, nl)) return 1;
	}
	return 0;
}

static int row_of_line(int l)
{
	int r;
	for (r = 0; r < nrows; r++) if (rows[r].line == l) return r;
	return 0;
}

static void do_search(int backward)
{
	int start, l, step = backward ? -1 : 1;
	char buf[1024];
	if (!search_pat[0]) { strcpy(msg, "No previous search"); return; }
	start = (top < nrows && rows[top].line >= 0) ? rows[top].line : 0;
	for (l = start + step; l >= 0 && l < nlines; l += step) {
		plain(lines[l], buf, sizeof buf);
		if (contains(buf, search_pat)) {
			top = row_of_line(l);
			if (top > max_top()) top = max_top();
			return;
		}
	}
	snprintf(msg, sizeof msg, "Pattern not found: %s", search_pat);
}

/* ------------------------------------------------------------------ */
static int open_file(int idx)
{
	FILE *f;
	if (idx < 0 || idx >= nfiles) return -1;
	f = fopen(files[idx], "r");
	if (!f) {
		snprintf(msg, sizeof msg, "%s: %s", files[idx], strerror(errno));
		return -1;
	}
	load(f);
	fclose(f);
	cur_file = idx;
	cur_name = files[idx];
	layout();
	top = 0;
	return 0;
}

static void help(void)
{
	static const char *h[] = {
		"less - commands",
		"",
		"  SPACE f ^F ^V   forward one screen      b ^B      back one screen",
		"  RETURN j e      forward one line        k y       back one line",
		"  d ^D            forward half screen     u ^U      back half screen",
		"  g <             first line              G >       last line",
		"  /pattern        search forward          ?pattern  search backward",
		"  n               repeat search           N         repeat, reverse",
		"  :n  :p          next / previous file    -N -S -i  toggle option",
		"  r ^L            redraw                  q Q       quit",
		"",
		"  press any key to return",
		0
	};
	int i;
	out(vt52 ? "\033E" : "\033[H\033[J");
	for (i = 0; h[i]; i++) { out(h[i]); putchar('\n'); }
	fflush(stdout);
	getkey();
}

static void usage(void)
{
	fprintf(stderr, "usage: less [-iNS] [+line|+/pattern] [file...]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	int i, start_line = 0, quit = 0;
	const char *term = getenv("TERM");
	char start_pat[128] = "";

	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
#ifdef __MINT__
	vt52 = 1;
#endif
	if (term && !strncmp(term, "vt52", 4)) vt52 = 1;

	for (i = 1; i < argc; i++) {
		const char *o;
		if (argv[i][0] == '+') {
			if (argv[i][1] == '/') { strncpy(start_pat, argv[i] + 2, sizeof start_pat - 1); }
			else start_line = atoi(argv[i] + 1);
			continue;
		}
		if (argv[i][0] != '-' || !argv[i][1]) break;
		if (!strcmp(argv[i], "--")) { i++; break; }
		for (o = argv[i] + 1; *o; o++) {
			switch (*o) {
			case 'i': case 'I': f_icase = 1; break;
			case 'N': f_num = 1; break;
			case 'S': f_chop = 1; break;
			case 'R': case 'r': case 'F': case 'X': break;   /* accepted, default */
			default: usage();
			}
		}
	}
	files = argv + i;
	nfiles = argc - i;

	/* not a terminal on output: behave like cat */
	if (!isatty(1)) {
		int k;
		char buf[4096];
		size_t n;
		if (nfiles == 0) {
			while ((n = fread(buf, 1, sizeof buf, stdin)) > 0) fwrite(buf, 1, n, stdout);
		}
		for (k = 0; k < nfiles; k++) {
			FILE *f = fopen(files[k], "r");
			if (!f) { fprintf(stderr, "less: %s: %s\n", files[k], strerror(errno)); continue; }
			while ((n = fread(buf, 1, sizeof buf, f)) > 0) fwrite(buf, 1, n, stdout);
			fclose(f);
		}
		return 0;
	}

	if (nfiles == 0) {
		if (isatty(0)) usage();
		load(stdin);
		cur_name = 0;
		layout();
	} else {
		while (cur_file < nfiles && open_file(cur_file) < 0) {
			fprintf(stderr, "less: %s\n", msg);
			msg[0] = 0;
			cur_file++;
		}
		if (cur_file >= nfiles) return 1;
	}

	tty = open("/dev/tty", O_RDONLY);
	if (tty < 0) tty = 2;
	scr_cols = term_size(1, &scr_rows);
	page = scr_rows - 1;
	if (page < 1) page = 1;
	layout();
	tty_raw();

	if (start_line > 0) { top = row_of_line(start_line - 1); if (top > max_top()) top = max_top(); }
	if (start_pat[0]) { strcpy(search_pat, start_pat); do_search(0); }

	while (!quit) {
		int c, half = page / 2 ? page / 2 : 1;
		char buf[128];
		redraw();
		c = getkey();
		switch (c) {
		case 'q': case 'Q': case 3: quit = 1; break;
		case ' ': case 'f': case 6: case 22: case 'z':
			if (top >= max_top() && nfiles > 1 && cur_file < nfiles - 1) open_file(cur_file + 1);
			else top += page;
			break;
		case 'b': case 2: case 'w': top -= page; break;
		case '\r': case '\n': case 'j': case 'e': case 5: case 14: top++; break;
		case 'k': case 'y': case 25: case 16: case 11: top--; break;
		case 'd': case 4: top += half; break;
		case 'u': case 21: top -= half; break;
		case 'g': case '<': top = 0; break;
		case 'G': case '>': top = max_top(); break;
		case '/': case '?':
			if (prompt_line(c == '/' ? "/" : "?", buf, sizeof buf) > 0) {
				strcpy(search_pat, buf);
				search_back = c == '?';
				do_search(search_back);
			}
			break;
		case 'n': do_search(search_back); break;
		case 'N': do_search(!search_back); break;
		case 'r': case 12: break;
		case 'h': case 'H': help(); break;
		case '-':
			c = getkey();
			if (c == 'N') f_num = !f_num;
			else if (c == 'S') f_chop = !f_chop;
			else if (c == 'i') f_icase = !f_icase;
			layout();
			break;
		case ':':
			c = getkey();
			if (c == 'n' && cur_file < nfiles - 1) open_file(cur_file + 1);
			else if (c == 'p' && cur_file > 0) open_file(cur_file - 1);
			else if (c == 'q') quit = 1;
			break;
		default: break;
		}
		if (top > max_top()) top = max_top();
		if (top < 0) top = 0;
	}
	goto_row(scr_rows - 1);
	clear_eol();
	fflush(stdout);
	tty_restore();
	return 0;
}
