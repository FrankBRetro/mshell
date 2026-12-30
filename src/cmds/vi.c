/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * vi - a basic vi editor for the MSH tools
 *   vi [+line] [file]
 *
 * Normal mode:  h j k l  w b e  0 ^ $  gg G  H M L  f F t T  %
 *               ^F ^B ^D ^U  x X  dd D  yy Y  p P  r  J  ~  u ^R  .
 *               i a I A o O  s S C  cc cw c$  dw d$ dG ...  / ? n N
 *               counts (3dd, 5j)  ZZ  ^G  ^L
 * Ex commands:  :w [file]  :q  :q!  :wq  :x  :e[!] file  :r file
 *               :N  :$  :[range]d  :[range]s/old/new/[g]  :set nu|nonu
 *
 * u undoes the last change and u again redoes it (as in classic vi).
 * TOS files with CR LF line ends are written back the same way.
 */
#include "common.h"
#include <ctype.h>
#include <signal.h>
#include "suspend.h"
#include <termios.h>
#include <sys/time.h>
#ifdef __MINT__
#include <osbind.h>
#include <mintbind.h>
#endif

/* ------------------------------------------------------------------ */
/* the buffer: an array of lines; a line's text is never changed in    */
/* place (edits make a new string), which makes undo cheap             */
/* ------------------------------------------------------------------ */
static char **L;
static int nl, capl;
static char **U;                 /* undo snapshot */
static int unl, ucy, ucx, u_valid;
static char fname[256];
static int modified, crlf, readonly;
static int cy, cx, top;
static int rows = 25, cols = 80, textrows = 24;
static int vt52, f_number;
static char msg[300];
static int quit_flag;

/* yank buffer */
static char **yb;
static int ynl, ylinewise;

/* last change, for "." */
static char last_cmd[256];
static int last_len;
static char rec_buf[256];
static int rec_len, recording;
static const char *replay_p;
static int replay_n;

/* ---- pointer sets for undo bookkeeping ---- */
typedef struct { char **v; int cap; } pset;
static pset snapset;

static unsigned long phash(const void *p) { return ((unsigned long)p >> 3) * 2654435761UL; }

static void pset_build(pset *s, char **a, int n)
{
	int i;
	free(s->v);
	s->cap = 16;
	while (s->cap < n * 2 + 2) s->cap <<= 1;
	s->v = calloc(s->cap, sizeof(char *));
	if (!s->v) { s->cap = 0; return; }
	for (i = 0; i < n; i++) {
		unsigned long h = phash(a[i]) & (s->cap - 1);
		while (s->v[h] && s->v[h] != a[i]) h = (h + 1) & (s->cap - 1);
		s->v[h] = a[i];
	}
}

static int pset_has(pset *s, const char *p)
{
	unsigned long h;
	if (!s->cap) return 0;
	h = phash(p) & (s->cap - 1);
	while (s->v[h]) {
		if (s->v[h] == p) return 1;
		h = (h + 1) & (s->cap - 1);
	}
	return 0;
}

static void *xmalloc(size_t n)
{
	void *p = malloc(n);
	if (!p) { fprintf(stderr, "vi: out of memory\n"); exit(1); }
	return p;
}

static char *xstrdup(const char *s) { char *p = xmalloc(strlen(s) + 1); strcpy(p, s); return p; }

static char *strndup2(const char *s, size_t n)
{
	char *p = xmalloc(n + 1);
	memcpy(p, s, n);
	p[n] = 0;
	return p;
}

/* a line leaves the buffer: free it unless the undo snapshot uses it */
static void release(char *p) { if (p && !pset_has(&snapset, p)) free(p); }

static void ensure_cap(int n)
{
	if (n <= capl) return;
	capl = capl ? capl * 2 : 256;
	while (capl < n) capl *= 2;
	L = realloc(L, capl * sizeof(char *));
	if (!L) { fprintf(stderr, "vi: out of memory\n"); exit(1); }
}

static void set_line(int i, char *s) { char *o = L[i]; L[i] = s; release(o); }

static void insert_lines(int at, char **v, int n)
{
	ensure_cap(nl + n);
	memmove(L + at + n, L + at, (nl - at) * sizeof(char *));
	memcpy(L + at, v, n * sizeof(char *));
	nl += n;
}

static void delete_lines(int at, int n)
{
	int i;
	for (i = 0; i < n; i++) release(L[at + i]);
	memmove(L + at, L + at + n, (nl - at - n) * sizeof(char *));
	nl -= n;
	if (nl == 0) { ensure_cap(1); L[0] = xstrdup(""); nl = 1; }
}

/* before every change: remember the buffer for u */
static void snapshot(void)
{
	if (u_valid) {
		pset cur = { 0, 0 };
		int i;
		pset_build(&cur, L, nl);
		for (i = 0; i < unl; i++) if (!pset_has(&cur, U[i])) free(U[i]);
		free(cur.v);
	}
	free(U);
	U = xmalloc((nl + 1) * sizeof(char *));
	memcpy(U, L, nl * sizeof(char *));
	unl = nl; ucy = cy; ucx = cx;
	u_valid = 1;
	pset_build(&snapset, U, unl);
	modified = 1;
}

static void undo(void)
{
	char **t;
	int n, y, x;
	if (!u_valid) { strcpy(msg, "Nothing to undo"); return; }
	/* swap the buffer and the snapshot: u again redoes */
	ensure_cap(unl);
	t = xmalloc((nl + 1) * sizeof(char *));
	memcpy(t, L, nl * sizeof(char *));
	n = nl; y = cy; x = cx;
	memcpy(L, U, unl * sizeof(char *));
	nl = unl; cy = ucy; cx = ucx;
	free(U);
	U = t; unl = n; ucy = y; ucx = x;
	pset_build(&snapset, U, unl);
	modified = 1;
}

static void free_all(void)
{
	pset cur = { 0, 0 };
	int i;
	pset_build(&cur, L, nl);
	for (i = 0; i < unl; i++) if (!pset_has(&cur, U[i])) free(U[i]);
	for (i = 0; i < nl; i++) free(L[i]);
	free(cur.v);
	free(U);
	U = 0; unl = 0; u_valid = 0; nl = 0;
	pset_build(&snapset, 0, 0);
}

/* ------------------------------------------------------------------ */
/* files                                                               */
/* ------------------------------------------------------------------ */
static int read_into(const char *name, int at, long *bytes)
{
	FILE *f = fopen(name, "rb");
	char *buf = 0;
	size_t cap = 0, n;
	int c, count = 0, ncr = 0;
	if (!f) return -1;
	*bytes = 0;
	for (;;) {
		n = 0;
		while ((c = getc(f)) != EOF && c != '\n') {
			if (n + 2 > cap) { cap = cap ? cap * 2 : 128; buf = realloc(buf, cap); if (!buf) exit(1); }
			buf[n++] = (char)c;
		}
		*bytes += n + (c == '\n');
		if (c == EOF && n == 0) break;
		if (n && buf[n - 1] == '\r') { n--; ncr++; }
		{
			char *s = strndup2(buf ? buf : "", n);
			insert_lines(at + count, &s, 1);
		}
		count++;
		if (c == EOF) break;
	}
	fclose(f);
	free(buf);
	if (at == 0 && count && ncr * 2 > count) crlf = 1;
	return count;
}

