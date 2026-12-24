/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * msrexx.c - MShell's STREX port, MSHELL.1 (STREX is the Atari's ARexx).
 * Included by mshell.c.  The port is there only while STREX's REXXD is
 * running; without it (or with STREX=OFF) MShell runs as before.
 *
 * Tabs are numbered as in TABS (1, 2 ...); CURRENT (or *) is the tab in
 * front.  RUN and WAITFOR answer later (the SDK's deferred replies), so
 * MShell goes on working while a script waits.
 *
 *   VERSION                          RESULT "MShell 2.0"
 *   TABS                             RESULT "tab window shell folder;..."
 *   NEWWINDOW [SHELL s] [DIR d] [POS x y w h]   RESULT the new tab
 *   NEWTAB [WINDOW n] [SHELL s] [DIR d]         RESULT the new tab
 *   SELECT tab | CLOSE tab
 *   SEND tab text                    types text (\n Return, \t, \e, \\)
 *   SENDKEY tab key                  RETURN TAB ESC BACKSPACE DELETE UP
 *                                    DOWN LEFT RIGHT HOME, ^C (any ^x)
 *   RUN tab command [TIMEOUT s]      runs it at the prompt; RC its exit code
 *   WAITFOR tab text [TIMEOUT s]     waits for text in new output (60 s)
 *   GETTEXT tab [LINES n]            RESULT the screen, or the last n lines
 *   GETCWD tab                       RESULT the shell's folder
 *   JOBS tab                         RESULT MSH's jobs, "id R|S command" a line each
 *   TABAT tab                        RESULT "x y h": where to right-click the tab, menu line height
 *   LASTMENU                         RESULT "x y first chosen cx cy": the last popup menu
 *   BOOST [n]                        RESULT the priority boost (MiNT); n sets it (0 off)
 *   STATS [RESET]                    RESULT MShell's own times (ms): see below
 *   STATUS tab                       RESULT "prompt n" or "busy"
 *   CLEAR tab                        the screen and the scroll-back
 *   INVERSE tab [ON|OFF|TOGGLE]
 *   OPENSESSION name | SAVESESSION name
 *   QUIT
 */
#include "rexxst.h"

#define MSH_VERSION MSHELL_VERSION

#define RX_MAXWAIT 8

typedef struct {
	int used, run;                /* run: RUN, else WAITFOR */
	session *s;
	void *ticket;
	long start;                   /* WAITFOR: only text after this */
	long deadline;                /* time(), or 0: none */
	char pat[100];
} rx_wait;

static RxsPort *rx_port;
static rx_wait rx_waits[RX_MAXWAIT];
static int rx_nwait, rx_quit;

static int rx_tab_id(session *s) { return (int)(s - sess) + 1; }

/* the next word; "quoted" or 'quoted' words keep their blanks */
static char *rx_word(char **pp)
{
	char *p = *pp, *w;
	while (*p == ' ' || *p == '\t') p++;
	if (!*p) { *pp = p; return 0; }
	if (*p == '"' || *p == '\'') {
		char q = *p++;
		w = p;
		while (*p && *p != q) p++;
	} else {
		w = p;
		while (*p && *p != ' ' && *p != '\t') p++;
	}
	if (*p) *p++ = 0;
	*pp = p;
	return w;
}

/* the rest of the line, as text (quotes taken off when they enclose it) */
static char *rx_rest(char **pp)
{
	char *p = *pp, *e;
	while (*p == ' ' || *p == '\t') p++;
	e = p + strlen(p);
	while (e > p && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
	if (e - p >= 2 && (*p == '"' || *p == '\'') && e[-1] == *p) { e[-1] = 0; p++; }
	*pp = p + strlen(p);
	return p;
}

static int rx_is(const char *w, const char *kw) { return w && !strcasecmp(w, kw); }

static session *rx_session(const char *w)
{
	int n;
	if (!w) return 0;
	if (!strcasecmp(w, "CURRENT") || !strcmp(w, "*")) return cur_sess(top_win());
	n = atoi(w);
	if (n < 1 || n > MAXSESS || !sess[n - 1].used) return 0;
	return &sess[n - 1];
}

static int rx_pk(const char *w)
{
	if (!w) return -1;
	if (!strcasecmp(w, "msh") || !strcasecmp(w, "mint")) return P_MSH;
	if (!strcasecmp(w, "ash") || !strcasecmp(w, "meagre")) return P_ASH;
	if (!strcasecmp(w, "vsh") || !strcasecmp(w, "vms")) return P_VSH;
	if (!strcasecmp(w, "cpm")) return P_CPM;
	if (!strcasecmp(w, "dos")) return P_DOS;
	if (!strcasecmp(w, "own")) return P_OWN;
	return -2;
}

/* "\n" Return, "\t", "\e" ESC, "\\" */
static long rx_unescape(const char *in, char *out, long max)
{
	long n = 0;
	for (; *in && n < max - 1; in++) {
		if (*in != '\\' || !in[1]) { out[n++] = *in; continue; }
		switch (*++in) {
		case 'n': case 'r': out[n++] = '\r'; break;
		case 't': out[n++] = '\t'; break;
		case 'e': out[n++] = 27; break;
		default: out[n++] = *in; break;
		}
	}
	out[n] = 0;
	return n;
}

static void rx_send_key(session *s, int c)
{
	if ((s->held || ash_running(s)) && ash_key(s, c)) { refresh(s); return; }
	if (!s->tty_mode && !s->raw_keys) { cooked_key(s, c); refresh(s); }
	else { char b = (char)c; send_bytes(s, &b, 1); }
}

/* the window of a session, and its place in it */
static int rx_tab_index(session *s)
{
	int i;
	if (!s->win) return -1;
	for (i = 0; i < s->win->ntabs; i++) if (s->win->tab[i] == s) return i;
	return -1;
}

static void rx_resolve_session(char *out, int max, const char *name)
{
	if (strchr(name, ':') || strchr(name, '\\') || strchr(name, '/')) snprintf(out, max, "%s", name);
	else snprintf(out, max, "%s%s", app_dir, name);
	{
		/* no extension: .MSS */
		const char *b = out, *q;
		for (q = out; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') b = q + 1;
		if (!strchr(b, '.') && strlen(out) + 4 < (size_t)max) strcat(out, ".MSS");
	}
}

/* ---------------------------------------------------------------- */
/* waiting: RUN and WAITFOR                                            */
/* ---------------------------------------------------------------- */
static int rx_add_wait(session *s, int run, const char *pat, long timeout, RxsResult *res)
{
	int i;
	void *t;
	for (i = 0; i < RX_MAXWAIT && rx_waits[i].used; i++) ;
	if (i == RX_MAXWAIT) return 0;
	t = rxs_defer(res);
	if (!t) return 0;
	memset(&rx_waits[i], 0, sizeof rx_waits[i]);
	rx_waits[i].used = 1;
	rx_waits[i].run = run;
	rx_waits[i].s = s;
	rx_waits[i].ticket = t;
	rx_waits[i].start = s->rx_total;
	rx_waits[i].deadline = timeout > 0 ? (long)time(0) + timeout : 0;
	if (pat) snprintf(rx_waits[i].pat, sizeof rx_waits[i].pat, "%s", pat);
	rx_nwait++;
	return 1;
}

static void rx_done(rx_wait *w, long rc, const char *result)
{
	rxs_reply(rx_port, w->ticket, rc, result, -1);
	w->used = 0;
	rx_nwait--;
}

/* the shell reported its prompt: RUNs in it are done */
static void rx_prompt(session *s)
{
	int i;
	for (i = 0; i < RX_MAXWAIT; i++)
		if (rx_waits[i].used && rx_waits[i].run && rx_waits[i].s == s) {
			char b[12];
			sprintf(b, "%d", s->last_status);
			rx_done(&rx_waits[i], s->last_status, b);
		}
}

/* is pat in what came after `start`? */
static int rx_seen(session *s, long start, const char *pat)
{
	long have = s->rx_total < (long)sizeof s->b->rx_recent ? s->rx_total : (long)sizeof s->b->rx_recent;
	long from = s->rx_total - have, k;
	char lin[sizeof s->b->rx_recent + 1];
	int n = 0;
	if (start > from) from = start;
	for (k = from; k < s->rx_total; k++) lin[n++] = s->b->rx_recent[k % (long)sizeof s->b->rx_recent];
	lin[n] = 0;
	return strstr(lin, pat) != 0;
}

/* output from the shell: the text of it, for WAITFOR */
static void rx_feed(session *s, const char *p, long n)
{
	long i;
	int any = 0;
	for (i = 0; i < n; i++) {
		unsigned char c = (unsigned char)p[i];
		switch (s->rx_esc) {
		case 1:                                     /* after ESC */
			s->rx_esc = c == 'Y' ? 2 : c == ']' ? 4 : (c == 'b' || c == 'c') ? 3 : 0;
			continue;
		case 2: s->rx_esc = 3; continue;            /* ESC Y row col */
		case 3: s->rx_esc = 0; continue;
		case 4: if (c == 7) s->rx_esc = 0; continue;     /* ESC ] ... BEL */
		}
		if (c == 27) { s->rx_esc = 1; continue; }
		if (c < 32 && c != '\n' && c != '\t') continue;
		s->b->rx_recent[s->rx_total % (long)sizeof s->b->rx_recent] = (char)c;
		s->rx_total++;
		any = 1;
	}
	if (!any || !rx_nwait) return;
	for (i = 0; i < RX_MAXWAIT; i++) {
		rx_wait *w = &rx_waits[i];
		if (w->used && !w->run && w->s == s && rx_seen(s, w->start, w->pat)) rx_done(w, 0, w->pat);
	}
}

/* time-outs, and tabs that went away */
static void rx_tick(void)
{
	int i;
	long now;
	if (!rx_nwait) return;
	now = (long)time(0);
	for (i = 0; i < RX_MAXWAIT; i++) {
		rx_wait *w = &rx_waits[i];
		if (!w->used) continue;
		if (!w->s->used || w->s->child_gone) rx_done(w, RXS_RC_ERROR, 0);
		else if (w->deadline && now >= w->deadline) rx_done(w, RXS_RC_WARN, 0);
	}
}

/* ---------------------------------------------------------------- */
/* the commands                                                        */
/* ---------------------------------------------------------------- */
static long rx_new(char *p, int in_window, RxsResult *res)
{
	char *w, dir[200] = "";
	int pk = -1, want_win = 0, have_pos = 0, x = 0, y = 0, ww = 0, hh = 0;
	win *wn = 0;
	GRECT at;
	char out[12];
	while ((w = rx_word(&p)) != 0) {
		if (rx_is(w, "SHELL")) { pk = rx_pk(rx_word(&p)); if (pk == -2) return RXS_RC_ERROR; }
		else if (rx_is(w, "DIR")) { char *d = rx_word(&p); if (d) snprintf(dir, sizeof dir, "%s", d); }
		else if (rx_is(w, "WINDOW") && in_window) { char *n = rx_word(&p); want_win = n ? atoi(n) : 0; }
		else if (rx_is(w, "POS") && !in_window) {
			char *a = rx_word(&p), *b = rx_word(&p), *c = rx_word(&p), *d = rx_word(&p);
			if (!a || !b) return RXS_RC_ERROR;
			x = atoi(a); y = atoi(b); ww = c ? atoi(c) : 0; hh = d ? atoi(d) : 0;
			have_pos = 1;
		} else return RXS_RC_ERROR;
	}
	if (pk < 0) pk = prog_from_cmdline ? P_OWN : pk_of_kind(shell_kind);
	if (in_window) {
		if (want_win) {
			if (want_win < 1 || want_win > MAXWIN || !wins[want_win - 1].used) return RXS_RC_ERROR;
			wn = &wins[want_win - 1];
		} else wn = top_win();
		if (!wn) in_window = 0;
	}
	if (!in_window) {
		at.g_x = x; at.g_y = y; at.g_w = ww; at.g_h = hh;
		wn = open_win(pk, have_pos ? &at : 0);
		if (!wn) return RXS_RC_ERROR;
	}
	newtab_pk = pk;
	snprintf(newtab_dir, sizeof newtab_dir, "%s", dir);
	if (add_tab(wn) < 0) {
		if (!in_window) close_window(wn);
		return RXS_RC_ERROR;
	}
	sprintf(out, "%d", rx_tab_id(wn->tab[wn->cur]));
	rxs_set_result(res, out, -1);
	return 0;
}

/* --- the look of a tab: FONT, COLOURS, PRESET --- */
static const char *const rx_font_names[] = { "SYSTEM", "SYS8", "6X8", "GDOS", "FILE" };
static const struct { const char *name; const unsigned short *pal; } rx_presets[] = {
	{ "STANDARD", 0 }, { "WB13", pal_wb13 }, { "WB20", pal_wb20 }, { "VMS", pal_vmsg },
	{ "AMBER", pal_amber }, { "PAPER", pal_paper }, { "SOLAR", pal_solar },
	{ "MIDNIGHT", pal_midnight }, { "PHOSPHOR", pal_phosphor }, { "OCEAN", pal_ocean },
};
#define RX_NPRESETS ((int)(sizeof rx_presets / sizeof rx_presets[0]))

/* the window showing s, or 0 when another tab is in front of it */
static win *rx_shown(session *s) { return s->win && is_visible(s) ? s->win : 0; }

/* "SYSTEM 8 16": the font the tab draws with (after any fall back, as a
 * GDOS font that isn't there gives the system font) and its cell size;
 * a GDOS font also gives its id and size: "GDOS 8 16 14 10" */
static void rx_font_result(session *s, RxsResult *res)
{
	char b[64];
	use_font(s->font_mode, s->gdos_id, s->gdos_pt);
	if (font_mode == FONT_GDOS) sprintf(b, "GDOS %d %d %d %d", cell_w, cell_h, gdos_id, gdos_pt);
	else sprintf(b, "%s %d %d", rx_font_names[font_mode], cell_w, cell_h);
	use_win(top_win());
	rxs_set_result(res, b, -1);
}

static long rx_font(session *s, char *p, RxsResult *res)
{
	char *w = rx_word(&p);
	int m;
	win *tw;
	if (!w) { rx_font_result(s, res); return 0; }
	for (m = 0; m < 5; m++) if (rx_is(w, rx_font_names[m])) break;
	if (rx_is(w, "SYSTEM8") || rx_is(w, "8X8")) m = FONT_SYS8;
	if (m == 5) return RXS_RC_ERROR;
	if (m == FONT_FILE && !ff_loaded) return RXS_RC_ERROR;
	if (m == FONT_GDOS) {
		char *id = rx_word(&p), *pt = rx_word(&p);
		load_gdos_fonts();
		if (!id || !nfonts || font_index((short)atoi(id)) < 0) return RXS_RC_ERROR;
		s->gdos_id = (short)atoi(id);
		s->gdos_pt = (short)(pt ? atoi(pt) : 10);
		if (s->gdos_pt < 4 || s->gdos_pt > 99) return RXS_RC_ERROR;
	}
	s->font_mode = (short)m;
	s->own_font = 1;
	req_fm = -99;
	if ((tw = rx_shown(s)) != 0) { use_win(tw); reshape_win(tw); }
	use_win(top_win());
	update_menu_checks();
	rx_font_result(s, res);
	return 0;
}

/* FONTS: the GDOS fonts there are, "id name;id name..." (empty: none) */
static long rx_fonts(RxsResult *res)
{
	char *o, *q;
	int i;
	load_gdos_fonts();
	o = q = malloc(nfonts * 40 + 1);
	if (!o) return RXS_RC_ERROR;
	*q = 0;
	for (i = 0; i < nfonts; i++) q += sprintf(q, "%s%d %s", i ? ";" : "", font_ids[i], font_names[i]);
	rxs_set_result(res, o, -1);
	free(o);
	return 0;
}

static void rx_colours_result(session *s, RxsResult *res)
{
	char b[40];
	if (!s->mcol) strcpy(b, "OFF");
	else sprintf(b, "ON %03X %03X %03X %03X", s->pal[0] & 0xfff, s->pal[1] & 0xfff, s->pal[2] & 0xfff, s->pal[3] & 0xfff);
	rxs_set_result(res, b, -1);
}

/* the tab's own colours off: back to the desktop's */
static void rx_colours_off(session *s)
{
	win *tw = rx_shown(s);
	s->mcol = 0;
	s->own_look = 1;
	if (tw) {
		tw->meagre = 0;
		if (tw == pal_win) { pal_win = 0; meagre_palette(0); }
		redraw_all(tw);
	}
	update_palette();
	update_menu_checks();
}

static int rx_hex(const char *w, unsigned short *v)
{
	char *e;
	unsigned long n;
	if (!w) return 0;
	if (*w == '$') w++;
	n = strtoul(w, &e, 16);
	if (*e || e == w || n > 0xfff) return 0;
	*v = (unsigned short)n;
	return 1;
}

/* COLOURS tab [ON|OFF|bg text - cursor]: the tab's own colours ($RGB, 0-F a gun) */
static long rx_colours(session *s, char *p, RxsResult *res)
{
	char *w = rx_word(&p);
	unsigned short np[4];
	int i;
	if (w && n_colours < 4) return RXS_RC_ERROR;           /* no palette for them */
	if (!w) ;
	else if (rx_is(w, "OFF")) rx_colours_off(s);
	else if (rx_is(w, "ON")) {
		/* the tab's own colours back: COLOURS OFF (and Shell colours off)
		 * keep them, as View > Shell colours does (its shell's standard
		 * ones until colours are chosen for it) */
		memcpy(np, s->pal, sizeof np);
		set_tab_colours(rx_shown(s), s, np);
	} else {
		for (i = 0; i < 4; i++, w = rx_word(&p)) if (!rx_hex(w, &np[i])) return RXS_RC_ERROR;
		if (w) return RXS_RC_ERROR;
		set_tab_colours(rx_shown(s), s, np);
	}
	rx_colours_result(s, res);
	return 0;
}

/* PRESET tab name: one of the colour dialog's ready-made sets (STANDARD:
 * the shell's own); PRESETS: their names */
static long rx_preset(session *s, char *p, RxsResult *res)
{
	char *w = rx_word(&p);
	int i;
	if (n_colours < 4) return RXS_RC_ERROR;
	for (i = 0; i < RX_NPRESETS; i++) if (rx_is(w, rx_presets[i].name)) break;
	if (i == RX_NPRESETS) return RXS_RC_ERROR;
	set_tab_colours(rx_shown(s), s, rx_presets[i].pal ? rx_presets[i].pal : prof[s->pk].pal);
	rx_colours_result(s, res);
	return 0;
}

static long rx_command(void *user, char *line, RxsResult *res)
{
	char *p = line, *cmd = rx_word(&p), *w;
	session *s = 0;
	int i;
	(void)user;
	if (!cmd) return RXS_RC_WARN;
	for (i = 0; cmd[i]; i++) cmd[i] = (char)toupper((unsigned char)cmd[i]);

	if (!strcmp(cmd, "VERSION")) { rxs_set_result(res, "MShell " MSH_VERSION, -1); return 0; }
	if (!strcmp(cmd, "QUIT")) { rx_quit = 1; return 0; }
	if (!strcmp(cmd, "TABS")) {
		char *o = malloc(MAXSESS * 260L + 1), *q;
		int k;
		if (!o) return RXS_RC_ERROR;
		q = o;
		*q = 0;
		for (k = 0; k < MAXWIN; k++) {
			if (!wins[k].used) continue;
			for (i = 0; i < wins[k].ntabs; i++) {
				session *t = wins[k].tab[i];
				q += sprintf(q, "%s%d %d %s %s", q == o ? "" : ";", rx_tab_id(t), k + 1,
				             pk_name[t->pk], t->b->cwd[0] ? t->b->cwd : "?");
			}
		}
		rxs_set_result(res, o, -1);
		free(o);
		return 0;
	}
	if (!strcmp(cmd, "STATS")) {
		/* MShell's own share of the time, for STRESS.REX: averages and
		 * worst cases in milliseconds since the last STATS RESET */
		char b[300];
		w = rx_word(&p);
		if (w && rx_is(w, "RESET")) {
			st_redraw_sum = st_redraw_n = st_redraw_max = 0;
			st_pass_sum = st_pass_n = st_pass_max = st_bytes = 0;
			st_sel_sum = st_sel_n = 0;
			st_wait_sum = st_bar_sum = st_rects = st_rows = 0;
			return 0;
		}
		sprintf(b, "select %ld redraw %ld redrawmax %ld redraws %ld pass %ld passmax %ld passes %ld bytes %ld",
		        st_sel_n ? st_sel_sum * 5 / st_sel_n : 0L,
		        st_redraw_n ? st_redraw_sum * 5 / st_redraw_n : 0L, st_redraw_max * 5, st_redraw_n,
		        st_pass_n ? st_pass_sum * 5 / st_pass_n : 0L, st_pass_max * 5, st_pass_n, st_bytes);
		/* inside a redraw (averages): waiting for the screen, the tab bar,
		 * visible pieces of the window, rows drawn */
		sprintf(b + strlen(b), " wait %ld tabbar %ld rects %ld rows %ld",
		        st_redraw_n ? st_wait_sum * 5 / st_redraw_n : 0L, st_redraw_n ? st_bar_sum * 5 / st_redraw_n : 0L,
		        st_redraw_n ? st_rects / st_redraw_n : 0L, st_redraw_n ? st_rows / st_redraw_n : 0L);
		rxs_set_result(res, b, -1);
		return 0;
	}
	if (!strcmp(cmd, "LASTMENU")) {              /* the last popup: opened at, first line, chosen, mouse at */
		char b[64];
		sprintf(b, "%d %d %d %d %d %d", lm_x, lm_y, lm_first, lm_choice, lm_cx, lm_cy);
		rxs_set_result(res, b, -1);
		return 0;
	}
	if (!strcmp(cmd, "BOOST")) {                 /* the priority boost: n to set it */
		char b[12];
		w = rx_word(&p);
		if (w) {
			if (!isdigit((unsigned char)*w)) return RXS_RC_ERROR;
			set_boost(atoi(w));
		}
		if (!pri_ok) return RXS_RC_WARN;         /* no priorities here (MagiC, TOS) */
		sprintf(b, "%d", pri_done);
		rxs_set_result(res, b, -1);
		return 0;
	}
	if (!strcmp(cmd, "FONTS")) return rx_fonts(res);
	if (!strcmp(cmd, "PRESETS")) {
		char b[120]; int i;
		for (b[0] = 0, i = 0; i < RX_NPRESETS; i++) sprintf(b + strlen(b), "%s%s", i ? " " : "", rx_presets[i].name);
		rxs_set_result(res, b, -1);
		return 0;
	}
	if (!strcmp(cmd, "NEWWINDOW")) return rx_new(p, 0, res);
	if (!strcmp(cmd, "NEWTAB")) return rx_new(p, 1, res);
	if (!strcmp(cmd, "OPENSESSION") || !strcmp(cmd, "SAVESESSION")) {
		char path[300];
		w = rx_rest(&p);
		if (!*w) return RXS_RC_ERROR;
		rx_resolve_session(path, sizeof path, w);
		if (cmd[0] == 'O') return open_session_file(path) > 0 ? 0 : RXS_RC_ERROR;
		return save_session_file(path) >= 0 ? 0 : RXS_RC_ERROR;
	}

	/* the rest work on a tab */
	s = rx_session(rx_word(&p));
	if (!s) return RXS_RC_ERROR;

	if (!strcmp(cmd, "SELECT")) {
		win *wn = s->win;
		if (!wn) return RXS_RC_ERROR;
		long t0 = hz200();
		switch_tab(wn, rx_tab_index(s));
		wind_set(wn->wh, WF_TOP, 0, 0, 0, 0);
		update_palette();
		st_sel_sum += hz200() - t0; st_sel_n++;
		return 0;
	}
	if (!strcmp(cmd, "CLOSE")) {
		if (!s->win) return RXS_RC_ERROR;
		close_tab(s->win, rx_tab_index(s));
		return 0;
	}
	if (!strcmp(cmd, "FONT")) return rx_font(s, p, res);
	if (!strcmp(cmd, "COLOURS") || !strcmp(cmd, "COLORS")) return rx_colours(s, p, res);
	if (!strcmp(cmd, "PRESET")) return rx_preset(s, p, res);
	if (!strcmp(cmd, "GETCWD")) { rxs_set_result(res, s->b->cwd, -1); return 0; }
	if (!strcmp(cmd, "TABAT")) {                 /* for scripts that click: the tab's middle */
		win *w = s->win;
		GRECT text, work;
		short cw, ch, d, x, y;
		char b[40];
		int i, tw;
		if (!w) return RXS_RC_ERROR;
		for (i = 0; i < w->ntabs && w->tab[i] != s; i++) ;
		get_work(w, &work);
		text_area(w, &text);
		graf_handle(&cw, &ch, &d, &d);
		if (w->ntabs > 1 && text.g_y > work.g_y) {
			tw = work.g_w / w->ntabs;
			if (tw > TAB_MAXC * tab_cw) tw = TAB_MAXC * tab_cw;
			x = (short)(work.g_x + i * tw + tw / 2);
			y = (short)(work.g_y + (text.g_y - work.g_y) / 2);
		} else {                                 /* no tab bar: the text */
			x = (short)(text.g_x + text.g_w / 2);
			y = (short)(text.g_y + text.g_h / 2);
		}
		sprintf(b, "%d %d %d", x, y, ch);
		rxs_set_result(res, b, -1);
		return 0;
	}
	if (!strcmp(cmd, "JOBS")) {                  /* the job list the shell last reported */
		char j[sizeof s->b->jobs];
		int k;
		if (!s->b->jobs_known) return RXS_RC_WARN;  /* a shell that doesn't report them */
		for (k = 0; s->b->jobs[k]; k++) j[k] = s->b->jobs[k] == '\036' ? '\n' : s->b->jobs[k];
		j[k] = 0;
		rxs_set_result(res, j, -1);
		return 0;
	}
	if (!strcmp(cmd, "STATUS")) {
		char b[24];
		if (s->child_gone) strcpy(b, "ended");
		else if (s->at_prompt) sprintf(b, "prompt %d", s->last_status);
		else strcpy(b, "busy");
		rxs_set_result(res, b, -1);
		return 0;
	}
	if (s->child_gone && strcmp(cmd, "GETTEXT")) return RXS_RC_ERROR;
	if (!strcmp(cmd, "SEND")) {
		char buf[512];
		long n = rx_unescape(rx_rest(&p), buf, sizeof buf);
		if (s->pk == P_ASH) for (i = 0; i < n; i++) rx_send_key(s, (unsigned char)buf[i]);   /* the pause */
		else if (!s->tty_mode && !s->raw_keys) { for (i = 0; i < n; i++) cooked_key(s, (unsigned char)buf[i]); refresh(s); }
		else send_bytes(s, buf, n);
		return 0;
	}
	if (!strcmp(cmd, "SENDKEY")) {
		static const struct { const char *name, *seq; } keys[] = {
			{ "RETURN", "\r" }, { "ENTER", "\r" }, { "TAB", "\t" }, { "ESC", "\033" },
			{ "BACKSPACE", "\b" }, { "DELETE", "\177" }, { "UP", "\033A" }, { "DOWN", "\033B" },
			{ "RIGHT", "\033C" }, { "LEFT", "\033D" }, { "HOME", "\033H" }, { 0, 0 }
		};
		w = rx_word(&p);
		if (!w) return RXS_RC_ERROR;
		if (w[0] == '^' && w[1] && !w[2]) { rx_send_key(s, toupper((unsigned char)w[1]) & 31); return 0; }
		if (!strncasecmp(w, "CTRL-", 5) && w[5] && !w[6]) { rx_send_key(s, toupper((unsigned char)w[5]) & 31); return 0; }
		for (i = 0; keys[i].name; i++)
			if (!strcasecmp(w, keys[i].name)) {
				if (keys[i].seq[1]) send_bytes(s, keys[i].seq, strlen(keys[i].seq));
				else rx_send_key(s, keys[i].seq[0]);
				return 0;
			}
		return RXS_RC_ERROR;
	}
	if (!strcmp(cmd, "RUN") || !strcmp(cmd, "WAITFOR")) {
		char text[300], *t;
		long timeout = cmd[0] == 'R' ? 0 : 60;
		int run = cmd[0] == 'R';
		/* the text, then an optional TIMEOUT s at the end */
		t = rx_rest(&p);
		{
			char *k = t + strlen(t);
			while (k > t && k[-1] != ' ') k--;
			if (k > t && isdigit((unsigned char)*k)) {
				char *k2 = k - 1;
				while (k2 > t && k2[-1] == ' ') k2--;
				if (k2 - t >= 7 && !strncasecmp(k2 - 7, "TIMEOUT", 7) && (k2 - 7 == t || k2[-8] == ' ')) {
					timeout = atol(k);
					k2 -= 7;
					while (k2 > t && k2[-1] == ' ') k2--;
					*k2 = 0;
				}
			}
			/* quotes round the text itself */
			{
				size_t l = strlen(t);
				if (l >= 2 && (*t == '"' || *t == '\'') && t[l - 1] == *t) { t[l - 1] = 0; t++; }
			}
		}
		if (!*t) return RXS_RC_ERROR;
		if (run) {
			long n;
			if (!s->at_prompt) return RXS_RC_WARN;        /* busy: not at its prompt */
			n = rx_unescape(t, text, sizeof text - 1);
			text[n++] = '\r';
			if (!rx_add_wait(s, 1, 0, timeout, res)) return RXS_RC_WARN;
			send_bytes(s, text, n);
			return RXS_DEFERRED;
		}
		rx_unescape(t, text, sizeof text);
		if (!rx_add_wait(s, 0, text, timeout, res)) return RXS_RC_WARN;
		return RXS_DEFERRED;
	}
	if (!strcmp(cmd, "GETTEXT")) {
		int lines = s->rows, first, r;
		char *o, *q;
		while ((w = rx_word(&p)) != 0)
			if (rx_is(w, "LINES")) { char *n = rx_word(&p); if (n) lines = atoi(n); }
		if (lines < 1) lines = 1;
		if (lines > s->filled) lines = s->filled;
		/* the lines up to the cursor's (blank lines below it left out) */
		first = s->cy + 1 - lines;
		o = malloc((long)lines * (width + 1) + 1);
		if (!o) return RXS_RC_ERROR;
		q = o;
		for (r = first; r <= s->cy; r++) {
			const unsigned char *c = line_ch(s, r);
			int len = s->cols;
			while (len > 0 && c[len - 1] == ' ') len--;
			memcpy(q, c, len);
			q += len;
			if (r < s->cy) *q++ = '\n';
		}
		*q = 0;
		rxs_set_result(res, o, q - o);
		free(o);
		return 0;
	}
	if (!strcmp(cmd, "CLEAR")) {
		clear_scrollback(s);
		if (s->at_prompt) send_bytes(s, "\014", 1);    /* ^L: the shell clears and shows its prompt */
		else { term_puts(s, "\033E"); refresh(s); }
		return 0;
	}
	if (!strcmp(cmd, "INVERSE")) {
		w = rx_word(&p);
		if (!w || rx_is(w, "TOGGLE")) set_tab_inverse(s, !s->inverse);
		else if (rx_is(w, "ON")) set_tab_inverse(s, 1);
		else if (rx_is(w, "OFF")) set_tab_inverse(s, 0);
		else return RXS_RC_ERROR;
		return 0;
	}

	return RXS_RC_FATAL;
}

/* the port goes when MShell ends (scripts still waiting are answered) */
static void rx_close_port(void)
{
	int i;
	for (i = 0; i < RX_MAXWAIT; i++) if (rx_waits[i].used) rx_done(&rx_waits[i], RXS_RC_ERROR, 0);
	rxs_close(rx_port);
	rx_port = 0;
}