static int write_file(const char *name, int from, int to)
{
	FILE *f = fopen(name, "wb");
	long bytes = 0;
	int i;
	if (!f) { snprintf(msg, sizeof msg, "\"%s\" %s", name, strerror(errno)); return -1; }
	for (i = from; i <= to; i++) {
		fputs(L[i], f);
		if (crlf) putc('\r', f);
		putc('\n', f);
		bytes += strlen(L[i]) + 1 + crlf;
	}
	if (fclose(f) != 0) { snprintf(msg, sizeof msg, "\"%s\" write error", name); return -1; }
	snprintf(msg, sizeof msg, "\"%s\" %dL, %ldC written", name, to - from + 1, bytes);
	return 0;
}

static void load(const char *name)
{
	long bytes;
	int n;
	free_all();
	crlf = 0;
	snprintf(fname, sizeof fname, "%s", name ? name : "");
	n = name && *name ? read_into(name, 0, &bytes) : -1;
	if (nl == 0) { ensure_cap(1); L[0] = xstrdup(""); nl = 1; }
	cy = cx = top = 0;
	modified = 0;
	if (!name || !*name) msg[0] = 0;
	else if (n < 0) snprintf(msg, sizeof msg, "\"%s\" [New File]", name);
	else snprintf(msg, sizeof msg, "\"%s\" %dL, %ldC%s", name, n, bytes, crlf ? " [dos]" : "");
}

/* ------------------------------------------------------------------ */
/* terminal                                                            */
/* ------------------------------------------------------------------ */
#ifdef __MINT__
static struct sgttyb tsave;
#else
static struct termios tsave;
#endif

static void raw_on(void)
{
#ifdef __MINT__
	struct sgttyb t;
	Fcntl(0, (long)&tsave, TIOCGETP);
	t = tsave;
	t.sg_flags = (t.sg_flags | 0x0010) & ~(0x0004 | 0x0002);   /* RAW, no ECHO, no CBREAK */
	Fcntl(0, (long)&t, TIOCSETN);
#else
	struct termios t;
	tcgetattr(0, &tsave);
	t = tsave;
	t.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
	t.c_iflag &= ~(IXON | ICRNL);
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	tcsetattr(0, TCSANOW, &t);
#endif
}

static void raw_off(void)
{
#ifdef __MINT__
	Fcntl(0, (long)&tsave, TIOCSETN);
#else
	tcsetattr(0, TCSANOW, &tsave);
#endif
}

static char obuf[8192];
static int olen;
static void oflush(void) { if (olen) write(1, obuf, olen); olen = 0; }
static void oput(const char *s, int n) { if (olen + n > (int)sizeof obuf) oflush(); memcpy(obuf + olen, s, n); olen += n; }
static void oputs(const char *s) { oput(s, strlen(s)); }

static void gotoxy(int r, int c)
{
	char b[40];
	if (vt52) { b[0] = 27; b[1] = 'Y'; b[2] = (char)(32 + r); b[3] = (char)(32 + c); oput(b, 4); }
	else { sprintf(b, "\033[%d;%dH", r + 1, c + 1); oputs(b); }
}
static void clear_eol(void) { oputs(vt52 ? "\033K" : "\033[K"); }
static void clear_scr(void) { oputs(vt52 ? "\033E" : "\033[H\033[2J"); }

/* key codes */
enum { K_UP = 1000, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_DEL, K_PGUP, K_PGDN };

static int input_ready(int ms)
{
	fd_set fds;
	struct timeval tv;
	FD_ZERO(&fds);
	FD_SET(0, &fds);
	tv.tv_sec = 0;
	tv.tv_usec = ms * 1000;
	return select(1, &fds, 0, 0, &tv) > 0;
}

static int raw_byte(void)
{
	unsigned char c;
	if (replay_p) {
		if (replay_n > 0) { replay_n--; return (unsigned char)*replay_p++; }
		replay_p = 0;
	}
	oflush();
	if (read(0, &c, 1) != 1) { quit_flag = 1; return 27; }
	return c;
}

static int getkey(void)
{
	int c = raw_byte();
	if (c == 27 && !replay_p && input_ready(40)) {
		int k = raw_byte();
		if (k == '[' || k == 'O') {
			k = raw_byte();
			if (k >= '0' && k <= '9') {
				int t = raw_byte();
				if (t != '~') return 0;
				return k == '3' ? K_DEL : k == '5' ? K_PGUP : k == '6' ? K_PGDN : k == '1' || k == '7' ? K_HOME : K_END;
			}
		}
		switch (k) {
		case 'A': c = K_UP; break;
		case 'B': c = K_DOWN; break;
		case 'C': c = K_RIGHT; break;
		case 'D': c = K_LEFT; break;
		case 'H': c = K_HOME; break;
		case 'F': c = K_END; break;
		default: return 27;
		}
	}
	if (recording && c < 256 && rec_len < (int)sizeof rec_buf) rec_buf[rec_len++] = (char)c;
	return c;
}

/* ------------------------------------------------------------------ */
/* display                                                             */
/* ------------------------------------------------------------------ */
static char **shadow;            /* what is on the screen now */

static int gutter(void) { return f_number ? 8 : 0; }

/* display width of s[0..n) */
static int width_of(const char *s, int n)
{
	int w = 0, i;
	for (i = 0; i < n && s[i]; i++) {
		unsigned char c = s[i];
		if (c == '\t') w += 8 - (w % 8);
		else if (c < 32 || c == 127) w += 2;
		else w++;
	}
	return w;
}

static int screen_rows_of(int line)
{
	int w = width_of(L[line], (int)strlen(L[line])), tc = cols - gutter();
	if (tc < 1) tc = 1;
	return w == 0 ? 1 : (w + tc - 1) / tc;
}

/* render buffer line into rows of text; returns rows used */
static int render_line(int line, char rowsbuf[][300], int maxrows)
{
	const char *s = L[line];
	int tc = cols - gutter(), r = 0, c = 0, w = 0;
	char *row;
	if (tc < 1) tc = 1;
	row = rowsbuf[0];
	memset(row, ' ', cols);
	row[cols] = 0;
	if (f_number) sprintf(row, "%6d  ", line + 1);
	for (; *s && r < maxrows; s++) {
		unsigned char ch = *s;
		char out[8];
		int n, k;
		if (ch == '\t') { n = 8 - (w % 8); memset(out, ' ', n); }
		else if (ch < 32 || ch == 127) { out[0] = '^'; out[1] = ch == 127 ? '?' : (char)(ch + 64); n = 2; }
		else { out[0] = (char)ch; n = 1; }
		for (k = 0; k < n; k++) {
			if (c >= tc) {
				if (++r >= maxrows) break;
				row = rowsbuf[r];
				memset(row, ' ', cols);
				row[cols] = 0;
				c = 0;
			}
			row[gutter() + c++] = out[k];
		}
		w += n;
	}
	return r + 1;
}

static int cursor_col(void)
{
	/* in normal mode the cursor sits on the last column of a tab */
	return width_of(L[cy], cx);
}

static void fix_cursor(int insert)
{
	int len;
	if (cy >= nl) cy = nl - 1;
	if (cy < 0) cy = 0;
	len = (int)strlen(L[cy]);
	if (cx > len - (insert ? 0 : 1)) cx = len - (insert ? 0 : 1);
	if (cx < 0) cx = 0;
}

static void scroll_to_cursor(void)
{
	int used, i, crow;
	int tc = cols - gutter();
	if (tc < 1) tc = 1;
	if (cy < top) top = cy;
	for (;;) {
		used = 0;
		for (i = top; i < cy; i++) used += screen_rows_of(i);
		crow = used + cursor_col() / tc;
		if (crow < textrows || top >= cy) break;
		top++;
	}
}

static void redraw(int insert, int full)
{
	static char rb[64][300];
	int r = 0, line = top, i, crow = 0, ccol = 0;
	int tc = cols - gutter();
	char status[400];

	if (tc < 1) tc = 1;
	if (!shadow) {
		shadow = calloc(rows, sizeof(char *));
		for (i = 0; i < rows; i++) shadow[i] = calloc(cols + 2, 1);
		full = 1;
	}
	if (full) {
		clear_scr();
		for (i = 0; i < rows; i++) memset(shadow[i], 0, cols + 1);
	}
	scroll_to_cursor();
	while (r < textrows) {
		int n, k;
		if (line < nl) {
			n = render_line(line, rb, 64);
			if (line == cy) {
				int cc = cursor_col();
				if (!insert && L[cy][cx] == '\t') cc += 8 - (cc % 8) - 1;
				crow = r + cc / tc;
				ccol = gutter() + cc % tc;
				if (crow >= textrows) crow = textrows - 1;
			}
			line++;
		} else {
			memset(rb[0], ' ', cols);
			rb[0][cols] = 0;
			rb[0][0] = '~';
			n = 1;
		}
		for (k = 0; k < n && r < textrows; k++, r++) {
			int e = cols;
			while (e > 0 && rb[k][e - 1] == ' ') e--;
			rb[k][e] = 0;
			if (strcmp(shadow[r], rb[k]) || full) {
				gotoxy(r, 0);
				oputs(rb[k]);
				clear_eol();
				strcpy(shadow[r], rb[k]);
			}
		}
	}
	/* status line */
	gotoxy(rows - 1, 0);
	if (msg[0]) snprintf(status, sizeof status, "%.*s", cols - 1, msg);
	else if (insert) snprintf(status, sizeof status, "-- INSERT --");
	else status[0] = 0;
	{
		char pos[40];
		int l = (int)strlen(status);
		snprintf(pos, sizeof pos, "%d,%d", cy + 1, cx + 1);
		while (l < cols - 18 && l < (int)sizeof status - 1) status[l++] = ' ';
		status[l] = 0;
		if (l + (int)strlen(pos) < cols - 1) strcat(status, pos);
	}
	oputs(status);
	clear_eol();
	gotoxy(crow, ccol);
	oflush();
}

/* read a line on the status row (for : / ?); returns 0, or -1 if cancelled */
static int prompt(const char *p, char *buf, int max)
{
	int n = 0, c;
	buf[0] = 0;
	for (;;) {
		gotoxy(rows - 1, 0);
		oputs(p);
		oputs(buf);
		clear_eol();
		oflush();
		c = getkey();
		if (c == '\r' || c == '\n') return 0;
		if (c == 27 || c == 3) return -1;
		if (c == 8 || c == 127) { if (n == 0) return -1; buf[--n] = 0; continue; }
		if (c == 21) { n = 0; buf[0] = 0; continue; }
		if (c >= 32 && c < 256 && n < max - 1) { buf[n++] = (char)c; buf[n] = 0; }
	}
}

/* ------------------------------------------------------------------ */
/* editing primitives                                                  */
/* ------------------------------------------------------------------ */
static void yank_set(char **v, int n, int linewise)
{
	int i;
	for (i = 0; i < ynl; i++) free(yb[i]);
	free(yb);
	yb = v;
	ynl = n;
	ylinewise = linewise;
}

/* text between (l1,c1) and (l2,c2), end exclusive, as lines */
static char **copy_range(int l1, int c1, int l2, int c2, int *n)
{
	char **v = xmalloc((l2 - l1 + 2) * sizeof(char *));
	int i, k = 0;
	if (l1 == l2) v[k++] = strndup2(L[l1] + c1, c2 - c1);
	else {
		v[k++] = xstrdup(L[l1] + c1);
		for (i = l1 + 1; i < l2; i++) v[k++] = xstrdup(L[i]);
		v[k++] = strndup2(L[l2], c2);
	}
	*n = k;
	return v;
}

static void delete_range(int l1, int c1, int l2, int c2)
{
	char *s;
	size_t a = c1, b = strlen(L[l2] + c2);
	s = xmalloc(a + b + 1);
	memcpy(s, L[l1], a);
	strcpy(s + a, L[l2] + c2);
	if (l2 > l1) delete_lines(l1 + 1, l2 - l1);
	set_line(l1, s);
}

static void insert_text_at(int line, int col, char **v, int n)
{
	/* paste n lines of text at (line, col) char-wise */
	const char *rest = L[line] + col;
	int i;
	if (n == 1) {
		char *s = xmalloc(strlen(L[line]) + strlen(v[0]) + 1);
		memcpy(s, L[line], col);
		strcpy(s + col, v[0]);
		strcat(s, rest);
		set_line(line, s);
		return;
	}
	{
		char *first = xmalloc(col + strlen(v[0]) + 1), *last = xmalloc(strlen(v[n - 1]) + strlen(rest) + 1);
		char **mid = xmalloc(n * sizeof(char *));
		memcpy(first, L[line], col);
		strcpy(first + col, v[0]);
		strcpy(last, v[n - 1]);
		strcat(last, rest);
		for (i = 1; i < n - 1; i++) mid[i - 1] = xstrdup(v[i]);
		mid[n - 2] = last;
		set_line(line, first);
		insert_lines(line + 1, mid, n - 1);
		free(mid);
	}
}

/* ------------------------------------------------------------------ */
/* motions                                                             */
/* ------------------------------------------------------------------ */
static int cls(int c) { return c == 0 ? -1 : isspace(c) ? 0 : (isalnum(c) || c == '_') ? 1 : 2; }

static void word_fwd(int *l, int *c, int big)
{
	const char *s = L[*l];
	int k = cls((unsigned char)s[*c]);
	if (big && k > 0) k = 1;
	if (s[*c]) {
		while (s[*c] && (big ? (cls((unsigned char)s[*c]) > 0) : cls((unsigned char)s[*c]) == k) && k > 0) (*c)++;
	}
	for (;;) {
		s = L[*l];
		while (s[*c] && isspace((unsigned char)s[*c])) (*c)++;
		if (s[*c]) return;
		if (*l >= nl - 1) { *c = (int)strlen(s); return; }
		(*l)++;
		*c = 0;
		if (!L[*l][0]) return;                 /* an empty line is a word */
	}
}

static void word_back(int *l, int *c, int big)
{
	for (;;) {
		const char *s = L[*l];
		int k;
		if (*c == 0) {
			if (*l == 0) return;
			(*l)--;
			*c = (int)strlen(L[*l]);
			if (*c == 0) return;
			continue;
		}
		(*c)--;
		while (*c > 0 && isspace((unsigned char)s[*c])) (*c)--;
		if (isspace((unsigned char)s[*c])) continue;
		k = big ? 1 : cls((unsigned char)s[*c]);
		while (*c > 0 && (big ? !isspace((unsigned char)s[*c - 1]) : cls((unsigned char)s[*c - 1]) == k)) (*c)--;
		return;
	}
}

static void word_end(int *l, int *c, int big)
{
	const char *s = L[*l];
	int k;
	if (s[*c]) (*c)++;
	for (;;) {
		s = L[*l];
		while (s[*c] && isspace((unsigned char)s[*c])) (*c)++;
		if (s[*c]) break;
		if (*l >= nl - 1) { *c = (int)strlen(s) - 1; if (*c < 0) *c = 0; return; }
		(*l)++;
		*c = 0;
	}
	k = big ? 1 : cls((unsigned char)s[*c]);
	while (s[*c + 1] && (big ? !isspace((unsigned char)s[*c + 1]) : cls((unsigned char)s[*c + 1]) == k)) (*c)++;
}

static int match_bracket(int *l, int *c)
{
	static const char pairs[] = "()[]{}";
	const char *s = L[*l], *p = 0;
	int i = *c, dir, depth = 0, y, x;
	char open, close;
	while (s[i] && !(p = strchr(pairs, s[i]))) i++;
	if (!s[i] || !p) return -1;
	open = *p;
	if ((p - pairs) % 2 == 0) { close = p[1]; dir = 1; } else { close = p[-1]; dir = -1; }
	y = *l;
	x = i;
	for (;;) {
		char ch = L[y][x];
		if (ch == open) depth++;
		else if (ch == close && --depth == 0) { *l = y; *c = x; return 0; }
		/* step to the next character, across lines */
		if (dir > 0) {
			x++;
			while (!L[y][x]) { if (++y >= nl) return -1; x = 0; if (L[y][0]) break; }
		} else {
			x--;
			while (x < 0) { if (--y < 0) return -1; x = (int)strlen(L[y]) - 1; }
		}
	}
}

/* move by motion key; returns 0 = ok, -1 = failed; sets linewise and incl */
static int last_find_cmd, last_find_ch;

static int motion(int key, int count, int *l, int *c, int *linewise, int *incl)
{
	int i, tc = cols - gutter();
	*linewise = 0;
	*incl = 0;
	switch (key) {
	case 'h': case K_LEFT: case 8: case 127:
		if (*c == 0) return -1;
		*c -= count; if (*c < 0) *c = 0; return 0;
	case 'l': case K_RIGHT: case ' ':
		if (!L[*l][*c]) return -1;
		for (i = 0; i < count && L[*l][*c]; i++) (*c)++;   /* may reach the end: fine for dl */
		return 0;
	case 'j': case K_DOWN: case 14: case '+': case '\r': case '\n':
		*linewise = 1;
		if (*l + count >= nl) { if (*l == nl - 1) return -1; *l = nl - 1; } else *l += count;
		if (key == '+' || key == '\r' || key == '\n') { *c = 0; while (isspace((unsigned char)L[*l][*c])) (*c)++; }
		return 0;
	case 'k': case K_UP: case 16: case '-':
		*linewise = 1;
		if (*l == 0) return -1;
		*l -= count; if (*l < 0) *l = 0;
		if (key == '-') { *c = 0; while (isspace((unsigned char)L[*l][*c])) (*c)++; }
		return 0;
	case '0': case K_HOME: *c = 0; return 0;
	case '^': *c = 0; while (L[*l][*c] && isspace((unsigned char)L[*l][*c])) (*c)++; return 0;
	case '$': case K_END:
		if (count > 1) { *l += count - 1; if (*l >= nl) *l = nl - 1; }
		*c = (int)strlen(L[*l]); if (*c > 0) (*c)--; *incl = 1; return 0;
	case 'w': case 'W': for (i = 0; i < count; i++) word_fwd(l, c, key == 'W'); return 0;
	case 'b': case 'B': for (i = 0; i < count; i++) word_back(l, c, key == 'B'); return 0;
	case 'e': case 'E': for (i = 0; i < count; i++) word_end(l, c, key == 'E'); *incl = 1; return 0;
	case 'G':
		*linewise = 1;
		*l = count > 0 ? count - 1 : nl - 1;
		if (*l >= nl) *l = nl - 1;
		*c = 0; while (isspace((unsigned char)L[*l][*c])) (*c)++;
		return 0;
	case 'H': case 'M': case 'L': {
		int r = 0, ln = top, lastln = top;
		*linewise = 1;
		while (ln < nl && r + screen_rows_of(ln) <= textrows) { r += screen_rows_of(ln); lastln = ln; ln++; }
		if (key == 'H') *l = top + count - 1;
		else if (key == 'L') *l = lastln - (count - 1);
		else *l = top + (lastln - top) / 2;
		if (*l < top) *l = top;
		if (*l > lastln) *l = lastln;
		*c = 0; while (isspace((unsigned char)L[*l][*c])) (*c)++;
		return 0;
	}
	case '%': *incl = 1; return match_bracket(l, c);
	case 'f': case 'F': case 't': case 'T': case ';': case ',': {
		int ch, cmd = key, k, x = *c;
		const char *s = L[*l];
		if (key == ';' || key == ',') {
			if (!last_find_cmd) return -1;
			cmd = last_find_cmd;
			if (key == ',') cmd = cmd == 'f' ? 'F' : cmd == 'F' ? 'f' : cmd == 't' ? 'T' : 't';
			ch = last_find_ch;
		} else {
			ch = getkey();
			if (ch == 27 || ch > 255) return -1;
			last_find_cmd = key;
			last_find_ch = ch;
		}
		for (k = 0; k < count; k++) {
			if (cmd == 'f' || cmd == 't') {
				do x++; while (s[x] && s[x] != ch);
				if (!s[x]) return -1;
			} else {
				do x--; while (x >= 0 && s[x] != ch);
				if (x < 0) return -1;
			}
		}
		if (cmd == 't') x--;
		if (cmd == 'T') x++;
		*c = x;
		*incl = cmd == 'f' || cmd == 't';
		return 0;
	}
	case 6: case K_PGDN:                         /* ^F */
		*linewise = 1;
		top += textrows - 2 > 0 ? (textrows - 2) * count : 1;
		if (top >= nl) top = nl - 1;
		*l = top; return 0;
	case 2: case K_PGUP:                         /* ^B */
		*linewise = 1;
		top -= textrows - 2 > 0 ? (textrows - 2) * count : 1;
		if (top < 0) top = 0;
		*l = top + textrows - 1 < nl ? top + textrows - 1 : nl - 1;
		return 0;
	case 4:                                      /* ^D */
		*linewise = 1; *l += textrows / 2; if (*l >= nl) *l = nl - 1; top += textrows / 2;
		if (top > nl - 1) top = nl - 1;
		return 0;
	case 21:                                     /* ^U */
		*linewise = 1; *l -= textrows / 2; if (*l < 0) *l = 0; top -= textrows / 2; if (top < 0) top = 0;
		return 0;
	}
	(void)tc;
	return -1;
}

/* ------------------------------------------------------------------ */
/* searching and ex commands                                           */
/* ------------------------------------------------------------------ */
static char last_search[200];
static int last_dir = 1;

static int search(const char *pat, int dir, int wrapmsg)
{
	int l = cy, c = cx, n;
	size_t pl = strlen(pat);
	if (!pl) { strcpy(msg, "No previous search"); return -1; }
	for (n = 0; n <= nl; n++) {
		const char *s = L[l], *hit = 0;
		if (dir > 0) {
			const char *from = (n == 0) ? (s[c] ? s + c + 1 : s + c) : s;
			hit = strstr(from, pat);
		} else {
			const char *p;
			int lim = (n == 0) ? c : (int)strlen(s) + 1;
			for (p = s; (p = strstr(p, pat)) != 0 && p - s < lim; p++) hit = p;
		}
		if (hit) {
			cy = l;
			cx = (int)(hit - s);
			msg[0] = 0;
			if (n > 0 && ((dir > 0 && l < cy) || (dir < 0 && l > cy)) && wrapmsg)
				strcpy(msg, dir > 0 ? "search hit BOTTOM, continuing at TOP" : "search hit TOP, continuing at BOTTOM");
			return 0;
		}
		l += dir;
		if (l >= nl) { l = 0; if (wrapmsg) strcpy(msg, "search hit BOTTOM, continuing at TOP"); }
		if (l < 0) { l = nl - 1; if (wrapmsg) strcpy(msg, "search hit TOP, continuing at BOTTOM"); }
	}
	snprintf(msg, sizeof msg, "Pattern not found: %s", pat);
	return -1;
}

static int parse_addr(const char **p, int *v)
{
	const char *s = *p;
	if (*s == '.') { *v = cy; s++; }
	else if (*s == '$') { *v = nl - 1; s++; }
	else if (isdigit((unsigned char)*s)) { *v = (int)strtol(s, (char **)&s, 10) - 1; }
	else return 0;
	while (*s == '+' || *s == '-') {
		int sign = *s++ == '+' ? 1 : -1, n = 1;
		if (isdigit((unsigned char)*s)) n = (int)strtol(s, (char **)&s, 10);
		*v += sign * n;
	}
	*p = s;
	return 1;
}

static void ex_substitute(int l1, int l2, const char *arg)
{
	char delim = arg[0], old[200], rep[200];
	const char *p = arg + 1;
	int n = 0, global = 0, count = 0, l;
	if (!delim) { strcpy(msg, "Usage: :s/old/new/[g]"); return; }
	while (*p && *p != delim && n < 199) { if (*p == '\\' && p[1] == delim) p++; old[n++] = *p++; }
	old[n] = 0;
	if (*p) p++;
	n = 0;
	while (*p && *p != delim && n < 199) { if (*p == '\\' && p[1] == delim) p++; rep[n++] = *p++; }
	rep[n] = 0;
	if (*p) p++;
	if (*p == 'g') global = 1;
	if (!old[0]) { if (!last_search[0]) { strcpy(msg, "No previous pattern"); return; } strcpy(old, last_search); }
	snapshot();
	for (l = l1; l <= l2; l++) {
		const char *s = L[l], *hit;
		char *out;
		size_t ol = strlen(old), rl = strlen(rep), cap;
		int k = 0;
		if (!strstr(s, old)) continue;
		cap = strlen(s) + 1;
		for (hit = s; (hit = strstr(hit, old)) != 0; hit += ol) { cap += rl; if (!global) break; }
		out = xmalloc(cap + 1);
		out[0] = 0;
		while ((hit = strstr(s, old)) != 0) {
			strncat(out, s, hit - s);
			strcat(out, rep);
			s = hit + ol;
			k++;
			if (!global) break;
		}
		strcat(out, s);
		set_line(l, out);
		count += k;
		cy = l;
	}
	if (!count) snprintf(msg, sizeof msg, "Pattern not found: %s", old);
	else snprintf(msg, sizeof msg, "%d substitution%s", count, count == 1 ? "" : "s");
	cx = 0;
}

/* ^Z and :stop.  In raw mode the terminal leaves the key to us */
static void suspend(void)
{
	if (!can_suspend()) { strcpy(msg, "This shell has no job control"); return; }
	gotoxy(rows - 1, 0);
	clear_eol();
	if (vt52) oputs("\033v");
	oflush();
	raw_off();
	stop_here();
	raw_on();
	if (vt52) oputs("\033w\033e");
	redraw(0, 1);
}

static void ex_command(const char *cmdline)
{
	const char *p = cmdline;
	int l1 = cy, l2 = cy, have = 0, force = 0;
	char cmd[32], arg[256];
	int n = 0;

	while (*p == ' ' || *p == ':') p++;
	if (*p == '%') { l1 = 0; l2 = nl - 1; have = 2; p++; }
	else if (parse_addr(&p, &l1)) {
		have = 1;
		l2 = l1;
		if (*p == ',') { p++; if (!parse_addr(&p, &l2)) l2 = l1; have = 2; }
	}
	if (l1 < 0) l1 = 0;
	if (l2 >= nl) l2 = nl - 1;
	while (*p && isalpha((unsigned char)*p) && n < 31) cmd[n++] = *p++;
	cmd[n] = 0;
	if (*p == '!') { force = 1; p++; }
	while (*p == ' ') p++;
	snprintf(arg, sizeof arg, "%s", p);

	if (!cmd[0] && !*p) {
		if (have) { cy = l2 < 0 ? 0 : l2; cx = 0; while (isspace((unsigned char)L[cy][cx])) cx++; }
		return;
	}
	if (!strcmp(cmd, "q") || !strcmp(cmd, "quit")) {
		if (modified && !force) { strcpy(msg, "No write since last change (add ! to override)"); return; }
		quit_flag = 1;
		return;
	}
	if (!strcmp(cmd, "w") || !strcmp(cmd, "write") || !strcmp(cmd, "wq") || !strcmp(cmd, "x") || !strcmp(cmd, "xit")) {
		const char *name = arg[0] ? arg : fname;
		if (!strcmp(cmd, "x") && !modified) { quit_flag = 1; return; }
		if (!name[0]) { strcpy(msg, "No file name"); return; }
		if (readonly && !force && !strcmp(name, fname)) { strcpy(msg, "File is read only (add ! to override)"); return; }
		if (!have) { l1 = 0; l2 = nl - 1; }
		if (write_file(name, l1, l2) < 0) return;
		if (!fname[0]) snprintf(fname, sizeof fname, "%s", name);
		if (!strcmp(name, fname) && l1 == 0 && l2 == nl - 1) modified = 0;
		if (cmd[0] != 'w' || cmd[1] == 'q') quit_flag = 1;
		return;
	}
	if (!strcmp(cmd, "stop") || !strcmp(cmd, "st") || !strcmp(cmd, "suspend") || !strcmp(cmd, "sus")) { suspend(); return; }
	if (!strcmp(cmd, "e") || !strcmp(cmd, "edit")) {
		if (modified && !force) { strcpy(msg, "No write since last change (add ! to override)"); return; }
		load(arg[0] ? arg : fname);
		return;
	}
	if (!strcmp(cmd, "r") || !strcmp(cmd, "read")) {
		long bytes;
		int cnt;
		if (!arg[0]) { strcpy(msg, "No file name"); return; }
		snapshot();
		cnt = read_into(arg, l2 + 1, &bytes);
		if (cnt < 0) { snprintf(msg, sizeof msg, "\"%s\" %s", arg, strerror(errno)); return; }
		snprintf(msg, sizeof msg, "\"%s\" %dL, %ldC", arg, cnt, bytes);
		cy = l2 + 1 < nl ? l2 + 1 : nl - 1;
		return;
	}
	if (!strcmp(cmd, "d") || !strcmp(cmd, "delete")) {
		int k;
		char **v = xmalloc((l2 - l1 + 2) * sizeof(char *));
		snapshot();
		for (k = l1; k <= l2; k++) v[k - l1] = xstrdup(L[k]);
		yank_set(v, l2 - l1 + 1, 1);
		delete_lines(l1, l2 - l1 + 1);
		cy = l1 < nl ? l1 : nl - 1;
		cx = 0;
		return;
	}
	if (!strcmp(cmd, "s") || !strcmp(cmd, "substitute")) { ex_substitute(l1, l2, p); return; }
	if (!strcmp(cmd, "set") || !strcmp(cmd, "se")) {
		if (!strcmp(arg, "nu") || !strcmp(arg, "number")) f_number = 1;
		else if (!strcmp(arg, "nonu") || !strcmp(arg, "nonumber")) f_number = 0;
		else if (!strcmp(arg, "dos")) { crlf = 1; modified = 1; }
		else if (!strcmp(arg, "unix")) { crlf = 0; modified = 1; }
		else snprintf(msg, sizeof msg, "Options: number nonumber dos unix");
		return;
	}
	if (!strcmp(cmd, "f") || !strcmp(cmd, "file")) {
		snprintf(msg, sizeof msg, "\"%s\"%s %d lines", fname[0] ? fname : "[No Name]", modified ? " [Modified]" : "", nl);
		return;
	}
	if (!strcmp(cmd, "h") || !strcmp(cmd, "help")) {
		strcpy(msg, ":w :q :q! :wq :e file :r file :N :%s/a/b/g :set nu   -- see: man vi");
		return;
	}
	snprintf(msg, sizeof msg, "Not an editor command: %s", cmdline);
}

/* ------------------------------------------------------------------ */
/* insert mode                                                         */
/* ------------------------------------------------------------------ */
static void insert_mode(void)
{
	for (;;) {
		int c;
		fix_cursor(1);
		redraw(1, 0);
		c = getkey();
		if (c == 27) { if (cx > 0) cx--; break; }
		if (quit_flag) break;
		if (c == K_LEFT) { if (cx > 0) cx--; continue; }
		if (c == K_RIGHT) { if (L[cy][cx]) cx++; continue; }
		if (c == K_UP) { if (cy > 0) cy--; continue; }
		if (c == K_DOWN) { if (cy < nl - 1) cy++; continue; }
		if (c == K_HOME) { cx = 0; continue; }
		if (c == K_END) { cx = (int)strlen(L[cy]); continue; }
		if (c == '\r' || c == '\n') {
			char *a = strndup2(L[cy], cx), *b = xstrdup(L[cy] + cx);
			set_line(cy, a);
			insert_lines(cy + 1, &b, 1);
			cy++;
			cx = 0;
			continue;
		}
		if (c == 8 || c == 127) {
			if (cx > 0) {
				char *s = xmalloc(strlen(L[cy]));
				memcpy(s, L[cy], cx - 1);
				strcpy(s + cx - 1, L[cy] + cx);
				set_line(cy, s);
				cx--;
			} else if (cy > 0) {
				int pl = (int)strlen(L[cy - 1]);
				char *s = xmalloc(pl + strlen(L[cy]) + 1);
				strcpy(s, L[cy - 1]);
				strcat(s, L[cy]);
				set_line(cy - 1, s);
				delete_lines(cy, 1);
				cy--;
				cx = pl;
			}
			continue;
		}
		if (c == K_DEL) {
			if (L[cy][cx]) {
				char *s = xmalloc(strlen(L[cy]));
				memcpy(s, L[cy], cx);
				strcpy(s + cx, L[cy] + cx + 1);
				set_line(cy, s);
			}
			continue;
		}
		if (c == 23) {                          /* ctrl-W: delete the word before */
			int x = cx;
			char *s;
			while (x > 0 && isspace((unsigned char)L[cy][x - 1])) x--;
			while (x > 0 && !isspace((unsigned char)L[cy][x - 1])) x--;
			s = xmalloc(strlen(L[cy]) + 1);
			memcpy(s, L[cy], x);
			strcpy(s + x, L[cy] + cx);
			set_line(cy, s);
			cx = x;
			continue;
		}
		if ((c >= 32 && c < 256) || c == '\t') {
			char *s = xmalloc(strlen(L[cy]) + 2);
			memcpy(s, L[cy], cx);
			s[cx] = (char)c;
			strcpy(s + cx + 1, L[cy] + cx);
			set_line(cy, s);
			cx++;
		}
	}
}

/* ------------------------------------------------------------------ */
/* normal mode                                                         */
/* ------------------------------------------------------------------ */
static void begin_record(int first_key, int count)
{
	recording = 1;
	rec_len = 0;
	if (count > 1) rec_len = snprintf(rec_buf, sizeof rec_buf, "%d", count);
	if (rec_len < (int)sizeof rec_buf) rec_buf[rec_len++] = (char)first_key;
}

static void end_record(void)
{
	if (!recording) return;
	recording = 0;
	if (replay_p) return;
	memcpy(last_cmd, rec_buf, rec_len);
	last_len = rec_len;
}

static void do_operator(int op, int rawcount)
{
	int key, l = cy, c = cx, linewise, incl, l1, c1, l2, c2, cnt2 = 0, n;
	int count = rawcount ? rawcount : 1;
	char **v;
	key = getkey();
	while (key >= '1' && key <= '9' ? 1 : (cnt2 && key == '0')) { cnt2 = cnt2 * 10 + key - '0'; key = getkey(); }
	if (cnt2) { count *= cnt2; rawcount = count; }
	if (key == op || (op == 'c' && key == 'c')) {
		/* dd yy cc: whole lines */
		l1 = cy;
		l2 = cy + count - 1;
		if (l2 >= nl) l2 = nl - 1;
		v = xmalloc((l2 - l1 + 2) * sizeof(char *));
		for (n = l1; n <= l2; n++) v[n - l1] = xstrdup(L[n]);
		yank_set(v, l2 - l1 + 1, 1);
		if (op == 'y') { if (l2 > l1) snprintf(msg, sizeof msg, "%d lines yanked", l2 - l1 + 1); return; }
		snapshot();
		if (op == 'd') {
			delete_lines(l1, l2 - l1 + 1);
			cy = l1 < nl ? l1 : nl - 1;
			cx = 0;
			while (isspace((unsigned char)L[cy][cx])) cx++;
			if (l2 > l1 + 1) snprintf(msg, sizeof msg, "%d fewer lines", l2 - l1 + 1);
		} else {
			if (l2 > l1) delete_lines(l1 + 1, l2 - l1);
			set_line(l1, xstrdup(""));
			cy = l1;
			cx = 0;
			insert_mode();
		}
		return;
	}
	if (op == 'c' && (key == 'w' || key == 'W') && L[cy][cx] && !isspace((unsigned char)L[cy][cx])) {
		/* cw on a word changes to the end of that word (like ce, but
		 * starting from the last letter it stays in the word) */
		int big = key == 'W', k = cls((unsigned char)L[cy][cx]), i;
		const char *s = L[cy];
		c = cx;
		while (s[c + 1] && (big ? !isspace((unsigned char)s[c + 1]) : cls((unsigned char)s[c + 1]) == k)) c++;
		for (i = 1; i < count; i++) word_end(&l, &c, big);
		incl = 1;
		linewise = 0;
	} else {
		if (key == 'g') { if (getkey() != 'g') return; key = 'G'; rawcount = 1; }
		if (motion(key, key == 'G' ? rawcount : count, &l, &c, &linewise, &incl) < 0) return;
	}
	if ((key == 'w' || key == 'W') && l > cy && op != 'y') {
		/* dw at the last word of a line stops at the end of the line */
		l = cy;
		c = (int)strlen(L[cy]);
	}
	if (linewise) {
		l1 = l < cy ? l : cy;
		l2 = l < cy ? cy : l;
		v = xmalloc((l2 - l1 + 2) * sizeof(char *));
		for (n = l1; n <= l2; n++) v[n - l1] = xstrdup(L[n]);
		yank_set(v, l2 - l1 + 1, 1);
		if (op == 'y') { cy = l1; return; }
		snapshot();
		if (op == 'd') {
			delete_lines(l1, l2 - l1 + 1);
			cy = l1 < nl ? l1 : nl - 1;
			cx = 0;
		} else {
			if (l2 > l1) delete_lines(l1 + 1, l2 - l1);
			set_line(l1, xstrdup(""));
			cy = l1; cx = 0;
			insert_mode();
		}
		return;
	}
	if (l < cy || (l == cy && c < cx)) { l1 = l; c1 = c; l2 = cy; c2 = cx; }
	else { l1 = cy; c1 = cx; l2 = l; c2 = c; }
	if (incl && L[l2][c2]) c2++;
	v = copy_range(l1, c1, l2, c2, &n);
	yank_set(v, n, 0);
	if (op == 'y') { cy = l1; cx = c1; return; }
	snapshot();
	delete_range(l1, c1, l2, c2);
	cy = l1;
	cx = c1;
	if (op == 'c') insert_mode();
}

static void put_text(int after, int count)
{
	int k;
	if (!ynl) { strcpy(msg, "Nothing in register"); return; }
	snapshot();
	for (k = 0; k < count; k++) {
		if (ylinewise) {
			char **v = xmalloc(ynl * sizeof(char *));
			int i, at = after ? cy + 1 : cy;
			for (i = 0; i < ynl; i++) v[i] = xstrdup(yb[i]);
			insert_lines(at, v, ynl);
			free(v);
		} else {
			int col = after && L[cy][0] ? cx + 1 : cx;
			insert_text_at(cy, col, yb, ynl);
		}
	}
	if (ylinewise) {
		cy = after ? cy + 1 : cy;
		cx = 0;
		while (isspace((unsigned char)L[cy][cx])) cx++;
	} else if (ynl == 1) cx = (after && L[cy][0] ? cx + 1 : cx) + (int)strlen(yb[0]) * count - 1;
	else cx = after ? cx + 1 : cx;
}

static void normal_mode(void)
{
	int count = 0, c;
	fix_cursor(0);
	redraw(0, 0);
	c = getkey();
	if (quit_flag) return;
	msg[0] = 0;
	while ((c >= '1' && c <= '9') || (count && c == '0')) { count = count * 10 + c - '0'; c = getkey(); }
	{
		int cnt = count ? count : 1, l = cy, x = cx, lw, inc;
		switch (c) {
		case 'i': case 'a': case 'I': case 'A': case 'o': case 'O':
		case 's': case 'S': case 'C': case 'x': case 'X': case 'D': case 'r': case 'J': case '~':
		case 'p': case 'P': case 'd': case 'c':
			begin_record(c, count);
		}
		switch (c) {
		case ':': {
			char buf[256];
			if (prompt(":", buf, sizeof buf) == 0) ex_command(buf);
			break;
		}
		case '/': case '?': {
			char buf[200];
			if (prompt(c == '/' ? "/" : "?", buf, sizeof buf) == 0) {
				if (buf[0]) strcpy(last_search, buf);
				last_dir = c == '/' ? 1 : -1;
				search(last_search, last_dir, 1);
			}
			break;
		}
		case 'n': search(last_search, last_dir, 1); break;
		case 'N': search(last_search, -last_dir, 1); break;
		case 'i': snapshot(); insert_mode(); break;
		case 'a': snapshot(); if (L[cy][0]) cx++; insert_mode(); break;
		case 'I': snapshot(); cx = 0; while (isspace((unsigned char)L[cy][cx])) cx++; insert_mode(); break;
		case 'A': snapshot(); cx = (int)strlen(L[cy]); insert_mode(); break;
		case 'o': case 'O': {
			char *s = xstrdup("");
			snapshot();
			if (c == 'o') cy++;
			insert_lines(cy, &s, 1);
			cx = 0;
			insert_mode();
			break;
		}
		case 'x': case 'X': {
			int a, b, n;
			char **v;
			if (!L[cy][0]) break;
			if (c == 'x') { a = cx; b = cx + cnt; if (b > (int)strlen(L[cy])) b = (int)strlen(L[cy]); }
			else { if (cx == 0) break; b = cx; a = cx - cnt; if (a < 0) a = 0; }
			v = copy_range(cy, a, cy, b, &n);
			yank_set(v, n, 0);
			snapshot();
			delete_range(cy, a, cy, b);
			cx = a;
			break;
		}
		case 's': {
			int b = cx + cnt, n;
			char **v;
			if (b > (int)strlen(L[cy])) b = (int)strlen(L[cy]);
			v = copy_range(cy, cx, cy, b, &n);
			yank_set(v, n, 0);
			snapshot();
			delete_range(cy, cx, cy, b);
			insert_mode();
			break;
		}
		case 'S': replay_p = "cc"; replay_n = 2; do_operator(getkey(), count); break;
		case 'D': case 'C': {
			int n;
			char **v = copy_range(cy, cx, cy, (int)strlen(L[cy]), &n);
			yank_set(v, n, 0);
			snapshot();
			delete_range(cy, cx, cy, (int)strlen(L[cy]));
			if (c == 'C') insert_mode();
			break;
		}
		case 'd': case 'c': case 'y': do_operator(c, count); break;
		case 'Y': {
			char **v;
			int k, l2 = cy + cnt - 1 < nl ? cy + cnt - 1 : nl - 1;
			v = xmalloc((l2 - cy + 2) * sizeof(char *));
			for (k = cy; k <= l2; k++) v[k - cy] = xstrdup(L[k]);
			yank_set(v, l2 - cy + 1, 1);
			break;
		}
		case 'p': put_text(1, cnt); break;
		case 'P': put_text(0, cnt); break;
		case 'r': {
			int ch = getkey(), k;
			char *s;
			if (ch == 27 || ch > 255 || (int)strlen(L[cy]) < cx + cnt) break;
			snapshot();
			s = xstrdup(L[cy]);
			if (ch == '\r') {
				char *b = xstrdup(L[cy] + cx + cnt);
				s[cx] = 0;
				set_line(cy, s);
				insert_lines(cy + 1, &b, 1);
				cy++; cx = 0;
			} else {
				for (k = 0; k < cnt; k++) s[cx + k] = (char)ch;
				set_line(cy, s);
				cx += cnt - 1;
			}
			break;
		}
		case '~': {
			char *s;
			int k;
			if (!L[cy][0]) break;
			snapshot();
			s = xstrdup(L[cy]);
			for (k = 0; k < cnt && s[cx]; k++, cx++)
				s[cx] = isupper((unsigned char)s[cx]) ? (char)tolower((unsigned char)s[cx]) : (char)toupper((unsigned char)s[cx]);
			set_line(cy, s);
			break;
		}
		case 'J': {
			int k;
			if (cy >= nl - 1) break;
			snapshot();
			for (k = 0; k < (cnt > 1 ? cnt - 1 : 1) && cy < nl - 1; k++) {
				const char *b = L[cy + 1];
				char *s;
				int la = (int)strlen(L[cy]);
				while (isspace((unsigned char)*b)) b++;
				while (la > 0 && isspace((unsigned char)L[cy][la - 1])) la--;
				s = xmalloc(la + strlen(b) + 2);
				memcpy(s, L[cy], la);
				s[la] = 0;
				if (la && *b && *b != ')') strcat(s, " ");
				strcat(s, b);
				cx = la;
				set_line(cy, s);
				delete_lines(cy + 1, 1);
			}
			break;
		}
		case 'u': case 18: undo(); break;
		case '.':
			if (last_len) {
				static char buf[256];
				memcpy(buf, last_cmd, last_len);
				replay_p = buf;
				replay_n = last_len;
			}
			break;
		case 'Z':
			if (getkey() == 'Z') ex_command("x");
			break;
		case 'g':
			if (getkey() == 'g') { cy = count ? count - 1 : 0; if (cy >= nl) cy = nl - 1; cx = 0; }
			break;
		case 7:                                     /* ^G */
			ex_command("f");
			break;
		case 12:                                    /* ^L */
			redraw(0, 1);
			break;
		case 26:                                    /* ^Z */
			suspend();
			break;
		case 27:
			break;
		default:
			if (motion(c, c == 'G' ? count : cnt, &l, &x, &lw, &inc) == 0) { cy = l; cx = x; }
			else if (!strchr("hjkl", c)) oputs("\007");
		}
		end_record();
	}
}

/* ------------------------------------------------------------------ */
int main(int argc, char **argv)
{
	const char *file = 0, *term = getenv("TERM");
	int i, start_line = -1;

	fix_dev_args(argc, argv);         /* /dev/c means the root of C: */
	for (i = 1; i < argc; i++) {
		if (argv[i][0] == '+') start_line = argv[i][1] ? atoi(argv[i] + 1) : 0;
		else if (!strcmp(argv[i], "-R")) readonly = 1;
		else if (!file) file = argv[i];
	}
	if (!isatty(0) || !isatty(1)) {
		fprintf(stderr, "vi: standard input and output must be a terminal\n");
		return 1;
	}
#ifdef __MINT__
	vt52 = 1;
#endif
	if (term && !strncmp(term, "vt52", 4)) vt52 = 1;
	cols = term_size(1, &rows);
	if (rows < 3) rows = 3;
	if (cols > 290) cols = 290;
	textrows = rows - 1;

	load(file);
	if (start_line == 0) cy = nl - 1;
	else if (start_line > 0) cy = start_line - 1 < nl ? start_line - 1 : nl - 1;

	signal(SIGINT, SIG_IGN);
	raw_on();
	if (vt52) oputs("\033w\033e");               /* no auto-wrap, cursor on */
	redraw(0, 1);
	while (!quit_flag) {
		normal_mode();
		if (readonly && modified && quit_flag == 0) { /* allowed, but :w will complain via message */ }
	}
	gotoxy(rows - 1, 0);
	clear_eol();
	if (vt52) oputs("\033v");
	oflush();
	raw_off();
	return 0;
}
