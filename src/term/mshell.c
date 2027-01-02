/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * MSHELL.PRG (MultiShell; was MSTERM.PRG) - GEM console windows for MultiTOS / MiNT
 *
 *  - several windows, each with several tabs; every tab runs its own shell
 *  - VT52 terminal emulation (the TOS/MiNT console standard), plus the
 *    xterm title sequence ESC ] 0 ; title BEL for tab/window titles
 *  - scroll-back with slider; system font (8x16 / 8x8) or built-in 6x8 font
 *  - mouse text selection, copy and paste through the GEM clipboard
 *  - normal or inverse colours
 *  - Environment dialog (PATH, HOME, MANPATH, PAGER, shell...) saved in
 *    MSHELL.INF next to the program
 *  - shells run on MiNT pseudo-tty pipes (U:\PIPE\MSHELL.n), so the kernel
 *    provides line discipline, ^C/^Z signals and window size; falls back
 *    to plain pipes with local line editing if no pseudo-tty can be made.
 *
 * Build: m68k-atari-mint-gcc -O2 -o mshell.prg mshell.c font6x8.c -lgem
 *
 * Command line:
 *   -f s|8|6         start with system / system 8x8 / 6x8 font
 *   -s N             scroll-back lines per tab (default 500)
 *   -e prog [args]   run prog instead of the shell
 *
 * Environment: MSHELL=path overrides the shell to run.
 */

#include <gem.h>
#ifdef LIBCMINI
/* built with libcmini, the small C library (make: LIBCMINI=...), rather
 * than MiNTLib: the few POSIX pieces MShell uses, done here */
#include <mint/osbind.h>
#include <mint/mintbind.h>
#else
#include <osbind.h>
#include <mintbind.h>
#endif
#include <mint/basepage.h>          /* _base: MagiC pipe workaround */
#include "mshell_r.h"                /* resource numbers (tools/mkrsc.py) */
#include "../version.h"
#ifndef OF_HIDETREE
#define OF_HIDETREE 0x0080
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ctype.h>
#include <time.h>
#ifdef LIBCMINI
/* signals: the kernel's Psignal() (MiNT, MagiC) */
#define SIGHUP   1
#define SIGINT   2
#define SIGQUIT  3
#define SIGKILL  9
#define SIGPIPE 13
#define SIGTERM 15
#define SIGTSTP 18
#define SIGTTIN 21
#define SIGTTOU 22
#define SIGUSR1 29
#define SIGUSR2 30
#define SIG_IGN  1L
#define signal(sig, fn) Psignal((short)(sig), (long)(fn))
/* the terminal ioctls MShell makes on its pseudo-terminals (MiNT) */
#define TIOCGETP  (('T' << 8) | 0)
#define TIOCSWINSZ (('T' << 8) | 12)
struct winsize { short ws_row, ws_col, ws_xpixel, ws_ypixel; };
struct sgttyb { char sg_ispeed, sg_ospeed, sg_erase, sg_kill; short sg_flags; };
#else
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include "../cmds/faststat.h"        /* quick fstat()/stat()/time() on old kernels (MiNT 1.08) */
#endif

/* 32K of stack, not the C library's 64K: MShell's deepest calls use
 * a few K (the GEM AES and VDI run on their own stacks) */
long _stksize = 32768L;

/* GEMlib >= 0.43 names object flags/states OF_* / OS_*; older ones don't */
#ifndef SELECTABLE
#define SELECTABLE OF_SELECTABLE
#endif
/* AES 4.0 (MultiTOS) window messages */
#ifndef WM_UNTOPPED
#define WM_UNTOPPED 30
#endif
#ifndef WM_ONTOP
#define WM_ONTOP    31
#endif
#ifndef RBUTTON
#define RBUTTON    OF_RBUTTON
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
#ifndef SELECTED
#define SELECTED   OS_SELECTED
#endif
#ifndef DISABLED
#define DISABLED   OS_DISABLED
#endif
#ifndef OUTLINED
#define OUTLINED   OS_OUTLINED
#endif
#ifndef TOUCHEXIT
#define TOUCHEXIT  OF_TOUCHEXIT
#endif

extern const unsigned char font6x8[256][8];
extern char **environ;

#define APPNAME     "MShell"
#define TAB_MAXC    12              /* widest tab, in characters ("*12 MSHELL") */
#define SB_DEFAULT  500
#define MAXWIDTH    256
#define MAXWIN      8
#define MAXTAB      8
#define TAB_MINC    8               /* narrowest tab worth having, in characters ("*8 MSH") */
#define MAXSESS     (MAXWIN * MAXTAB)

#ifndef FA_SYSTEM
#define FA_SYSTEM   0x04
#endif
#ifndef F_SETFD
#define F_SETFD     2
#endif
#define PE_ASYNC    100

enum { FONT_SYS = 0, FONT_SYS8, FONT_6X8, FONT_GDOS, FONT_FILE };
#define MAXFONTS 128

/* ---------------------------------------------------------------- */
/* sessions (one shell + its screen) and windows (tabs of sessions)  */
/* ---------------------------------------------------------------- */
struct win;

/* a tab's buffers, allocated with it (not kept for all MAXSESS tabs) */
typedef struct sess_bufs {
	char osc[260];
	char cwd[200];                /* the shell's folder, as it last reported it (OSC 777;cwd) */
	char startdir[200];           /* where this tab's shell starts (a session's), or "" */
	char cooked[256];             /* pipe mode: the line being typed */
	char rx_recent[1024];         /* STREX: the last text, escapes left out (a ring) */
	char hold[256];               /* ASH: the line typed while output is held */
	char jobs[240];               /* MSH's job list (OSC 777;jobs): "id R|S command", RS between */
	int jobs_known;               /* the shell reports its jobs: the tab menu is on */
} sess_bufs;

typedef struct session {
	sess_bufs *b;                 /* its buffers (0 while the slot is free) */
	int used;
	struct win *win;
	char title[40];
	char fixed_title[40];         /* NEWSHELL "CON:.../title": kept, the shell's own not shown */
	char kind[12];                /* the shell: MSH, ASH or the own program's name */
	int pk;                       /* its settings: the profile of its shell (P_MSH ...) */
	int mcol;                     /* this tab shows its own colours: 0, or SID(it) */
	unsigned short pal[4];        /* those colours (background, text, -, cursor), $RGB:
	                                 the tab's own, from its shell's when it starts */
	int inverse;                  /* inverse colours: the tab's own setting */
	short font_mode, gdos_id, gdos_pt;   /* its font: the tab's own, from its shell's */
	int own_font;                 /* chosen for it (View menu): kept when its shell changes */
	int own_look;                 /* its colours (or Own colours on/off) were chosen for it:
	                                 kept when its shell starts again or changes */
	int activity;                 /* output while not the visible tab */

	/* text buffer: ring of sb_lines lines, each `width` cells wide */
	unsigned char *chars, *attrs; /* attrs: a reverse bit a cell   */
	unsigned char *dirty;         /* per screen row                 */
	int top_line;                 /* ring index of screen row 0     */
	long abs_top;                 /* absolute number of screen row 0 */
	int filled;                   /* valid lines, oldest..screen bottom */
	int rows, cols;
	int cx, cy, view;
	int rev, wrap, curs_on, sav_x, sav_y;
	int esc_state, esc_arg;
	int osc_len;
	int all_dirty, scrolled, drawn_cy, drawn_cx;

	/* the text area as it was last shown, copied from the screen when
	 * another tab was brought to the front: shown again by a copy back,
	 * not a redraw, if nothing has changed since (img_ok) */
	void *img;
	long img_size;
	short img_w, img_h, img_cy, img_cx;
	long img_sig;
	int img_ok, img_inv;           /* img_inv: 1s are the background (mono) */

	/* selection, in absolute line numbers */
	int sel_on;
	long sel_al, sel_bl;
	int sel_ac, sel_bc;

	/* child process */
	long master, to_child, from_child;
	int tty_mode;
	long child_pid;
	int child_gone;
	int cooked_len;
	int raw_keys;                 /* pipe mode: the shell edits, send keys raw */

	/* ASH: typing while a command runs holds its output back, as the
	 * AmigaDOS console does (a key pauses; Backspace, Ctrl-X or Return
	 * goes on).  The typed line is shown here and sent on Return. */
	int held;                     /* output held back: the typed line below */
	int hold_len;
	long hold_top;                /* where the typed line starts: abs_top, */
	int hold_cx, hold_cy;         /* cursor */
	int hold_esc;                 /* the escape state the output was in */

	/* paste in progress */
	char *paste_buf;
	long paste_len, paste_pos;

	/* STREX: the shell's state, and its recent output for WAITFOR */
	int at_prompt;                /* it reported its prompt (OSC 777;status) */
	int last_status;              /* the exit status it reported then */
	long rx_total;                /* bytes of text seen in all (for WAITFOR) */
	int rx_esc;                   /* skipping an escape sequence */
} session;

typedef struct win {
	int used;
	short wh;
	short kind;                    /* its gadgets */
	session *tab[MAXTAB];
	int ntabs, cur;
	short is_full;
	GRECT prev;
	char title[80];
	int last_slpos, last_slsize;
	long geom_until;                 /* a new size: the AES's WM_REDRAW draws it, or refresh() after this time */
	int meagre;                    /* draws with a profile's own colours (profile + 1), or 0 */
	short lay_fm, lay_gid, lay_gpt;   /* the font it was laid out for (a tab's) */
	short glass[3];                /* what see_through() has told the AES */
} win;

static session sess[MAXSESS];
#define SID(s) ((int)((s) - sess) + 1)   /* a tab's number: its colours' key (w->meagre) */
static win wins[MAXWIN];
static int pipe_counter;

/* ---------------------------------------------------------------- */
/* GEM state                                                         */
/* ---------------------------------------------------------------- */
static short ap_id, vdih;
static short desk_x, desk_y, desk_w, desk_h;
static short char_h_aes;
static short cell_w = 8, cell_h = 16, font_mode = FONT_SYS;
static short tab_h = 14, tab_ch = 8, tab_cw = 8;    /* tab bar metrics */
static short sys_h_big = 13;
static short wkind = NAME | CLOSER | FULLER | MOVER | SIZER |
                           UPARROW | DNARROW | VSLIDE;
static int sb_lines = SB_DEFAULT;
static int width;                 /* cells per stored line */
static int max_rows;
static unsigned short *rowbm;     /* 1-plane bitmap for one text row */
static int rowbm_words;
#define RB_ROWS 32                /* rows of rowbm (bitmap fonts up to 16, doubled) */

/* a bitmap font loaded from a file (View > MeagRE font...): an MeagRE
 * diskfont such as FONTS:topaz/8, or a raw 8x8 / 8x16 font dump */
static unsigned short ff_rows[256][16];  /* glyph rows, leftmost pixel = bit 15 */
static int ff_w, ff_h;                    /* cell size in font pixels */
static int ff_loaded, ff_dbl;             /* ff_dbl: each row drawn twice */
static int ff_dbl_pref = -1;              /* MEAGREFONTDOUBLE: -1 auto, 0, 1 */
static char ff_path[256], ff_name[40];
static short pix_w = 1, pix_h = 1;        /* pixel size in microns (aspect) */

/* colours: normal = black (1) on white (0); inverse swaps them */
static int inverse;
static short fgc = 1, bgc = 0;

/* MeagRE colours.  The Workbench 1.3 Shell window is white text on
 * blue with an orange cursor; the default palette entries are the
 * MeagRE's 12-bit $RGB values (0-15 per gun): colour 0 $05A blue,
 * 1 $FFF white, 2 $002 black (dark blue), 3 $F80 orange.  They can be
 * changed in View > MeagRE colours..., and each window can use them or
 * not.  The hardware palette is shared by the whole screen and no AES
 * switches it per window, so MShell does: the MeagRE colours are in the
 * palette only while a window that uses them is the active (topped)
 * one, and that window alone is drawn with them. */
static unsigned short pal12[4] = { 0x05A, 0xFFF, 0x002, 0xF80 };
static const unsigned short pal_wb13[4] = { 0x05A, 0xFFF, 0x002, 0xF80 };
static const unsigned short pal_wb20[4] = { 0xAAA, 0x000, 0xFFF, 0x68B };
static int n_colours = 2;         /* pens the screen has */
static short meagre_base;          /* first of the 4 pens used */
static short saved_rgb[4][3];
static int pal_applied;           /* the MeagRE colours are in the palette now */
static int direct_colour;         /* high/true colour: no palette behind the pixels */
static short scr_planes, scr_lut;   /* from vq_extnd, for the debug log */
static struct win *pal_win;       /* the active window that uses them */
static int draw_meagre;            /* drawing with a tab's own coloured pens:
                                    * the cursor is a coloured block */

static short cur_pen = 1;         /* cursor colour (0: XOR) */
/* GDOS fonts */
static int gdos_ok, n_sysfonts = 1, fonts_loaded, nfonts;
static short font_ids[MAXFONTS];
static char font_names[MAXFONTS][34];
static short gdos_id = 1, gdos_pt = 10;
static short req_fm = -99, req_gid, req_gpt;   /* the font asked for last (use_font) */
static void use_font(short fm, short gid, short gpt);
static int prop_font;             /* proportional: draw char by char */
static unsigned char adv[256];    /* advance widths of the GDOS font */
/* MiNT: MShell runs this much nicer than its shells' programs (BOOST= in
 * MSHELL.INF, 0 to 10; 0 off): switching tabs, typing and drawing stay
 * quick while a job keeps the CPU busy.  The shells get the normal
 * priority back as they start.  Not under MagiC (no Prenice there). */
static int pri_boost = 2, pri_done, pri_ok = -1, pri_last = 2;
static int nice_first;              /* our nice value as we started */
static int nice_now(short pid) { return -(short)Prenice(pid, 0); }
/* STREX's STATS: where MShell's own time goes (200 Hz ticks), for STRESS.REX */
static long st_redraw_sum, st_redraw_n, st_redraw_max;
static long st_pass_sum, st_pass_n, st_pass_max, st_bytes;
static long st_sel_sum, st_sel_n;
static long dclick_ticks = 60;
static int look_gen;                /* settings changed: every tab's picture is old */
static long img_total;              /* memory of the tabs' pictures */
static int tab_pictures;            /* PICTURES=1 in MSHELL.INF: tabs shown again from a picture
                                     * (off by default for now: still being tried) */
/* a press seen while drawing: the AES keeps no clicks made while we
 * aren't waiting for events, so redraws watch the button themselves */
#define PEND_MAX 4
static short pend_n, pend_x[PEND_MAX], pend_y[PEND_MAX], seen_up;
static short pend_held;             /* the press held now is the last of them */
static short pend_ox[PEND_MAX], pend_oy[PEND_MAX], pend_wh[PEND_MAX];   /* where its window was */
static short pend_sure[PEND_MAX];  /* it began in there: 0 if nobody saw that */
static int replaying;               /* such a press: the button went up long ago */
static long hz200(void);
static int press_inside(short x, short y, short *wh, short *ox, short *oy);
static int pend_moved(int k);
static win *top_win(void);
static void watch_button(void)
{
	static long last, up_at = -1000;
	static short up_x, up_y;                  /* where the mouse was before the press */
	short x, y, b, k, h;
	long t = hz200();
	/* at most every 20 ms: an AES call, dear under MultiTOS, and a click
	 * lasts longer than that */
	if (t - last < 4 && t >= last) return;
	last = t;
	graf_mkstate(&x, &y, &b, &k);
	if (!(b & 1)) { seen_up = 1; up_x = x; up_y = y; up_at = t; }
	else if (seen_up) {                       /* a new press: kept, in order */
		seen_up = 0;
		pend_held = 0;
		/* only if it began inside one of our windows: the title bar is the
		 * AES's.  The press that drags the window was taken for one on a
		 * tab, as the mouse is on the tab bar while the window follows it.
		 * Not looked for 50 ms (a row can take longer on a busy ST), or
		 * the mouse was quick: nobody knows where it began, and it only
		 * counts if the window is still there later (see pend_moved) */
		int sure = t - up_at <= 10 && x - up_x < 12 && up_x - x < 12 && y - up_y < 12 && up_y - y < 12;
		/* and only while we are the active program: another one's popup may
		 * lie over our window, and a click in that is not for us */
		if (pend_n < PEND_MAX && top_win() && (!sure || press_inside(up_x, up_y, &h, &h, &h)) &&
		    press_inside(x, y, &pend_wh[pend_n], &pend_ox[pend_n], &pend_oy[pend_n])) {
			pend_sure[pend_n] = sure;
			pend_x[pend_n] = x; pend_y[pend_n] = y; pend_n++;
			pend_held = 1;
		}
	}
}
      /* a double click: within this (200 Hz ticks) */
static long st_wait_sum, st_bar_sum, st_rects, st_rows;   /* inside redraws */
#ifdef __LP64__                         /* in the Mac's own code: SpIDE's tos.h and port.h know how */
static long hz200_read(void) { return TICKS200; }
#else
static long hz200_read(void) { return *(volatile long *)0x4baL; }
#endif
static long hz200(void) { return Supexec(hz200_read); }    /* the 200 Hz timer */
static void set_boost(int n);
static int use_pty = 1;           /* 0: plain pipes (PTY=0, -p, Shift at start, MagiC) */
static int on_magic;              /* MagiC: no pseudo-terminals, so always pipes */

static long cookie_id, cookie_val;
static long find_cookie_super(void)
{
#ifdef __LP64__
	return Getcookie(cookie_id, &cookie_val) == C_FOUND;
#else
	long *jar = *(long **)0x5a0L;
	if (!jar) return 0;
	for (; jar[0]; jar += 2) if (jar[0] == cookie_id) { cookie_val = jar[1]; return 1; }
	return 0;
#endif
}

/* MagiC (the "MagX" cookie) has no pseudo-TTYs: Fcreate() of a pipe
 * with the pseudo-TTY attribute just makes a two-way pipe, with no
 * terminal behind it (MagiC 6 documentation, PIPES.TXT) */
static int detect_magic(void)
{
	cookie_id = 0x4D616758L;              /* 'MagX' */
	return Supexec(find_cookie_super) != 0;
}
/* MagiC keeps no CPU times: MCPU.PRG (next to MSHELL.PRG) counts them for
 * ps, top and TaskMan.  If it isn't there yet (from the AUTO folder),
 * start it quietly; it stays resident. */
static char app_dir[256];
static void start_mcpu(void)
{
	char path[300];
	static char tail[] = "\002-q";
	cookie_id = 0x4D435055L;              /* 'MCPU' */
	if (Supexec(find_cookie_super)) return;
	sprintf(path, "%sMCPU.PRG", app_dir);
	if (Fattrib(path, 0, 0) < 0) return;
	Pexec(0, path, tail, 0L);
}

/* the shell to run: MSH.TTP (bash-like), ASH.TTP (MeagRE shell, next to
 * MSHELL.PRG) or the program in the "Own shell" setting */
enum { SH_MSH, SH_ASH, SH_OWN, SH_VSH, SH_CPM, SH_DOS };
static int shell_kind = SH_MSH;
static int vcon;                    /* -v: a window without a frame, as large as the screen below the menu bar */
static int vcon_over;               /* its shell has ended */
static int no_session;              /* the shell was named: not DEFAULT.MSS */
static int ash_unix;                /* ASH: Unix commands on its path too */
static win *pending_newtab;       /* a shell asked for a new tab (NEWSHELL) */
static int newtab_pk = -1;        /* ... of its own kind: the next tab's profile */
static session *pending_newwin;   /* a shell asked for a new window (NEWSHELL, NEWCLI) */
static char newwin_spec[160];     /* ... placed so: x/y/width/height/title, as CON: */
static char newtab_dir[200];      /* the next tab's start folder (opening a session) */
static struct session *inv_sess;  /* a shell asked for inverse colours (the inverse command) */
static int inv_val;                /* 0 off, 1 on, 2 toggle */

/* settings (see the Environment dialog) */
enum { S_PATH, S_HOME, S_MANPATH, S_PAGER, S_SHELL, S_STARTDIR, S_EXTRA, S_COUNT };
#define SLEN 64
static char settings[S_COUNT][SLEN + 1];
static char inf_path[300];
static char prog[256], prog_args[128];
static int prog_from_cmdline;

/* Settings per shell.  Each shell (MSH, ASH, VSH, an own shell) has its
 * own font, colours, inverse setting and environment: its
 * "profile".  The globals above (font_mode, cell_w, inverse, settings
 * ...) hold the profile loaded last; load_prof() puts another
 * one there, and use_win() the one of a window's visible tab before the
 * window is drawn or measured.  A window takes the font of the tab it
 * shows, so it can change size when another shell's tab comes up. */
enum { P_MSH, P_ASH, P_VSH, P_CPM, P_DOS, P_OWN, NPROF };
static const char *prof_tag[NPROF] = { "", "ASH.", "VSH.", "CPM.", "DOS.", "OWN." };
typedef struct {
	short font_mode, gdos_id, gdos_pt;
	int inverse;
	int cols;                      /* own colours (MeagRE look, VMS green) for new tabs */
	unsigned short pal[4];         /* those colours, 12-bit $RGB: background, text, -, cursor */
	char set[S_COUNT][SLEN + 1];   /* the environment */
} profile;
static profile prof[NPROF];
static int cur_pk = -1;            /* the profile in the globals */

static int pk_of_kind(int sk)
{
	return sk == SH_ASH ? P_ASH : sk == SH_VSH ? P_VSH : sk == SH_CPM ? P_CPM : sk == SH_DOS ? P_DOS : sk == SH_OWN ? P_OWN : P_MSH;
}

static void quit(void);
static void refresh(session *s);
static void use_colours(struct win *w);
static void use_win(struct win *w);
static void apply_settings_for(int k);

/* ---------------------------------------------------------------- */
/* resources: MSHELL.RSC, or MSHELLDE/FR/IT/ES.RSC for the language    */
/* ---------------------------------------------------------------- */
static OBJECT *menu, *cdlg, *dlg, *fdlg, *adlg;
static int narrow;                 /* a screen under 640 pixels wide: the 40-column dialogs */
static char lang[4];               /* LANG= in MSHELL.INF: en, de, fr, it, es */

/* a free string from the resource (alerts and texts) */
static const char *fstr(int n)
{
	char **pp = 0;
	if (!rsrc_gaddr(R_FRSTR, n, &pp) || !pp || !*pp) return "";
	return *pp;
}

static short alert(short def, int n) { return form_alert(def, (char *)fstr(n)); }

/* the language: LANG= in MSHELL.INF, else the _AKP cookie, else English */
static const char *rsc_suffix(void)
{
	static const char *const by_akp[] = {
		"", "DE", "FR", "", "ES", "IT", "", "FR", "DE"   /* US UK SE CH-F CH-D */
	};
	if (lang[0]) {
		if (!strcasecmp(lang, "de")) return "DE";
		if (!strcasecmp(lang, "fr")) return "FR";
		if (!strcasecmp(lang, "it")) return "IT";
		if (!strcasecmp(lang, "es")) return "ES";
		return "";
	}
	cookie_id = 0x5F414B50L;              /* '_AKP': bits 8-15 = language */
	if (Supexec(find_cookie_super)) {
		int l = (int)((cookie_val >> 8) & 0xff);
		if (l >= 0 && l < (int)(sizeof by_akp / sizeof by_akp[0])) return by_akp[l];
	}
	return "";
}

static int load_rsc(void)
{
	char path[300];
	const char *suf = rsc_suffix();
	int ok = 0;
	if (*suf) {
		sprintf(path, "%sMSHELL%s.RSC", app_dir, suf);
		ok = rsrc_load(path) != 0;
	}
	if (!ok) {
		sprintf(path, "%sMSHELL.RSC", app_dir);
		ok = rsrc_load(path) != 0;
	}
	if (!ok) ok = rsrc_load("MSHELL.RSC") != 0;
	if (!ok) {
		form_alert(1, "[3][ MSHELL.RSC is missing. | It belongs next to | MSHELL.PRG. ][ Quit ]");
		return -1;
	}
	/* a screen narrower than 640 pixels (ST low resolution): the dialogs
	 * laid out for 40 columns (same objects, so the same numbers) */
	narrow = desk_x + desk_w < 640;
	rsrc_gaddr(R_TREE, TR_MENU, &menu);
	rsrc_gaddr(R_TREE, narrow ? TR_ENVN : TR_ENV, &dlg);
	rsrc_gaddr(R_TREE, narrow ? TR_COLOURN : TR_COLOUR, &cdlg);
	rsrc_gaddr(R_TREE, narrow ? TR_FONTN : TR_FONT, &fdlg);
	rsrc_gaddr(R_TREE, narrow ? TR_ABOUTN : TR_ABOUT, &adlg);
	menu[M_ROOT].ob_width = menu[M_BAR].ob_width = menu[M_SCREEN].ob_width =
		desk_x + desk_w;
	{
		/* the drop-downs on the screen (laid out for 640 pixels) */
		static const short drops[] = { D_DESK, D_FILE, D_EDIT, D_VIEW };
		int i;
		short sw = desk_x + desk_w;
		for (i = 0; i < 4; i++) {
			OBJECT *d = &menu[drops[i]];
			if (d->ob_x + d->ob_width > sw - 2) d->ob_x = sw - 2 - d->ob_width;
			if (d->ob_x < 0) d->ob_x = 0;
		}
	}
	return 0;
}

/* ---------------------------------------------------------------- */
/* small helpers                                                     */
/* ---------------------------------------------------------------- */
static int rect_isect(const GRECT *a, GRECT *b)
{
	short x1 = a->g_x > b->g_x ? a->g_x : b->g_x;
	short y1 = a->g_y > b->g_y ? a->g_y : b->g_y;
	short x2 = (a->g_x + a->g_w < b->g_x + b->g_w) ? a->g_x + a->g_w : b->g_x + b->g_w;
	short y2 = (a->g_y + a->g_h < b->g_y + b->g_h) ? a->g_y + a->g_h : b->g_y + b->g_h;
	b->g_x = x1; b->g_y = y1; b->g_w = x2 - x1; b->g_h = y2 - y1;
	return b->g_w > 0 && b->g_h > 0;
}

static win *find_win(short handle)
{
	int i;
	for (i = 0; i < MAXWIN; i++) if (wins[i].used && wins[i].wh == handle) return &wins[i];
	return 0;
}

static win *top_win(void)
{
	short top, d;
	wind_get(0, WF_TOP, &top, &d, &d, &d);
	return find_win(top);
}

static session *cur_sess(win *w) { return w && w->ntabs ? w->tab[w->cur] : 0; }
static int is_visible(session *s) { return s->win && s->win->tab[s->win->cur] == s; }
static int win_tabh(win *w) { return w->ntabs > 1 ? tab_h : 0; }

static void get_work(win *w, GRECT *r)
{
	wind_get(w->wh, WF_WORKXYWH, &r->g_x, &r->g_y, &r->g_w, &r->g_h);
}

/* the text part of the work area (below the tab bar) */
static void text_area(win *w, GRECT *r)
{
	int th = win_tabh(w);
	get_work(w, r);
	r->g_y += th;
	r->g_h -= th;
}

/* ---------------------------------------------------------------- */
/* text buffer                                                       */
/* ---------------------------------------------------------------- */
static int ring(session *s, int row)
{
	int i = (s->top_line + row) % sb_lines;
	return i < 0 ? i + sb_lines : i;
}

static unsigned char *line_ch(session *s, int row) { return s->chars + (long)ring(s, row) * width; }
/* the reverse-video bits of a line: one bit a cell (attr_w bytes a line) */
#define attr_w ((width + 7) >> 3)
static unsigned char *line_at(session *s, int row) { return s->attrs + (long)ring(s, row) * attr_w; }
#define AT_GET(p, c) (((p)[(c) >> 3] >> ((c) & 7)) & 1)
static void at_set(unsigned char *p, int c, int on)
{
	if (on) p[c >> 3] |= (unsigned char)(1 << (c & 7));
	else p[c >> 3] &= (unsigned char)~(1 << (c & 7));
}

static void clear_cells(session *s, int row, int from, int to)
{
	if (from < 0) from = 0;
	if (to > width) to = width;
	if (to <= from) return;
	memset(line_ch(s, row) + from, ' ', to - from);
	{
		unsigned char *a = line_at(s, row);
		int c;
		for (c = from; c < to; c++) at_set(a, c, 0);
	}
	if (row >= 0 && row < s->rows) s->dirty[row] = 1;
}

static void clear_line(session *s, int row) { clear_cells(s, row, 0, width); }

/* ---------------------------------------------------------------- */
/* terminal emulation                                                */
/* ---------------------------------------------------------------- */
static void scroll_up(session *s)
{
	int i;
	s->top_line = (s->top_line + 1) % sb_lines;
	s->abs_top++;
	clear_line(s, s->rows - 1);
	if (s->filled < sb_lines) s->filled++;
	for (i = 0; i < s->rows - 1; i++) s->dirty[i] = s->dirty[i + 1];
	s->dirty[s->rows - 1] = 1;
	if (s->drawn_cy >= 0) s->drawn_cy--;
	s->scrolled++;
	if (s->view > 0) {
		if (s->view < s->filled - s->rows) s->view++;   /* keep the same text in view */
		else s->all_dirty = 1;
	}
}

static void linefeed(session *s)
{
	if (s->cy < s->rows - 1) s->cy++;
	else scroll_up(s);
}

static void copy_line(session *s, int dst, int src)
{
	memcpy(line_ch(s, dst), line_ch(s, src), width);
	memcpy(line_at(s, dst), line_at(s, src), attr_w);
}

static void insert_line(session *s, int r)
{
	int i;
	for (i = s->rows - 1; i > r; i--) copy_line(s, i, i - 1);
	clear_line(s, r);
	s->all_dirty = 1;
}

static void delete_line(session *s, int r)
{
	int i;
	for (i = r; i < s->rows - 1; i++) copy_line(s, i, i + 1);
	clear_line(s, s->rows - 1);
	s->all_dirty = 1;
}

static void clear_screen(session *s)
{
	int i;
	for (i = 0; i < s->rows; i++) clear_line(s, i);
	s->all_dirty = 1;
}

static void clamp_cursor(session *s)
{
	if (s->cx < 0) s->cx = 0;
	if (s->cx >= s->cols) s->cx = s->cols - 1;
	if (s->cy < 0) s->cy = 0;
	if (s->cy >= s->rows) s->cy = s->rows - 1;
}

static void update_titles(win *w);
static void draw_tabbar(win *w);
static void clear_scrollback(session *s);
static void rx_prompt(session *s);
static void rx_feed(session *s, const char *p, long n);
static void rx_tick(void);
static void new_shell_popup(short mx, short my);

static void set_title(session *s, const char *t)
{
	if (s->fixed_title[0] && t != s->fixed_title) return;
	strncpy(s->title, t, sizeof s->title - 1);
	s->title[sizeof s->title - 1] = 0;
	if (s->win) { update_titles(s->win); draw_tabbar(s->win); }
}

static void do_escape(session *s, unsigned char c)
{
	int i;
	switch (s->esc_state) {
	case 2: s->esc_arg = c - 32; s->esc_state = 3; return;
	case 3: s->cy = s->esc_arg; s->cx = c - 32; clamp_cursor(s); s->esc_state = 0; return;
	case 4: s->esc_state = 0; return;                       /* colour argument */
	case 5: if (c >= '@' && c <= '~') s->esc_state = 0; return;   /* ANSI CSI: skip */
	case 6:                                                 /* ESC ] ... BEL */
		if (c == 7 || c == 27) {
			s->b->osc[s->osc_len] = 0;
			s->esc_state = 0;
			if ((s->b->osc[0] == '0' || s->b->osc[0] == '2') && s->b->osc[1] == ';') set_title(s, s->b->osc + 2);
			else if (!strcmp(s->b->osc, "777;raw")) s->raw_keys = 1;       /* msh at its prompt */
			else if (!strcmp(s->b->osc, "777;cooked")) s->raw_keys = 0;    /* msh running a command */
			else if (!strcmp(s->b->osc, "777;newtab")) {                     /* NEWSHELL TAB */
				pending_newtab = s->win; newtab_pk = s->pk;
				snprintf(newtab_dir, sizeof newtab_dir, "%s", s->b->cwd);
			}
			else if (!strncmp(s->b->osc, "777;newwin", 10) && (!s->b->osc[10] || s->b->osc[10] == ';')) {   /* NEWSHELL */
				pending_newwin = s;
				snprintf(newwin_spec, sizeof newwin_spec, "%s", s->b->osc[10] ? s->b->osc + 11 : "");
			}
			else if (!strcmp(s->b->osc, "777;clearsb")) clear_scrollback(s);    /* the shells' clear commands */
			else if (!strncmp(s->b->osc, "777;status;", 11)) {                /* at its prompt: the last command's status */
				s->last_status = atoi(s->b->osc + 11);
				s->at_prompt = 1;
				rx_prompt(s);
			}
			else if (!strncmp(s->b->osc, "777;jobs;", 9)) {                   /* MSH's jobs, for the tab menu */
				strncpy(s->b->jobs, s->b->osc + 9, sizeof s->b->jobs - 1);
				s->b->jobs[sizeof s->b->jobs - 1] = 0;
				s->b->jobs_known = 1;
			}
			else if (!strncmp(s->b->osc, "777;cwd;", 8)) {                    /* the shell's folder, at its prompt */
				strncpy(s->b->cwd, s->b->osc + 8, sizeof s->b->cwd - 1);
				s->b->cwd[sizeof s->b->cwd - 1] = 0;
			}
			else if (!strncmp(s->b->osc, "777;inverse", 11)) {                /* the inverse command */
				const char *a = s->b->osc + 11;
				inv_sess = s;
				inv_val = !strcmp(a, ";on") ? 1 : !strcmp(a, ";off") ? 0 : 2;
			}
		} else if (s->osc_len < (int)sizeof s->b->osc - 1) s->b->osc[s->osc_len++] = c;
		return;
	}
	s->esc_state = 0;
	switch (c) {
	case 'A': if (s->cy > 0) s->cy--; break;
	case 'B': if (s->cy < s->rows - 1) s->cy++; break;
	case 'C': if (s->cx < s->cols - 1) s->cx++; break;
	case 'D': if (s->cx > 0) s->cx--; break;
	case 'E': clear_screen(s); s->cx = s->cy = 0; break;
	case 'H': s->cx = s->cy = 0; break;
	case 'I': if (s->cy > 0) s->cy--; else insert_line(s, 0); break;
	case 'J': clear_cells(s, s->cy, s->cx, width);
	          for (i = s->cy + 1; i < s->rows; i++) clear_line(s, i);
	          break;
	case 'K': clear_cells(s, s->cy, s->cx, width); break;
	case 'L': insert_line(s, s->cy); s->cx = 0; break;
	case 'M': delete_line(s, s->cy); s->cx = 0; break;
	case 'Y': s->esc_state = 2; break;
	case 'b': case 'c': s->esc_state = 4; break;
	case 'd': for (i = 0; i < s->cy; i++) clear_line(s, i);
	          clear_cells(s, s->cy, 0, s->cx + 1);
	          break;
	case 'e': s->curs_on = 1; s->dirty[s->cy] = 1; break;
	case 'f': s->curs_on = 0; s->dirty[s->cy] = 1; break;
	case 'j': s->sav_x = s->cx; s->sav_y = s->cy; break;
	case 'k': s->cx = s->sav_x; s->cy = s->sav_y; clamp_cursor(s); break;
	case 'l': clear_line(s, s->cy); s->cx = 0; break;
	case 'o': clear_cells(s, s->cy, 0, s->cx + 1); break;
	case 'p': s->rev = 1; break;
	case 'q': s->rev = 0; break;
	case 'v': s->wrap = 1; break;
	case 'w': s->wrap = 0; break;
	case '[': s->esc_state = 5; break;
	case ']': s->esc_state = 6; s->osc_len = 0; break;
	default: break;
	}
}

static void term_putc(session *s, unsigned char c)
{
	if (s->esc_state) { do_escape(s, c); return; }
	switch (c) {
	case 27:   s->esc_state = 1; return;
	case '\r': s->cx = 0; return;
	case '\n': s->cx = 0; linefeed(s); return;      /* LF implies CR */
	case '\b': if (s->cx > 0) s->cx--; return;
	case '\t': s->cx = (s->cx + 8) & ~7; if (s->cx >= s->cols) s->cx = s->cols - 1; return;
	case 7:    return;
	case 0:    return;
	}
	if (c < 32) return;
	if (s->cx >= s->cols) {
		if (s->wrap) { s->cx = 0; linefeed(s); }
		else s->cx = s->cols - 1;
	}
	line_ch(s, s->cy)[s->cx] = c;
	at_set(line_at(s, s->cy), s->cx, s->rev);
	s->dirty[s->cy] = 1;
	s->cx++;
}

static void term_write(session *s, const char *p, long n)
{
	if (n > 0) s->img_ok = 0;                 /* its picture is out of date */
	while (n > 0) {
		/* plain text goes in by the run: finding the line for each character is
		 * two long divisions, and those take a 68000 longer than all the rest */
		if (!s->esc_state && (unsigned char)*p >= 32 && s->cx < s->cols) {
			int most = s->cols - s->cx, k = 0, c = s->cx;
			unsigned char *at = line_at(s, s->cy);
			if (n < most) most = (int)n;
			while (k < most && (unsigned char)p[k] >= 32) at_set(at, c++, s->rev), k++;
			memcpy(line_ch(s, s->cy) + s->cx, p, k);
			s->dirty[s->cy] = 1;
			s->cx = c;
			p += k;
			n -= k;
			continue;
		}
		term_putc(s, (unsigned char)*p++);
		n--;
	}
}

static void term_puts(session *s, const char *p) { term_write(s, p, strlen(p)); }

/* ---------------------------------------------------------------- */
/* selection                                                         */
/* ---------------------------------------------------------------- */
static void sel_range(session *s, long *l1, int *c1, long *l2, int *c2)
{
	if (s->sel_al < s->sel_bl || (s->sel_al == s->sel_bl && s->sel_ac <= s->sel_bc)) {
		*l1 = s->sel_al; *c1 = s->sel_ac; *l2 = s->sel_bl; *c2 = s->sel_bc;
	} else {
		*l1 = s->sel_bl; *c1 = s->sel_bc; *l2 = s->sel_al; *c2 = s->sel_ac;
	}
}

static int is_sel(session *s, long line, int col)
{
	long l1, l2;
	int c1, c2;
	if (!s->sel_on) return 0;
	sel_range(s, &l1, &c1, &l2, &c2);
	if (line < l1 || line > l2) return 0;
	if (line == l1 && col < c1) return 0;
	if (line == l2 && col > c2) return 0;
	return 1;
}

static long oldest_line(session *s) { return s->abs_top - (s->filled - s->rows); }

/* ---------------------------------------------------------------- */
/* drawing                                                           */
/* ---------------------------------------------------------------- */
static void fill_rect(short x, short y, short w, short h, short colour)
{
	short pxy[4];
	if (w <= 0 || h <= 0) return;
	pxy[0] = x; pxy[1] = y; pxy[2] = x + w - 1; pxy[3] = y + h - 1;
	vswr_mode(vdih, MD_REPLACE);
	vsf_interior(vdih, FIS_SOLID);
	vsf_color(vdih, colour);
	vr_recfl(vdih, pxy);
}

static void set_clip(const GRECT *r, int on)
{
	short pxy[4];
	pxy[0] = r->g_x; pxy[1] = r->g_y;
	pxy[2] = r->g_x + r->g_w - 1; pxy[3] = r->g_y + r->g_h - 1;
	vs_clip(vdih, on, pxy);
}

static void text_font(void)
{
	short d;
	vst_effects(vdih, 0);
	vst_alignment(vdih, 0, 5, &d, &d);
	if (font_mode == FONT_GDOS) {
		vst_font(vdih, gdos_id);
		vst_point(vdih, gdos_pt, &d, &d, &d, &d);
		return;
	}
	vst_font(vdih, 1);
	if (font_mode != FONT_6X8 && font_mode != FONT_FILE)
		vst_height(vdih, font_mode == FONT_SYS ? sys_h_big : 6, &d, &d, &d, &d);
}

/* draw screen row r of session s at the given text area */
static void draw_row(session *s, int r, const GRECT *area, int filled)
{
	int lr = r - s->view;
	unsigned char *ch = line_ch(s, lr), *at = line_at(s, lr);
	short x = area->g_x, y = area->g_y + r * cell_h;
	int ncols = s->cols < width ? s->cols : width;
	int cur = (s->curs_on && s->view == 0 && r == s->cy && !s->child_gone) ?
	          (s->cx < ncols ? s->cx : ncols - 1) : -1;
	long absl = s->abs_top + lr;
	int c;

	use_colours(s->win);
	if (font_mode == FONT_6X8 || font_mode == FONT_FILE) {
		/* bitmap fonts: the row is built in rowbm and copied in one go */
		MFDB src, scr;
		short pxy[8], col[2];
		int yy, cw = cell_w, H = cell_h, file = font_mode == FONT_FILE;
		unsigned short mask = file ? (unsigned short)(0xffffUL << (16 - ff_w)) : 0xFC00;
		memset(rowbm, 0, (long)rowbm_words * 2 * H);
		for (c = 0; c < ncols; c++) {
			int inv = AT_GET(at, c) ^ (c == cur && !draw_meagre) ^ is_sel(s, absl, c);
			int bit = c * cw, w = bit >> 4, sh = bit & 15;
			if (ch[c] == ' ' && !inv) continue;
			for (yy = 0; yy < H; yy++) {
				unsigned long v = file ? ff_rows[ch[c]][ff_dbl ? yy >> 1 : yy]
				                : (unsigned long)font6x8[ch[c]][yy] << 8;
				if (inv) v ^= mask;
				v = (v << 16) >> sh;
				rowbm[yy * rowbm_words + w]     |= (unsigned short)(v >> 16);
				rowbm[yy * rowbm_words + w + 1] |= (unsigned short)v;
			}
		}
#ifdef __LP64__                         /* the screen has the highest byte first */
		for (yy = 0; yy < rowbm_words * H; yy++) rowbm[yy] = BIG16(rowbm[yy]);
#endif
		src.fd_addr = rowbm;
		src.fd_w = rowbm_words * 16;
		src.fd_h = H;
		src.fd_wdwidth = rowbm_words;
		src.fd_stand = 0;
		src.fd_nplanes = 1;
		src.fd_r1 = src.fd_r2 = src.fd_r3 = 0;
		scr.fd_addr = 0;
		pxy[0] = 0; pxy[1] = 0; pxy[2] = ncols * cw - 1; pxy[3] = H - 1;
		pxy[4] = x; pxy[5] = y; pxy[6] = x + ncols * cw - 1; pxy[7] = y + H - 1;
		col[0] = fgc; col[1] = bgc;
		vrt_cpyfm(vdih, MD_REPLACE, pxy, &src, &scr, col);
		if (cur >= 0 && draw_meagre) {
			/* MeagRE cursor: an orange block with the character in blue */
			short p2[4];
			int inv = AT_GET(at, cur) ^ is_sel(s, absl, cur);
			p2[0] = x + cur * cw; p2[1] = y; p2[2] = p2[0] + cw - 1; p2[3] = y + H - 1;
			vswr_mode(vdih, MD_REPLACE);
			vsf_interior(vdih, FIS_SOLID);
			vsf_color(vdih, cur_pen);
			vr_recfl(vdih, p2);
			if (!inv && ch[cur] != ' ') {
				pxy[0] = cur * cw; pxy[2] = pxy[0] + cw - 1;
				pxy[4] = x + cur * cw; pxy[6] = pxy[4] + cw - 1;
				col[0] = bgc; col[1] = cur_pen;
				vrt_cpyfm(vdih, MD_TRANS, pxy, &src, &scr, col);
			}
		}
		return;
	}

	/* a full redraw has filled the background already: a row with nothing
	 * on it needs no VDI call at all, and the others no second fill */
	if (filled) {
		for (c = 0; c < ncols && ch[c] == ' ' && !(AT_GET(at, c) ^ is_sel(s, absl, c)); c++) ;
		if (c == ncols && cur < 0) return;
	} else fill_rect(x, y, ncols * cell_w, cell_h, bgc);
	for (c = 0; c < ncols; ) {
		char buf[MAXWIDTH + 1];
		int start = c, a = AT_GET(at, c) ^ is_sel(s, absl, c), n = 0;
		while (c < ncols && (AT_GET(at, c) ^ is_sel(s, absl, c)) == a) buf[n++] = ch[c++];
		buf[n] = 0;
		if (a) fill_rect(x + start * cell_w, y, n * cell_w, cell_h, fgc);
		vswr_mode(vdih, MD_TRANS);
		vst_color(vdih, a ? bgc : fgc);
		while (n > 0 && buf[n - 1] == ' ') buf[--n] = 0;
		if (n > 0 && font_mode == FONT_GDOS) {
			/* a run with any glyph of another width (proportional font, or a
			 * fixed font's odd extended characters) goes char by char */
			int k;
			for (k = 0; k < n && adv[(unsigned char)buf[k]] == cell_w; k++) ;
			if (k == n && !prop_font) { v_gtext(vdih, x + start * cell_w, y, buf); n = 0; }
		}
		if (n > 0 && font_mode != FONT_GDOS) v_gtext(vdih, x + start * cell_w, y, buf);
		else if (n > 0) {
			/* GDOS font: each character centred in its cell */
			int k;
			char one[2];
			one[1] = 0;
			for (k = 0; k < n; k++) {
				if (buf[k] == ' ') continue;
				one[0] = buf[k];
				v_gtext(vdih, x + (start + k) * cell_w + (cell_w - adv[(unsigned char)buf[k]]) / 2, y, one);
			}
		}
	}
	if (cur >= 0 && draw_meagre) {
		/* MeagRE cursor: an orange block with the character in blue */
		short pxy[4];
		char one[2];
		pxy[0] = x + cur * cell_w; pxy[1] = y;
		pxy[2] = pxy[0] + cell_w - 1; pxy[3] = y + cell_h - 1;
		vswr_mode(vdih, MD_REPLACE);
		vsf_interior(vdih, FIS_SOLID);
		vsf_color(vdih, cur_pen);
		vr_recfl(vdih, pxy);
		one[0] = ch[cur]; one[1] = 0;
		if (one[0] != ' ') {
			vswr_mode(vdih, MD_TRANS);
			vst_color(vdih, bgc);
			v_gtext(vdih, pxy[0] + (font_mode == FONT_GDOS ? (cell_w - adv[(unsigned char)one[0]]) / 2 : 0), y, one);
		}
	} else if (cur >= 0) {
		short pxy[4];
		pxy[0] = x + cur * cell_w; pxy[1] = y;
		pxy[2] = pxy[0] + cell_w - 1; pxy[3] = y + cell_h - 1;
		vswr_mode(vdih, MD_XOR);
		vsf_interior(vdih, FIS_SOLID);
		vsf_color(vdih, 1);
		vr_recfl(vdih, pxy);
	}
}

/* tab bar: one box per tab, the current one in the text colours */
static void draw_tabbar_clip(win *w, const GRECT *clip)
{
	GRECT work;
	int i, tw;
	short d, tab_light, tab_dark;
	if (w->ntabs < 2) return;
	use_colours(w);
	get_work(w, &work);
	tw = work.g_w / w->ntabs;
	if (tw > TAB_MAXC * tab_cw) tw = TAB_MAXC * tab_cw;
	set_clip(clip, 1);
	/* background: grey pattern */
	{
		short pxy[4];
		pxy[0] = work.g_x; pxy[1] = work.g_y;
		pxy[2] = work.g_x + work.g_w - 1; pxy[3] = work.g_y + tab_h - 1;
		vswr_mode(vdih, MD_REPLACE);
		vsf_interior(vdih, FIS_PATTERN);
		vsf_style(vdih, 4);
		vsf_color(vdih, 1);
		vr_recfl(vdih, pxy);
	}
	vst_font(vdih, 1);
	vst_effects(vdih, 0);
	vst_alignment(vdih, 0, 5, &d, &d);
	vst_height(vdih, sys_h_big, &d, &d, &d, &d);     /* the AES's own size, as the menu bar */
	/* The active tab stands out: it is taller and light, with its label in
	 * bold; the others sit lower and are dark.  Light and dark are the
	 * window's text and background colours, whichever is the brighter -
	 * so with inverse colours, or light text on dark, the active tab is
	 * still the light one. */
	{
		short a[3], b[3];
		long la, lb;
		vq_color(vdih, fgc, 1, a);
		vq_color(vdih, bgc, 1, b);
		la = 3L * a[0] + 6L * a[1] + a[2];
		lb = 3L * b[0] + 6L * b[1] + b[2];
		tab_light = la > lb ? fgc : bgc;
		tab_dark = la > lb ? bgc : fgc;
	}
	for (i = 0; i < w->ntabs; i++) {
		session *s = w->tab[i];
		char label[64];
		short x = work.g_x + i * tw, pxy[10];
		int active = i == w->cur, maxc = (tw - 6) / (tab_cw + active);   /* bold is a pixel wider */
		short top = work.g_y + (active ? 0 : 2);
		fill_rect(x + 1, top + 1, tw - 2, work.g_y + tab_h - 1 - top, active ? tab_light : tab_dark);
		if (!active) fill_rect(x + tw - 2, top + 1, 1, work.g_y + tab_h - 1 - top, tab_light);   /* a gap between dark tabs */
		pxy[0] = x; pxy[1] = work.g_y + tab_h - 1;
		pxy[2] = x; pxy[3] = top;
		pxy[4] = x + tw - 1; pxy[5] = top;
		pxy[6] = x + tw - 1; pxy[7] = pxy[1];
		vswr_mode(vdih, MD_REPLACE);
		vsl_color(vdih, 1);
		v_pline(vdih, 4, pxy);
		/* the tab names the shell (the window title shows the folder) */
		snprintf(label, sizeof label, "%s%d %s", s->activity ? "*" : "", i + 1, s->kind[0] ? s->kind : APPNAME);
		if (maxc < 1) maxc = 1;
		if ((int)strlen(label) > maxc) label[maxc] = 0;
		vswr_mode(vdih, MD_TRANS);
		vst_color(vdih, active ? tab_dark : tab_light);
		vst_effects(vdih, active ? 1 : 0);          /* bold */
		v_gtext(vdih, x + 4, top + 1 + (work.g_y + tab_h - 1 - top - 1 - tab_ch) / 2, label);
		vst_effects(vdih, 0);
	}
	set_clip(clip, 0);
	text_font();
}

static void draw_tabbar(win *w)
{
	GRECT r, work;
	if (!w || w->ntabs < 2) return;
	get_work(w, &work);
	work.g_h = tab_h;
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	wind_get(w->wh, WF_FIRSTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	while (r.g_w > 0 && r.g_h > 0) {
		if (rect_isect(&work, &r)) draw_tabbar_clip(w, &r);
		wind_get(w->wh, WF_NEXTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	}
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
}

/* A version of this program that can ask cheaply whether an event waits
 * (../../spide) defines DRAW_STOPS(): the rows not drawn by then stay
 * flagged and come with the next refresh() */
#ifdef DRAW_STOPS
#define ROWS_DIRTY 2
#else
#define DRAW_STOPS() 0
#define ROWS_DIRTY 1                       /* as ever */
#endif
static int draw_left;                      /* the last redraw stopped early */

/* the dirty rows, one after the other in all visible pieces; what is drawn
 * is no longer dirty.  0: too many pieces */
#define PIECES 16
static int redraw_rows(win *w, session *s, const GRECT *text, const GRECT *area)
{
	GRECT p[PIECES], r, row;
	int n = 0, i, k, last = -1;
	wind_get(w->wh, WF_FIRSTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	while (r.g_w > 0 && r.g_h > 0) {
		if (rect_isect(area, &r) && rect_isect(text, &r)) {
			if (n == PIECES) return 0;
			p[n++] = r;
		}
		wind_get(w->wh, WF_NEXTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	}
	st_rects += n;
	for (i = 0; i < s->rows; i++) {
		if (!s->dirty[i]) continue;
		for (k = 0; k < n; k++) {
			row.g_x = text->g_x; row.g_y = text->g_y + i * cell_h;
			row.g_w = text->g_w; row.g_h = cell_h;
			if (!rect_isect(&p[k], &row)) continue;
			if (last != k) { set_clip(&p[k], 1); last = k; }
			draw_row(s, i, text, 0);
			st_rows++;
		}
		s->dirty[i] = 0;
		watch_button();
		if (DRAW_STOPS() && memchr(s->dirty, 1, s->rows)) { draw_left = 1; break; }
	}
	if (last >= 0) set_clip(&p[last], 0);
	return 1;
}

/* redraw area of a window; if only_dirty, just rows flagged dirty; 2: it
 * may stop when an event waits */
static void redraw_body(win *w, const GRECT *area, int only_dirty);
static void redraw(win *w, const GRECT *area, int only_dirty)
{
	long t0 = hz200(), t;
	redraw_body(w, area, only_dirty);
	t = hz200() - t0;
	st_redraw_sum += t; st_redraw_n++;
	if (t > st_redraw_max) st_redraw_max = t;
}

static void redraw_body(win *w, const GRECT *area, int only_dirty)
{
	GRECT text, r, rowr, bar;
	session *s = cur_sess(w);
	int i;

	if (!s) return;
	use_win(w);
	use_colours(w);
	text_area(w, &text);
	get_work(w, &bar);
	bar.g_h = win_tabh(w);
	{
		long t0 = hz200();
		wind_update(BEG_UPDATE);                  /* (waiting for the screen counted apart) */
		st_wait_sum += hz200() - t0;
	}
	graf_mouse(M_OFF, 0);
	text_font();
	if (only_dirty == 2 && redraw_rows(w, s, &text, area)) {
		graf_mouse(M_ON, 0);
		wind_update(END_UPDATE);
		return;
	}
	wind_get(w->wh, WF_FIRSTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	while (r.g_w > 0 && r.g_h > 0) {
		if (rect_isect(area, &r)) {
			GRECT rb = r;
			st_rects++;
			if (!only_dirty && bar.g_h && rect_isect(&bar, &rb)) {
				long t0 = hz200();
				draw_tabbar_clip(w, &rb);
				st_bar_sum += hz200() - t0;
			}
			rb = r;
			if (rect_isect(&text, &rb)) {
				set_clip(&rb, 1);
				if (!only_dirty) fill_rect(rb.g_x, rb.g_y, rb.g_w, rb.g_h, bgc);
				for (i = 0; i < s->rows; i++) {
					if (only_dirty && !s->dirty[i]) continue;
					rowr.g_x = text.g_x; rowr.g_y = text.g_y + i * cell_h;
					rowr.g_w = text.g_w; rowr.g_h = cell_h;
					if (rect_isect(&rb, &rowr)) { draw_row(s, i, &text, !only_dirty); st_rows++; watch_button(); }
				}
				set_clip(&rb, 0);
			}
		}
		wind_get(w->wh, WF_NEXTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	}
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
}

static void redraw_all(win *w)
{
	GRECT r;
	w->geom_until = 0;
	get_work(w, &r);
	redraw(w, &r, 0);
}

/* all of the front tab has been drawn: nothing is left for refresh() */
static void drawn_all(win *w)
{
	session *s = cur_sess(w);
	if (!s) return;
	memset(s->dirty, 0, max_rows);
	s->all_dirty = 0;
	s->scrolled = 0;
	s->drawn_cy = (s->view == 0) ? s->cy : -1;
	s->drawn_cx = s->cx;
}

/* the AES wants an area drawn.  After a new size that is all of it, once: it
 * used to be drawn here, by apply_geometry() and by refresh() */
static void redraw_asked(win *w, const GRECT *r)
{
	if (w->geom_until) { redraw_all(w); drawn_all(w); }
	else redraw(w, r, 0);
}

/* is all of the text visible, in one rectangle?  (Not the whole work area:
 * the SpIDE version's rectangles are without the tab bar, and it drew every
 * row again for each new line as soon as there was a second tab) */
static int unobscured(win *w)
{
	GRECT r, text, d;
	if (top_win() != w) return 0;
	text_area(w, &text);
	d = text;
	{
		GRECT desk;
		desk.g_x = desk_x; desk.g_y = desk_y; desk.g_w = desk_w; desk.g_h = desk_h;
		if (!rect_isect(&desk, &d)) return 0;
		if (d.g_w != text.g_w || d.g_h != text.g_h) return 0;   /* partly off screen */
	}
	wind_get(w->wh, WF_FIRSTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	return r.g_x <= text.g_x && r.g_y <= text.g_y &&
	       r.g_x + r.g_w >= text.g_x + text.g_w && r.g_y + r.g_h >= text.g_y + text.g_h;
}

static void blit_up(session *s, const GRECT *text, int n)
{
	MFDB scr;
	short pxy[8];
	int h = s->rows * cell_h - n * cell_h;
	scr.fd_addr = 0;
	pxy[0] = text->g_x;  pxy[1] = text->g_y + n * cell_h;
	pxy[2] = text->g_x + s->cols * cell_w - 1; pxy[3] = pxy[1] + h - 1;
	pxy[4] = text->g_x;  pxy[5] = text->g_y;
	pxy[6] = pxy[2];     pxy[7] = text->g_y + h - 1;
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	set_clip(text, 1);
	vro_cpyfm(vdih, S_ONLY, pxy, &scr, &scr);
	set_clip(text, 0);
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
}

static void update_slider(win *w)
{
	session *s = cur_sess(w);
	int maxview, pos, size;
	if (!s) return;
	maxview = s->filled - s->rows;
	if (maxview <= 0) { pos = 1000; size = 1000; }
	else {
		pos = (int)((long)(maxview - s->view) * 1000L / maxview);
		size = (int)((long)s->rows * 1000L / s->filled);
		if (size < 10) size = 10;
	}
	if (pos != w->last_slpos) { wind_set(w->wh, WF_VSLIDE, pos, 0, 0, 0); w->last_slpos = pos; }
	if (size != w->last_slsize) { wind_set(w->wh, WF_VSLSIZE, size, 0, 0, 0); w->last_slsize = size; }
}

/* bring the screen up to date with the session's buffer */
static void refresh(session *s)
{
	GRECT text;
	win *w = s->win;
	int i;
	if (w && w->geom_until) {
		if (hz200() < w->geom_until) return;
		if (is_visible(s)) { redraw_all(w); drawn_all(w); return; }
	}
	if (w && is_visible(s)) use_win(w);

	if (!w || !is_visible(s)) {
		if (w && (s->scrolled || s->all_dirty || memchr(s->dirty, 1, s->rows)) && !s->activity) {
			s->activity = 1;
			draw_tabbar(w);
		}
		memset(s->dirty, 0, max_rows);
		s->scrolled = 0;
		s->all_dirty = 1;      /* redraw fully when shown */
		return;
	}
	/* nothing changed? */
	if (!s->all_dirty && !s->scrolled && !memchr(s->dirty, 1, s->rows) &&
	    s->drawn_cy == (s->view == 0 ? s->cy : -1) && s->drawn_cx == s->cx)
		return;
	text_area(w, &text);
	if (s->drawn_cy >= 0 && s->drawn_cy < s->rows) s->dirty[s->drawn_cy] = 1;
	if (s->cy >= 0 && s->cy < s->rows) s->dirty[s->cy] = 1;

	if (s->view > 0 && !s->all_dirty) {
		memset(s->dirty, 0, max_rows);
	} else if (s->all_dirty || (ROWS_DIRTY == 1 && s->scrolled >= s->rows)) {
		redraw(w, &text, 0);
	} else {
		if (s->scrolled >= s->rows) memset(s->dirty, 1, s->rows);
		else if (s->scrolled > 0) {
			if (unobscured(w) && !s->sel_on) blit_up(s, &text, s->scrolled);
			else for (i = 0; i < s->rows; i++) s->dirty[i] = 1;
		}
		redraw(w, &text, ROWS_DIRTY);
		if (draw_left) {                  /* (the cursor's row is one of those left, or drawn) */
			draw_left = 0;
			s->scrolled = 0;
			s->drawn_cy = -1;
			s->drawn_cx = s->cx;
			if (s->cy >= 0 && s->cy < s->rows) s->dirty[s->cy] = 1;
			return;
		}
	}
	memset(s->dirty, 0, max_rows);
	s->all_dirty = 0;
	s->scrolled = 0;
	s->drawn_cy = (s->view == 0) ? s->cy : -1;
	s->drawn_cx = s->cx;
	update_slider(w);
}

static void set_view(session *s, int v)
{
	int maxview = s->filled - s->rows;
	if (v > maxview) v = maxview;
	if (v < 0) v = 0;
	if (v != s->view) { s->view = v; s->all_dirty = 1; refresh(s); }
}

/* ---------------------------------------------------------------- */
/* geometry                                                          */
/* ---------------------------------------------------------------- */
static void notify_size(session *s)
{
	struct winsize ws;
	ws.ws_row = s->rows; ws.ws_col = s->cols;
	ws.ws_xpixel = s->cols * cell_w; ws.ws_ypixel = s->rows * cell_h;
	if (s->tty_mode && s->master >= 0) Fcntl(s->master, (long)&ws, TIOCSWINSZ);
}

/* the text area changed: new rows/cols, bottom of the text anchored */
static void resize_session(session *s, int nr, int nc)
{
	int d;
	if (nc < 1) nc = 1;
	if (nr < 1) nr = 1;
	if (nc > width) nc = width;
	if (nr > max_rows) nr = max_rows;
	if (nr > sb_lines) nr = sb_lines;
	d = nr - s->rows;
	s->top_line = ((s->top_line - d) % sb_lines + sb_lines) % sb_lines;
	s->abs_top -= d;
	s->cy += d;
	if (s->cy < 0) {
		s->top_line = ((s->top_line + s->cy) % sb_lines + sb_lines) % sb_lines;
		s->abs_top += s->cy;
		s->cy = 0;
	}
	s->rows = nr;
	s->cols = nc;
	if (s->filled < s->rows) s->filled = s->rows;
	if (s->view > s->filled - s->rows) s->view = s->filled - s->rows;
	if (s->cx >= s->cols) s->cx = s->cols - 1;
	s->all_dirty = 1;
	notify_size(s);
}

static void layout_win(win *w)
{
	GRECT text;
	int i;
	use_win(w);
	text_area(w, &text);
	for (i = 0; i < w->ntabs; i++) {
		session *t = w->tab[i];
		use_font(t->font_mode, t->gdos_id, t->gdos_pt);   /* each tab in its own font */
		resize_session(t, text.g_h / cell_h, text.g_w / cell_w);
	}
	use_win(w);
	w->lay_fm = req_fm; w->lay_gid = req_gid; w->lay_gpt = req_gpt;
	w->last_slpos = w->last_slsize = -1;
}

/* snap a window's outer rectangle so the text area is whole cells */
static void snap(win *w, GRECT *r)
{
	short wx, wy, ww, wh2;
	int th = win_tabh(w);
	use_win(w);
	wind_calc(WC_WORK, w->kind, r->g_x, r->g_y, r->g_w, r->g_h, &wx, &wy, &ww, &wh2);
	/* The window may be any size, so it can reach the screen edge (as
	 * an MeagRE Shell window does); the text uses whole character cells
	 * and the strip left over at the right and bottom is background. */
	wh2 -= th;
	if (ww > width * cell_w) ww = width * cell_w;       /* no wider than the buffers */
	if (wh2 > max_rows * cell_h) wh2 = max_rows * cell_h;
	if (ww < 10 * cell_w) ww = 10 * cell_w;
	if (wh2 < 3 * cell_h) wh2 = 3 * cell_h;
	wh2 += th;
	wind_calc(WC_BORDER, w->kind, wx, wy, ww, wh2, &r->g_x, &r->g_y, &r->g_w, &r->g_h);
}

static int geom_no_redraw;                 /* switch_tab: it draws the tab itself */
static void apply_geometry(win *w, GRECT *r)
{
	GRECT now;
	snap(w, r);
	wind_get(w->wh, WF_CURRXYWH, &now.g_x, &now.g_y, &now.g_w, &now.g_h);
	/* the same size (a tab with another font but the same cells): no
	 * wind_set, whose redraw by the AES only cost time */
	w->geom_until = 0;
	if (now.g_x != r->g_x || now.g_y != r->g_y || now.g_w != r->g_w || now.g_h != r->g_h) {
		wind_set(w->wh, WF_CURRXYWH, r->g_x, r->g_y, r->g_w, r->g_h);
		if (!geom_no_redraw) w->geom_until = hz200() + 12;
	}
	watch_button();
	layout_win(w);
	update_slider(w);
	if (!geom_no_redraw && !w->geom_until) { redraw_all(w); drawn_all(w); }
}

static void reshape_win(win *w)
{
	GRECT r;
	wind_get(w->wh, WF_CURRXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	apply_geometry(w, &r);
}

/* GDOS: load the fonts once */
static void load_gdos_fonts(void)
{
	int i, extra;
	if (fonts_loaded || !gdos_ok) return;
	fonts_loaded = 1;
	extra = vst_load_fonts(vdih, 0);
	if (extra < 0) extra = 0;
	nfonts = 0;
	for (i = 1; i <= n_sysfonts + extra && nfonts < MAXFONTS; i++) {
		char name[80];
		short id;
		int l;
		memset(name, 0, sizeof name);
		id = vqt_name(vdih, i, name);
		name[32] = 0;
		for (l = strlen(name); l > 0 && name[l - 1] == ' '; l--) name[l - 1] = 0;
		if (!name[0]) continue;
		font_ids[nfonts] = id;
		strcpy(font_names[nfonts], name);
		nfonts++;
	}
}

static int font_index(short id)
{
	int i;
	for (i = 0; i < nfonts; i++) if (font_ids[i] == id) return i;
	return -1;
}

/* is the current VDI font fixed-width over printable ASCII? */
static int ascii_fixed(void)
{
	short w, first = -1, d;
	int c;
	for (c = 33; c < 127; c++) {
		if (vqt_width(vdih, c, &w, &d, &d) < 0 || w <= 0) continue;
		if (first < 0) first = w;
		else if (w != first) return 0;
	}
	return 1;
}

/* metrics of the GDOS font.  Only printable ASCII decides the cell
 * width: wide extended glyphs (or bogus widths for missing ones) used
 * to blow the cell up to twice the normal width.  A fixed font uses its
 * own advance; a proportional one gets a cell the width of a digit or
 * 'n', with narrower characters centred and the few wider ones (m, w)
 * allowed to spill a pixel or two into their neighbours. */
static void measure_gdos(void)
{
	short d, cellw, cellh, minade, maxade, dist[5], maxw, eff[3], w, l, r;
	int c;
	vst_font(vdih, gdos_id);
	gdos_pt = vst_point(vdih, gdos_pt, &d, &d, &cellw, &cellh);
	vqt_fontinfo(vdih, &minade, &maxade, dist, &maxw, eff);
	cell_h = dist[4] + dist[0] + 1;
	if (cell_h < cellh) cell_h = cellh;
	prop_font = !ascii_fixed();
	memset(adv, 0, sizeof adv);
	for (c = 32; c < 256; c++) {
		if (c < minade || c > maxade) continue;
		if (vqt_width(vdih, c, &w, &l, &r) < 0 || w <= 0) continue;
		adv[c] = w > 255 ? 255 : w;
	}
	if (!prop_font) cell_w = adv['0'] ? adv['0'] : adv['n'];
	else {
		cell_w = adv['0'];
		if (adv['n'] > cell_w) cell_w = adv['n'];
		if (adv['a'] > cell_w) cell_w = adv['a'];
	}
	if (cell_w < 4) cell_w = cellw > 4 ? cellw : 4;
	if (cell_h < 6) cell_h = 6;
	if (cell_w > 64) cell_w = 64;
	if (cell_h > 64) cell_h = 64;
	for (c = 0; c < 256; c++) if (!adv[c]) adv[c] = cell_w;   /* missing glyphs */
}

/* ---- bitmap font files ---- */
static unsigned be16(const unsigned char *p) { return (p[0] << 8) | p[1]; }
static unsigned long be32(const unsigned char *p) { return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned)p[2] << 8) | p[3]; }

/* bits [off, off+n) of a row of bytes, left-aligned in 16 bits */
static unsigned short get_bits(const unsigned char *row, long off, int n)
{
	unsigned short v = 0;
	int i;
	if (n > 16) n = 16;
	for (i = 0; i < n; i++, off++)
		if (row[off >> 3] & (0x80 >> (off & 7))) v |= 0x8000 >> i;
	return v;
}

/* An MeagRE diskfont (e.g. FONTS:topaz/8): an MeagREDOS load file whose
 * first hunk holds  MOVEQ #-1,D0 / RTS, a DiskFontHeader and the
 * TextFont.  Its pointers, not yet relocated, are offsets into the hunk. */
static int parse_meagre_font(const unsigned char *b, long len)
{
	long p = 4, hunk, n, tf, lo, hi, data, modulo, ysize, xsize, i, nh;
	unsigned flags;
	if (len < 64 || be32(b) != 0x3F3) return -1;
	while (p + 4 <= len && be32(b + p)) p += 4 + 4 * be32(b + p);   /* library names */
	p += 4;
	if (p + 12 > len) return -1;
	nh = be32(b + p + 8) - be32(b + p + 4) + 1;                      /* first .. last */
	p += 12 + 4 * nh;
	if (p + 8 > len) return -1;
	hunk = be32(b + p) & 0x3FFFFFFF;
	if (hunk != 0x3E9 && hunk != 0x3EA) return -1;                   /* CODE or DATA */
	n = (be32(b + p + 4) & 0x3FFFFFFF) * 4;
	data = p + 8;
	if (data + n > len || n < 110) return -1;
	b += data;
	if (be16(b + 4 + 14) != 0x0F80) return -1;                      /* dfh_FileID */
	tf = 4 + 54;                                                     /* struct TextFont */
	ysize = be16(b + tf + 20);
	flags = b[tf + 23];
	xsize = be16(b + tf + 24);
	lo = b[tf + 32];
	hi = b[tf + 33];
	modulo = be16(b + tf + 38);
	if (ysize < 1 || ysize > 16 || xsize < 1 || xsize > 16 || hi < lo) return -1;
	{
		long chardata = be32(b + tf + 34), charloc = be32(b + tf + 40), kern = be32(b + tf + 48);
		if (chardata + modulo * ysize > n || charloc + 4 * (hi - lo + 2) > n) return -1;
		memset(ff_rows, 0, sizeof ff_rows);
		for (i = 0; i < 256; i++) {
			long idx = (i >= lo && i <= hi) ? i - lo : hi - lo + 1;   /* the last is the "unknown" glyph */
			long off = be16(b + charloc + 4 * idx), w = be16(b + charloc + 4 * idx + 2), r;
			int shift = 0;
			if (i < 32 || (i >= 127 && i < 160)) continue;            /* control codes stay blank */
			if ((flags & 0x20) && kern && kern + 2 * idx + 2 <= n) {   /* FPF_PROPORTIONAL: kerning */
				shift = (short)be16(b + kern + 2 * idx);
				if (shift < 0) shift = 0;
			}
			if (off + w > (long)modulo * 8) continue;
			for (r = 0; r < ysize; r++) ff_rows[i][r] = get_bits(b + chardata + r * modulo, off, (int)w) >> shift;
		}
	}
	ff_w = (int)xsize;
	ff_h = (int)ysize;
	return 0;
}

/* load a font file; quiet: no alerts.  Returns 0 or -1. */
static int load_font_file(const char *path, int loud)
{
	long fd = Fopen(path, 0), len;
	unsigned char *b;
	int ok = -1;
	if (fd < 0) {
		if (loud) alert(1, AL_FONTOPEN);
		return -1;
	}
	len = Fseek(0, (short)fd, 2);
	Fseek(0, (short)fd, 0);
	b = (len > 0 && len < 200000L) ? malloc(len) : 0;
	if (b && Fread((short)fd, len, b) == len) {
		if (parse_meagre_font(b, len) == 0) ok = 0;
		else if (len == 2048 || len == 4096) {
			/* a raw 8x8 or 8x16 dump, 256 characters, one byte per row */
			int h = (int)(len / 256), i, r;
			memset(ff_rows, 0, sizeof ff_rows);
			for (i = 0; i < 256; i++) for (r = 0; r < h; r++) ff_rows[i][r] = (unsigned short)b[i * h + r] << 8;
			ff_w = 8; ff_h = h;
			ok = 0;
		}
	}
	Fclose((short)fd);
	free(b);
	if (ok < 0) {
		if (loud) alert(1, AL_FONTBAD);
		return -1;
	}
	ff_loaded = 1;
	{
		const char *n = path, *q;
		for (q = path; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') n = q + 1;
		snprintf(ff_name, sizeof ff_name, "%s %dx%d", n, ff_w, ff_h);
	}
	return 0;
}

static void set_font(int mode);

/* View > MeagRE font...: pick a font file with the file selector */
static void font_file_dialog(void)
{
	static char dir[300], name[256];          /* (long names: 256 each) */
	short btn = 0;
	char full[600], *bs;
	if (!dir[0]) {
		if (ff_path[0]) {
			strncpy(dir, ff_path, sizeof dir - 1);
			bs = strrchr(dir, '\\');
			if (bs) { strncpy(name, bs + 1, sizeof name - 1); strcpy(bs + 1, "*.*"); }
		} else sprintf(dir, "%sFONTS\\*.*", app_dir);
	}
	if (!fsel_exinput(dir, name, &btn, "MeagRE font (e.g. topaz/8)") || btn != 1 || !name[0]) return;
	strcpy(full, dir);
	bs = strrchr(full, '\\');
	if (bs) bs[1] = 0;
	if (strlen(full) + strlen(name) >= sizeof ff_path) return;   /* too long a path */
	strcat(full, name);
	if (load_font_file(full, 1) < 0) return;
	strcpy(ff_path, full);
	set_font(FONT_FILE);
}

/* the cell size of the font in font_mode (GDOS: gdos_id, gdos_pt) */
static void font_metrics(void)
{
	short d, cellw, cellh;
	int mode = font_mode;
	if (mode == FONT_GDOS) {
		load_gdos_fonts();
		if (!nfonts || font_index(gdos_id) < 0) mode = FONT_SYS;
	}
	if (mode == FONT_FILE && !ff_loaded) mode = FONT_SYS;
	font_mode = mode;
	prop_font = 0;
	if (mode == FONT_6X8) { cell_w = 6; cell_h = 8; }
	else if (mode == FONT_FILE) {
		/* doubled rows on square pixels (ST high, TT, graphics cards):
		 * the MeagRE's 640x256 pixels are about twice as tall as wide,
		 * like ST medium resolution */
		ff_dbl = ff_dbl_pref >= 0 ? ff_dbl_pref : (pix_h * 10 < pix_w * 14 && desk_h >= 380);
		if (ff_h * (ff_dbl ? 2 : 1) > RB_ROWS) ff_dbl = 0;
		cell_w = ff_w;
		cell_h = ff_h * (ff_dbl ? 2 : 1);
	}
	else if (mode == FONT_GDOS) measure_gdos();
	else {
		vst_font(vdih, 1);
		vst_height(vdih, mode == FONT_SYS ? sys_h_big : 6, &d, &d, &cellw, &cellh);
		cell_w = cellw; cell_h = cellh;
	}
	text_font();
}

/* make a font the current one (font_mode, cell_w ...); only measured
 * when it changes.  req_*: the font asked for, as font_metrics may fall
 * back to the system font. */
static void use_font(short fm, short gid, short gpt)
{
	if (fm == req_fm && gid == req_gid && gpt == req_gpt) return;
	req_fm = fm; req_gid = gid; req_gpt = gpt;
	font_mode = fm;
	gdos_id = gid;
	gdos_pt = gpt;
	font_metrics();
}

/* profile k's settings into the globals (not its font) */
static void prof_settings(int k)
{
	profile *p;
	if (k == cur_pk) return;
	p = &prof[k];
	inverse = p->inverse;
	memcpy(settings, p->set, sizeof settings);
	cur_pk = k;
}

/* put profile k into the globals, its font too */
static void load_prof(int k)
{
	prof_settings(k);
	use_font(prof[k].font_mode, prof[k].gdos_id, prof[k].gdos_pt);
}

/* the globals back into the loaded profile, after a change */
static void store_prof(void)
{
	profile *p;
	if (cur_pk < 0) return;
	p = &prof[cur_pk];
	memcpy(p->set, settings, sizeof settings);     /* (fonts are the tabs': not from here) */
}

/* the profile of the shell shown in window w (or of the default shell) */
static int win_pk(win *w)
{
	session *s = cur_sess(w);
	return s ? s->pk : pk_of_kind(shell_kind);
}

static void use_win(win *w)
{
	session *s = cur_sess(w);
	int k = w ? win_pk(w) : pk_of_kind(shell_kind);
	prof_settings(k);
	if (s) {
		inverse = s->inverse;                            /* the tab's own */
		use_font(s->font_mode, s->gdos_id, s->gdos_pt);
	} else use_font(prof[k].font_mode, prof[k].gdos_id, prof[k].gdos_pt);
}

/* the View menu's ticks: the settings of the top window's shell */
static void update_menu_checks(void)
{
	static int shown[7] = { -1, -1, -1, -1, -1, -1, -1 };
	static const int item[7] = { I_FSYS, I_FSYS8, I_F6X8, I_FGDOS, I_FFILE, I_INVERSE, I_MEAGRECOL };
	win *t = top_win();
	profile *p = &prof[win_pk(t)];
	int v[7], i;
	for (i = 0; i < 5; i++) v[i] = (cur_sess(t) ? cur_sess(t)->font_mode : p->font_mode) == i;
	v[5] = cur_sess(t) ? cur_sess(t)->inverse : p->inverse;
	v[6] = t ? t->meagre != 0 : p->cols;
	for (i = 0; i < 7; i++) if (v[i] != shown[i]) { menu_icheck(menu, item[i], v[i]); shown[i] = v[i]; }
}

/* reshape and redraw every window that shows a tab of profile k */
static void prof_changed(int k)
{
	int i;
	for (i = 0; i < MAXWIN; i++)
		if (wins[i].used && win_pk(&wins[i]) == k) reshape_win(&wins[i]);
	update_menu_checks();
}

/* View > font: the font of the tab in front (only that tab: new tabs
 * start in their shell's).  A GDOS font: the one in gdos_id, gdos_pt. */
static void set_font_in(win *w, int mode)
{
	session *s = cur_sess(w);
	if (!s) return;
	s->font_mode = (short)mode;
	if (mode == FONT_GDOS) { s->gdos_id = gdos_id; s->gdos_pt = gdos_pt; }
	s->own_font = 1;
	req_fm = -99;                    /* measure it again (a font file just loaded, say) */
	use_win(w);
	reshape_win(w);
	update_menu_checks();
}
static void set_font(int mode) { set_font_in(top_win(), mode); }

/* text and background pens for drawing window w: the MeagRE pens only
 * for the active window that uses them, the normal ones elsewhere */
static void meagre_palette(int on);

static void see_through(void);

static void use_colours(struct win *w)
{
	if (direct_colour) {
		/* high colour: a pen's colour only affects what is drawn with it
		 * from now on, so every MeagRE window keeps its colours; the pens
		 * are set while we draw and put back after each round of events */
		draw_meagre = w && w->meagre;
		if (draw_meagre && pal_applied != w->meagre) meagre_palette(w->meagre);
	} else
		draw_meagre = w && w->meagre && w == pal_win && pal_applied == w->meagre;
	if (draw_meagre) {
		short blue = meagre_base, white = meagre_base + 1;
		fgc = inverse ? blue : white;
		bgc = inverse ? white : blue;
		cur_pen = meagre_base + 3;
	} else {
		fgc = inverse ? 0 : 1;
		bgc = inverse ? 1 : 0;
		cur_pen = 1;
	}
}

/* View > Inverse colours: for one tab (the one in front, or a shell's
 * own: the inverse command) */
static void set_tab_inverse(session *s, int on)
{
	if (!s) return;
	s->inverse = on;
	s->own_look = 1;
	if (s->win && is_visible(s)) {
		inverse = on;
		redraw_all(s->win);
		see_through();
	}
	update_menu_checks();
}

static void set_inverse(int on) { set_tab_inverse(cur_sess(top_win()), on); }

static void pal_vdi(unsigned short rgb12, short *out)
{
	out[0] = (short)(((rgb12 >> 8) & 15) * 1000L / 15);
	out[1] = (short)(((rgb12 >> 4) & 15) * 1000L / 15);
	out[2] = (short)((rgb12 & 15) * 1000L / 15);
}

/* put the MeagRE colours into the palette (again, if they changed), or
 * the screen's own colours back */
/* VSH, the VMS shell: green text on black (background, text, -, cursor) */
static const unsigned short vms_pal12[4] = { 0x000, 0x0C0, 0x060, 0x0F0 };
/* CPM, the CP/M shell: amber on black, as on an amber monitor */
static const unsigned short cpm_pal12[4] = { 0x000, 0xFA0, 0x530, 0xFC4 };
/* DOS, the DOS shell: light grey text on black, as on a PC's screen */
static const unsigned short dos_pal12[4] = { 0x000, 0xCCC, 0x555, 0xFFF };

/* on: a tab (SID), whose own colours go into the pens; 0 the screen's own.
 * Each tab has its own, so two tabs of one shell keep different colours. */
static void meagre_palette(int on)
{
	int i;
	const unsigned short *pp = on > 0 && on <= MAXSESS ? sess[on - 1].pal : pal12;
	if (!on && !pal_applied) return;
	for (i = 0; i < 4; i++) {
		if (on) {
			short rgb[3];
			if (!pal_applied) vq_color(vdih, meagre_base + i, 0, saved_rgb[i]);
			pal_vdi(pp[i], rgb);
			vs_color(vdih, meagre_base + i, rgb);
		} else vs_color(vdih, meagre_base + i, saved_rgb[i]);
	}
	pal_applied = on;
}

/* SpriNTtoMac puts windows together with what is below them, and shows it
 * through one colour of a window: here the background of the text.  How much is
 * its setting for windows in the control panel (100: solid).  Nothing on
 * other systems */
enum { WF_GLASS = 0x5753, WORKSPACES = 0x5753, SHW_WORKSPACE = 0x57, GLASS_SETTING = 5, OF_WINDOWS = 8 };

static void see_through(void)
{
#ifndef OWN_GLASS                       /* the SpIDE version has a setting for each tab */
	static int mac = -1;
	int i, solid;

	if (mac < 0) {
		short yes = 0, a, b, c;
		mac = aes_global[0] >= 0x400 && appl_getinfo(WORKSPACES, &yes, &a, &b, &c) && yes > 0;     /* how many there are */
	}
	if (!mac) return;
	solid = shel_write(SHW_WORKSPACE, GLASS_SETTING, OF_WINDOWS << 8 | 0xff, NULL, NULL);
	solid = (solid & 0xff00) == 0x100 ? solid & 0xff : 100;
	if (solid < 10 || solid > 100) solid = 100;
	for (i = 0; i < MAXWIN; i++) {
		win *w = &wins[i];
		session *s = w->used ? cur_sess(w) : 0;
		short c[3], now[3];

		if (!s) continue;
		if (w->meagre) pal_vdi(s->pal[s->inverse ? 1 : 0], c);
		else vq_color(vdih, s->inverse ? 1 : 0, 0, c);
		now[0] = (short)solid;
		now[1] = (short)((c[0] * 255L + 500) / 1000);
		now[2] = (short)((unsigned short)((c[1] * 255L + 500) / 1000) << 8 | (unsigned short)((c[2] * 255L + 500) / 1000));
		if (!memcmp(now, w->glass, sizeof now) || (solid == 100 && !w->glass[0])) continue;
		memcpy(w->glass, now, sizeof now);
		wind_set(w->wh, WF_GLASS, now[0], 1, now[1], now[2]);        /* 1: what is below is blurred */
	}
#endif
}

/* follow the active window: called on window messages and regularly.
 * With 16 or more colours the MeagRE colours go into four spare pens
 * (12-15); with four (ST medium resolution) into the whole palette. */
static win *pal_skip;                      /* its caller draws this one: see palette_for */
static void update_palette(void)
{
	win *top = top_win(), *want = top && top->meagre ? top : 0, *old = pal_win;
	if (n_colours < 4) want = 0;
	update_menu_checks();
	if (direct_colour) { see_through(); return; }  /* nothing to switch: see use_colours */
	if (want == pal_win && (!want || pal_applied == want->meagre)) return;
	pal_win = want;
	meagre_palette(want ? want->meagre : 0);
	if (old && old->used && old != want && old != pal_skip) redraw_all(old);
	if (want && want != pal_skip) redraw_all(want);
}

/* the same for a window that is drawn right after it: not twice.  (It was,
 * for each switch to an ASH tab, and after a change of colours) */
static void palette_for(win *w)
{
	pal_skip = w;
	update_palette();
	pal_skip = 0;
}

/* View > MeagRE colours: switch them on or off for the top window */
static void set_meagre_cols_in(win *w, int on)
{
	if (on && n_colours < 4) {
		alert(1, AL_NEEDCOL);
		return;
	}
	meagre_base = n_colours >= 16 ? 12 : 0;
	/* only this tab: new tabs start as their shell's settings say */
	if (on) on = cur_sess(w) ? SID(cur_sess(w)) : 0;   /* the tab's own colours */
	if (w) {
		w->meagre = on;
		if (cur_sess(w)) { cur_sess(w)->mcol = on; cur_sess(w)->own_look = 1; }   /* the tab's */
		if (w == pal_win && !on) { pal_win = 0; meagre_palette(0); }
	}
	palette_for(w);
	if (w) redraw_all(w);
}
static void set_meagre_cols(int on) { set_meagre_cols_in(top_win(), on); }

/* --- View > Colours...: a shell's own colours, with sliders --- */
/* each colour (background, text, cursor) has a red, green and blue
 * slider, 0-15 a gun (the $RGB of the STE, TT and Falcon palettes); on
 * screens with a palette the window shows the colours as they move */
#define CD_TRACK(i, j) (CD_T00 + (i) * (CD_T10 - CD_T00) + (j) * (CD_T01 - CD_T00))
static const int c_pen[3] = { 0, 1, 3 };
static char c_val[3][3][4];
static char c_shell[16];
static const unsigned short pal_amber[4] = { 0x100, 0xFB0, 0x000, 0xFE8 };
static const unsigned short pal_vmsg[4] = { 0x000, 0x0C0, 0x060, 0x0F0 };
/* (the colour themes of older versions, in the palette's 0-15 steps) */
static const unsigned short pal_paper[4] = { 0xFED, 0x333, 0x998, 0x28C };
static const unsigned short pal_solar[4] = { 0x033, 0x999, 0x466, 0xB80 };
static const unsigned short pal_midnight[4] = { 0x223, 0xCDE, 0x779, 0xEBE };
static const unsigned short pal_phosphor[4] = { 0x021, 0x3F6, 0x283, 0xAFA };
static const unsigned short pal_ocean[4] = { 0x124, 0xDDE, 0x789, 0x7DC };

/* the ready-made sets: a button and its colours (0: the shell's own) */
static const struct { int obj; const unsigned short *pal; } cd_sets[] = {
	{ CD_STD, 0 }, { CD_WB13, pal_wb13 }, { CD_WB20, pal_wb20 }, { CD_VMS, pal_vmsg },
	{ CD_AMBER, pal_amber }, { CD_PAPER, pal_paper }, { CD_SOLAR, pal_solar },
	{ CD_MIDNIGHT, pal_midnight }, { CD_PHOSPHOR, pal_phosphor }, { CD_OCEAN, pal_ocean },
};

static void setup_colour_dialog(void)
{
	int i, j;
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++) cdlg[CD_TRACK(i, j) + 2].ob_spec.free_string = c_val[i][j];
	cdlg[CD_SHELL].ob_spec.free_string = c_shell;
}

static int cd_gun(unsigned short v, int j) { return (v >> (8 - 4 * j)) & 15; }

/* the knobs and numbers for the colours p */
static void cd_fill(const unsigned short *p)
{
	int i, j;
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++) {
			int t = CD_TRACK(i, j), v = cd_gun(p[c_pen[i]], j);
			cdlg[t + 1].ob_x = (short)((long)(cdlg[t].ob_width - cdlg[t + 1].ob_width) * v / 15);
			sprintf(c_val[i][j], "%2d", v);
		}
}

/* redraw one object of the dialog (with what is behind it) */
static void cd_redraw(int obj)
{
	short ox, oy;
	objc_offset(cdlg, obj, &ox, &oy);
	objc_draw(cdlg, CD_BOX, 8, ox, oy, cdlg[obj].ob_width, cdlg[obj].ob_height);
}

/* show colours p in the tab as they are set (palette screens) */
static void cd_preview(session *s, const unsigned short *p)
{
	memcpy(s->pal, p, sizeof s->pal);
	if (!direct_colour && pal_applied == SID(s)) meagre_palette(SID(s));
}

/* a colour was chosen in the dialog: show it in the tab (switching the
 * tab's colours on the first time, on screens with a palette at once).
 * 1 when the window was drawn again: it is under the dialog, so the
 * caller draws the dialog again over it. */
static int cd_show(win *tw, session *ts, const unsigned short *np, int *changed)
{
	int redrawn = 0;
	if (tw && !tw->meagre) {
		meagre_base = n_colours >= 16 ? 12 : 0;
		memcpy(ts->pal, np, sizeof ts->pal);
		tw->meagre = SID(ts);
		palette_for(tw);
		redraw_all(tw);
		redrawn = 1;
	}
	cd_preview(ts, np);
	*changed = 1;
	return redrawn;
}

/* colours np (pens 0-3, $RGB) for tab ts, the one shown in window tw: only
 * this tab; the shell's other tabs keep theirs, and new tabs start in the
 * shell's own colours (the colour dialog's OK, and the port's COLOURS) */
static void set_tab_colours(win *tw, session *ts, const unsigned short *np)
{
	if (!tw || !tw->meagre) meagre_base = n_colours >= 16 ? 12 : 0;
	memcpy(ts->pal, np, sizeof ts->pal);
	ts->mcol = SID(ts);
	ts->own_look = 1;
	if (tw) tw->meagre = ts->mcol;
	if (pal_applied == SID(ts)) meagre_palette(SID(ts));   /* show the new colours now */
	palette_for(tw);
	if (tw) redraw_all(tw);
	update_menu_checks();
}

static void colour_dialog(void)
{
	short x, y, w, h, btn;
	unsigned short np[4], old[4];
	win *tw = top_win();
	session *ts = cur_sess(tw);
	int i, j, k = win_pk(tw), done = 0, old_meagre = tw ? tw->meagre : 0, changed = 0;
	if (n_colours < 4) {
		alert(1, AL_NEEDCOL);
		return;
	}
	if (!ts) return;
	memcpy(old, ts->pal, sizeof old);
	memcpy(np, old, sizeof np);
	snprintf(c_shell, sizeof c_shell, "%s", ts && ts->kind[0] ? ts->kind : k == P_ASH ? "ASH" : k == P_VSH ? "VSH" : k == P_CPM ? "CPM" : k == P_DOS ? "DOS" : "MSH");
	/* Nothing changes until a colour is chosen.  A tab in the desktop's
	 * colours starts the sliders from those (pens 0 and 1). */
	if (!old_meagre) {
		short rgb[3];
		int p2;
		for (p2 = 0; p2 < 2; p2++) {
			vq_color(vdih, p2, 0, rgb);
			np[p2] = (unsigned short)((((rgb[0] * 15 + 500) / 1000) << 8) | (((rgb[1] * 15 + 500) / 1000) << 4) |
			                          ((rgb[2] * 15 + 500) / 1000));
		}
		np[2] = np[1];
		np[3] = np[1];
	}
	cd_fill(np);
	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);
	form_center(cdlg, &x, &y, &w, &h);
	form_dial(FMD_START, 0, 0, 0, 0, x, y, w, h);
	objc_draw(cdlg, CD_BOX, 8, x, y, w, h);
	while (!done) {
		btn = form_do(cdlg, 0) & 0x7fff;
		for (i = 0; i < 3; i++)
			for (j = 0; j < 3; j++) {
				int t = CD_TRACK(i, j), v = cd_gun(np[c_pen[i]], j), nv = v;
				if (btn == t + 1) {
					/* the knob dragged */
					nv = (graf_slidebox(cdlg, t, t + 1, 0) * 15 + 500) / 1000;
				} else if (btn == t) {
					/* a click beside the knob: a step towards it */
					short kx, ky, mx, my, mb, ks;
					objc_offset(cdlg, t + 1, &kx, &ky);
					graf_mkstate(&mx, &my, &mb, &ks);
					nv = mx < kx ? v - 1 : v + 1;
				} else continue;
				if (nv < 0) nv = 0;
				if (nv > 15) nv = 15;
				np[c_pen[i]] = (unsigned short)((np[c_pen[i]] & ~(15 << (8 - 4 * j))) | (nv << (8 - 4 * j)));
				cd_fill(np);
				if (cd_show(tw, ts, np, &changed))
					objc_draw(cdlg, CD_BOX, 8, x, y, w, h);   /* the window was drawn over it */
				else {
					cd_redraw(t);
					cd_redraw(t + 2);
				}
				btn = -1;
			}
		if (btn < 0) continue;
		cdlg[btn].ob_state &= ~SELECTED;
		for (i = 0; i < (int)(sizeof cd_sets / sizeof cd_sets[0]); i++) if (btn == cd_sets[i].obj) break;
		if (i < (int)(sizeof cd_sets / sizeof cd_sets[0])) {
			memcpy(np, cd_sets[i].pal ? cd_sets[i].pal : prof[k].pal, sizeof np);
			cd_fill(np);
			cd_show(tw, ts, np, &changed);             /* may draw the window over the dialog */
			objc_draw(cdlg, CD_BOX, 8, x, y, w, h);
			continue;
		}
		done = 1;
	}
	form_dial(FMD_FINISH, 0, 0, 0, 0, x, y, w, h);
	wind_update(END_MCTRL);
	wind_update(END_UPDATE);
	if (btn == CD_OK && !changed) return;        /* nothing chosen: nothing changes */
	if (btn != CD_OK) {
		/* Cancel: the colours (and the window's look) as they were */
		cd_preview(ts, old);
		if (tw && tw->meagre != old_meagre) {
			tw->meagre = old_meagre;
			if (tw == pal_win && !old_meagre) { pal_win = 0; meagre_palette(0); }
			palette_for(tw);
			redraw_all(tw);
		}
		return;
	}
	set_tab_colours(tw, ts, np);
}

/* ---------------------------------------------------------------- */
/* child processes                                                   */
/* ---------------------------------------------------------------- */
/* environment block for Pexec, with the ARGV= argument scheme.  Without
 * ARGV= MiNTLib programs assume an untrusted parent and move stderr to
 * the console - which put error messages on the desktop. */
static char *build_env(const char *argv0, const char *args)
{
	char **e;
	long len = 16 + strlen(argv0) + strlen(args) + 2;
	char *blk, *p;
	const char *a;
	for (e = environ; *e; e++) len += strlen(*e) + 1;
	blk = malloc(len);
	if (!blk) return 0;
	p = blk;
	for (e = environ; *e; e++) {
		if (!strncmp(*e, "ARGV=", 5)) continue;
		strcpy(p, *e);
		p += strlen(*e) + 1;
	}
	strcpy(p, "ARGV=");
	p += 6;
	strcpy(p, argv0);
	p += strlen(argv0) + 1;
	for (a = args; *a; ) {                     /* one string per word */
		while (*a == ' ') a++;
		if (!*a) break;
		while (*a && *a != ' ') *p++ = *a++;
		*p++ = 0;
	}
	*p = 0;
	return blk;
}

/*
 * MagiC pipe workaround.  The MagiC kernel (dev_pipe.s: upipe_close)
 * counts a pipe down on EVERY close of one of its file descriptors,
 * including the extra references made by Fdup, Fforce and Pexec
 * inheritance, while only Fopen counts it up.  A pipe handed to a
 * child as its standard handles is therefore freed after a few
 * closes while the shell is still using it, and the next program
 * that gets that memory crashes the system (a bus error in
 * pipe_wakeup writing through a pointer made of environment text).
 * So MShell keeps the count of its own pipes high, checking each
 * step against what it expects to find, and lowers it to 1 when the
 * shell has gone so the last close frees the pipe.  The structures
 * are MagiC's (kernel/inc/basepage.inc, kernel.inc, structs.inc).
 */
#define MP_KEEP 0x4000
static long mp_hdl, mp_set, mp_up, mp_was;
static int debug_log;              /* DEBUG=1 in MSHELL.INF: MSHELL.LOG */

static void mlog(const char *fmt, long a, long b, long c, long d)
{
	char path[300];
	FILE *f;
	if (!debug_log) return;
	sprintf(path, "%sMSHELL.LOG", app_dir);
	if ((f = fopen(path, "a")) == 0) return;
	fprintf(f, fmt, a, b, c, d);
	fclose(f);
}

static long mp_fix_super(void)
{
	long bp = (long)_base, pd, fd, proto, up;
	pd = *(long *)(bp + 0x60);                          /* p_procdata */
	if (!pd || (pd & 1) || *(long *)pd != 0x50726F63L)  /* pr_magic 'Proc' */
		return 0;
	fd = *(long *)(pd + 662 + mp_hdl * 6);              /* pr_handle[h].fh_fd */
	if (!fd || (fd & 1)) return 0;
	proto = *(long *)(fd + 0x30);                       /* fd_multi1 */
	if (!proto || (proto & 1)) return 0;
	up = *(long *)(proto + 0x48);                       /* fd_xdata: the UPIPE */
	mp_up = up;
	if (!up || (up & 1) || *(long *)up != bp) return 0; /* upipe_owner: us */
	mp_was = *(short *)(up + 4);
	if (mp_set) *(short *)(up + 4) = (short)mp_set;     /* upipe_refcnt */
	else if (*(short *)(up + 4) < MP_KEEP) *(short *)(up + 4) = MP_KEEP;
	return 1;
}

/* set = 0: keep pipe handle h alive; otherwise set its count to set */
static void magic_pipe_count(long h, long set)
{
	if (!on_magic || h < 6 || h >= 32) return;
	mp_hdl = h;
	mp_set = set;
	mp_up = mp_was = 0;
	if (!Supexec(mp_fix_super) || set)
		mlog("pipe handle %ld: UPIPE %lx count was %ld, set %ld\n", h, mp_up, mp_was, set);
}

static void magic_pipes_keep(session *s)
{
	if (!on_magic || s->tty_mode || s->child_gone) return;
	magic_pipe_count(s->to_child, 0);
	magic_pipe_count(s->from_child, 0);
}

static int start_child(session *s)
{
	char name[40], tail[128], num[16], *env;
	long slave = -1, o0, o1, o2;
	short p_in[2], p_out[2];
	int i;

	s->master = s->to_child = s->from_child = -1;
	s->tty_mode = 0;
	s->b->jobs[0] = 0;                        /* a new shell: no jobs yet */
	s->b->jobs_known = 0;
	for (i = 0; i < 200 && s->master < 0 && use_pty; i++) {
		sprintf(name, "U:\\PIPE\\MSHELL.%d", pipe_counter++ % 1000);
		s->master = Fcreate(name, FA_SYSTEM);
		if (s->master < 0) s->master = -1;
	}
	if (s->master >= 0) {
		slave = Fopen(name, 2);
		if (slave < 0) { Fclose(s->master); s->master = -1; }
	}
	if (s->master >= 0) {
		s->tty_mode = 1;
		Fcntl(s->master, 1, F_SETFD);        /* close-on-exec */
	} else {
		long r1 = Fpipe(p_in), r2 = r1 < 0 ? -1 : Fpipe(p_out);
		if (r1 < 0 || r2 < 0) {
			char msg[80];
			mlog("Fpipe failed: %ld %ld\n", r1, r2, 0, 0);
			if (r1 >= 0) { Fclose(p_in[0]); Fclose(p_in[1]); }
			sprintf(msg, "[Fpipe: error %ld]\r\n", r1 < 0 ? r1 : r2);
			term_puts(s, msg);
			s->child_gone = 1;
			return -1;
		}
		s->to_child = p_in[1];
		s->from_child = p_out[0];
		/* before the Fforce/Fclose below count the pipes down */
		magic_pipe_count(s->to_child, 0);
		magic_pipe_count(s->from_child, 0);
		Fcntl(s->to_child, 1, F_SETFD);
		Fcntl(s->from_child, 1, F_SETFD);
	}

	sprintf(num, "%d", s->cols); setenv("COLUMNS", num, 1);
	sprintf(num, "%d", s->rows); setenv("LINES", num, 1);
	setenv("TERM", "vt52", 1);
	setenv("MSTERM", "1", 1);
	if (s->tty_mode) unsetenv("MSTERM_PIPE");
	else setenv("MSTERM_PIPE", "1", 1);       /* msh edits lines itself */
	sprintf(num, "%d", (int)(s - sess) + 1);
	setenv("MSTERM_ID", num, 1);              /* MeagREDOS shells show it as the CLI number */
	if (ash_unix) setenv("ASH_UNIX", "1", 1);  /* ASH keeps the Unix BIN on its path */
	else unsetenv("ASH_UNIX");
	s->raw_keys = 0;
	apply_settings_for(s->pk);
	if (s->b->startdir[0] ? chdir(s->b->startdir) < 0 :
	    (prof[s->pk].set[S_STARTDIR][0] && chdir(prof[s->pk].set[S_STARTDIR]) < 0)) {
		char msg[300];
		sprintf(msg, fstr(TM_STARTDIR), s->b->startdir[0] ? s->b->startdir : prof[s->pk].set[S_STARTDIR]);
		term_puts(s, msg);
		term_puts(s, "\r\n");
	}
	env = build_env(prog, prog_args);
	{
		/* the window title names the shell: its program name, upper case,
		 * without the extension (MSH, ASH, ...) */
		const char *b = prog, *p;
		int k = 0;
		for (p = prog; *p; p++) if (*p == '\\' || *p == '/' || *p == ':') b = p + 1;
		while (b[k] && b[k] != '.' && k < (int)sizeof s->kind - 1) {
			s->kind[k] = (char)toupper((unsigned char)b[k]);
			k++;
		}
		s->kind[k] = 0;
		/* ASH starts in the MeagRE colours, VSH in green on black, as
		 * their profiles say; View > MeagRE colours changes it for the tab */
		if (!s->own_font) {
			s->font_mode = prof[s->pk].font_mode;
			s->gdos_id = prof[s->pk].gdos_id;
			s->gdos_pt = prof[s->pk].gdos_pt;
		}
		if (!s->own_look) {
			memcpy(s->pal, prof[s->pk].pal, sizeof s->pal);
			s->inverse = prof[s->pk].inverse;
			s->mcol = n_colours >= 4 && prof[s->pk].cols ? SID(s) : 0;
			if (pal_applied == SID(s)) meagre_palette(s->mcol);
		}
		if (s->win && is_visible(s)) s->win->meagre = s->mcol;
	}

	o0 = Fdup(0); o1 = Fdup(1); o2 = Fdup(2);
	mlog("start: Fdup 0/1/2 = %ld %ld %ld, pipes %ld\n", o0, o1, o2,
	     s->tty_mode ? s->master : ((long)p_in[0] << 16 | (p_out[1] & 0xffff)));
	if (s->tty_mode) {
		/* Note: we must NOT make the pseudo-tty our own controlling
		 * terminal (Fforce(-1, ...)).  Once the shell owns it, MiNT's job
		 * control would treat MShell as a background job and stop it with
		 * SIGTTIN/SIGTTOU - and a stopped GEM program freezes MultiTOS.
		 * The shell attaches the terminal to itself instead. */
		Fforce(0, slave); Fforce(1, slave); Fforce(2, slave);
		notify_size(s);
	} else {
		Fforce(0, p_in[0]); Fforce(1, p_out[1]); Fforce(2, p_out[1]);
	}
	strncpy(tail + 1, prog_args, 125);
	tail[126] = 0;
	tail[0] = 127;                           /* arguments are in ARGV= */
	s->child_pid = Pexec(PE_ASYNC, prog, tail, env);
	/* the shell: the normal priority, without what we or the AES have added to ours */
	if (s->child_pid > 0 && pri_ok > 0) Prenice((short)s->child_pid, nice_first - nice_now((short)s->child_pid));
	mlog("started the shell: pid %ld, to_child %ld, from_child %ld\n", s->child_pid,
	     s->to_child, s->from_child, 0);
	if (on_magic && !s->tty_mode) {
		magic_pipe_count(s->to_child, 0);
		mlog("to_child UPIPE %lx count %ld\n", mp_up, mp_was, 0, 0);
		magic_pipe_count(s->from_child, 0);
		mlog("from_child UPIPE %lx count %ld\n", mp_up, mp_was, 0, 0);
	}
	Fforce(0, o0); Fforce(1, o1); Fforce(2, o2);
	Fclose(o0); Fclose(o1); Fclose(o2);
	if (s->tty_mode) Fclose(slave);
	else { Fclose(p_in[0]); Fclose(p_out[1]); }
	free(env);

	if (s->child_pid < 0) {
		char msg[300];
		sprintf(msg, fstr(TM_CANTSTART), prog, s->child_pid);
		term_puts(s, msg);
		term_puts(s, "\r\n");
		s->child_gone = 1;
		return -1;
	}
	if (!s->tty_mode && !on_magic)
	{
		term_puts(s, fstr(TM_NOPTY));
		term_puts(s, "\r\n");
	}
	return 0;
}

static void stop_child(session *s)
{
	if (s->child_pid > 0 && !s->child_gone) {
		long r1 = Pkill(-s->child_pid, SIGHUP);
		long r2 = Pkill(s->child_pid, SIGHUP);
		mlog("stop: Pkill(-%ld) %ld, Pkill(%ld) %ld\n", s->child_pid, r1, s->child_pid, r2);
		if (on_magic && !s->tty_mode) {
			/* MagiC: wait (up to 2 s, then SIGKILL) for the shell to end, so
			 * its pipes can be freed below; otherwise they stay in U:\PIPE
			 * for good and in the end Fpipe() finds no room there */
			int i;
			for (i = 0; i < 40; i++) {
				long r = Pwaitpid((short)s->child_pid, 1, 0L);    /* WNOHANG */
				if (r < 0 || ((r >> 16) & 0xffff) == s->child_pid) { s->child_gone = 1; break; }
				if (i == 20) Pkill(s->child_pid, SIGKILL);
				evnt_timer(50L);
			}
			mlog("stop: shell %ld gone %ld after %ld waits\n", s->child_pid, s->child_gone, i, 0);
		}
	}
	mlog("stop: closing %ld %ld (child gone %ld)\n", s->to_child, s->from_child, s->child_gone, 0);
	if (s->master >= 0) Fclose(s->master);
	if (s->child_gone) {
		/* MagiC: nothing else uses the pipes now, so let our close free them */
		magic_pipe_count(s->to_child, 1);
		magic_pipe_count(s->from_child, 1);
	}
	if (s->to_child >= 0) Fclose(s->to_child);
	if (s->from_child >= 0) Fclose(s->from_child);
	s->master = s->to_child = s->from_child = -1;
	s->child_pid = -1;
}

/* After a key, give the shell a moment to echo it and show the echo
 * straight away, rather than at the next poll: Fselect lets the shell
 * run and wakes us as soon as it has written (at most 60 ms). */
static long drain(session *s);
static void wait_echo(session *s)
{
	long fd, m;
	if (!s || s->child_gone) return;
	fd = s->tty_mode ? s->master : s->from_child;
	if (fd < 0 || fd > 31) return;
	m = 1L << fd;
	if (Fselect(60, &m, 0L, 0L) > 0) {
		drain(s);
		refresh(s);
	}
}

static void send_bytes(session *s, const char *p, long n)
{
	long fd = s->tty_mode ? s->master : s->to_child, i;
	for (i = 0; i < n; i++) if (p[i] == '\r' || p[i] == '\n') { s->at_prompt = 0; break; }
	if (fd >= 0 && !s->child_gone) Fwrite(fd, n, p);
}

/* read whatever the child wrote; returns bytes read */
static long drain(session *s)
{
	char buf[2048];
	long fd = s->tty_mode ? s->master : s->from_child, n, total = 0;
	/* a share at a time: 8K for the tab in view, 1K for one behind, then
	 * back to the events (keys, clicks, STREX) and the other tabs.  A busy
	 * tab could otherwise keep MShell away from them for seconds. */
	/* and no longer than 30 ms (100 ms for one behind): 8K of text take 12
	 * seconds to draw on an 8 MHz 68000, and what has been read should be
	 * seen before more is read, else the output comes in jerks.  Small
	 * pieces first, so the clock is looked at often enough; larger ones
	 * where that is quick. */
	long left = is_visible(s) ? 8192L : 1024L;
	long most = 256L, t0 = hz200(), t1;
	if (fd < 0) return 0;
	/* ASH: the user is typing while a command runs, so its output waits
	 * (the command stops when the pipe fills, as on the Amiga) */
	if (!s->child_gone && (s->held ||
	    (s->pk == P_ASH && !s->tty_mode && !s->raw_keys && s->cooked_len > 0))) return 0;
	while (left > 0) {
		n = Finstat(fd);
		if (n <= 0) break;
		if (n > most) n = most;
		if (n > left) n = left;
		n = Fread(fd, n, buf);
		mlog("session %ld: read %ld bytes from handle %ld\n", (long)(s - sess) + 1, n, fd, 0);
		if (n <= 0) break;
		rx_feed(s, buf, n);
		term_write(s, buf, n);
		total += n;
		left -= n;
		t1 = hz200() - t0;
		if (t1 >= (is_visible(s) ? 6 : 20)) break;
		most = t1 < 2 ? (long)sizeof buf : 256L;
	}
	st_bytes += total;
	return total;
}

/* fallback mode: we do the line editing and echo ourselves */
static void ash_flag(session *s, int sig);
static void cooked_key(session *s, int ascii)
{
	if (s->pk == P_ASH) {                               /* AmigaDOS keys */
		if (ascii == 4) { ash_flag(s, SIGQUIT); return; }   /* ^D: stop the script */
		if (ascii == 5) { ash_flag(s, SIGUSR1); return; }   /* ^E */
		if (ascii == 6) { ash_flag(s, SIGUSR2); return; }   /* ^F */
		if (ascii == 24) ascii = 21;                        /* ^X: cancel the line */
	}
	if (ascii == 3 || ascii == 26) {                    /* ^C ^Z */
		int sig = ascii == 3 ? SIGINT : SIGTSTP;
		if (s->child_pid > 0) { Pkill(-s->child_pid, sig); Pkill(s->child_pid, sig); }
		s->cooked_len = 0;
		term_puts(s, ascii == 3 ? "^C\r\n" : "^Z\r\n");
	} else if (ascii == '\r' || ascii == '\n') {
		s->b->cooked[s->cooked_len++] = '\n';
		send_bytes(s, s->b->cooked, s->cooked_len);
		s->cooked_len = 0;
		term_puts(s, "\r\n");
	} else if (ascii == 8 || ascii == 127) {
		if (s->cooked_len > 0) { s->cooked_len--; term_puts(s, "\b \b"); }
	} else if (ascii == 21) {
		while (s->cooked_len > 0) { s->cooked_len--; term_puts(s, "\b \b"); }
	} else if (ascii >= 32 && s->cooked_len < (int)sizeof s->b->cooked - 2) {
		char c = (char)ascii;
		s->b->cooked[s->cooked_len++] = c;
		term_write(s, &c, 1);
	}
}

/* ---------------------------------------------------------------- */
/* ASH: the AmigaDOS console's pause                                 */
/* ---------------------------------------------------------------- */
/* As on the Amiga, typing anything while a command runs holds its output
 * back; Backspace (to an empty line) or Ctrl-X lets it go on, and Return
 * too, keeping the line for the shell to run next.  Ctrl-C breaks,
 * Ctrl-D stops a script after its current command (the shell's SIGQUIT),
 * Ctrl-E and Ctrl-F set the other two flags (SIGUSR1, SIGUSR2) and
 * Ctrl-\ is end of file.  Not for programs that read keys one at a time
 * (vi, less): they put the terminal into raw or cbreak mode. */
static int ash_running(session *s)
{
	struct sgttyb sg;
	if (s->pk != P_ASH || s->child_gone || s->at_prompt) return 0;
	if (!s->tty_mode) return !s->raw_keys;
	if (Fcntl(s->master, (long)&sg, TIOCGETP) < 0) return 0;
	return !(sg.sg_flags & (0x0002 | 0x0010));          /* not CBREAK, RAW */
}

/* the flags go to the shell itself: it acts on them between commands */
static void ash_flag(session *s, int sig)
{
	if (s->child_pid > 0 && !s->child_gone) Pkill(s->child_pid, sig);
}

static void hold_erase(session *s)
{
	int cy = s->hold_cy - (int)(s->abs_top - s->hold_top);
	if (cy < 0) { cy = 0; s->cx = 0; }
	else s->cx = s->hold_cx;
	s->cy = cy;
	term_puts(s, "\033J");
}

static void hold_end(session *s)
{
	hold_erase(s);
	s->esc_state = s->hold_esc;
	s->held = 0;
	s->hold_len = 0;
}

/* a key for a running ASH command: 1 if it was dealt with here */
static int ash_key(session *s, int ascii)
{
	if (!s->held && !ash_running(s)) return 0;
	switch (ascii) {
	case 4: ash_flag(s, SIGQUIT); return 1;
	case 5: ash_flag(s, SIGUSR1); return 1;
	case 6: ash_flag(s, SIGUSR2); return 1;
	case 28: if (s->tty_mode) { send_bytes(s, "\004", 1); return 1; } return 0;
	}
	if (!s->tty_mode) return 0;                         /* pipes: cooked_key holds it */
	if (!s->held) {
		if (ascii < 32 || ascii == 127) return 0;       /* Return, ^C ...: the program's */
		s->held = 1;
		s->hold_len = 0;
		s->hold_top = s->abs_top;
		s->hold_cx = s->cx;
		s->hold_cy = s->cy;
		s->hold_esc = s->esc_state;                     /* the output may be in an escape */
		s->esc_state = 0;
	}
	if (ascii == 3) { hold_end(s); return 0; }          /* ^C: go on, and break */
	if (ascii == '\r' || ascii == '\n') {               /* go on; the line comes next */
		char b[sizeof s->b->hold + 1];
		int n = s->hold_len;
		memcpy(b, s->b->hold, n);
		b[n++] = '\r';
		hold_end(s);
		send_bytes(s, b, n);
		return 1;
	}
	if (ascii == 8 || ascii == 127) {
		if (s->hold_len > 0) s->hold_len--;
		if (!s->hold_len) { hold_end(s); return 1; }
		hold_erase(s);
		term_write(s, s->b->hold, s->hold_len);
		return 1;
	}
	if (ascii == 24 || ascii == 21) { hold_end(s); return 1; }   /* ^X: cancel, go on */
	if (ascii >= 32 && s->hold_len < (int)sizeof s->b->hold - 1) {
		char c = (char)ascii;
		s->b->hold[s->hold_len++] = c;
		term_write(s, &c, 1);
	}
	return 1;
}

/* ---------------------------------------------------------------- */
/* sessions and windows                                              */
/* ---------------------------------------------------------------- */
static void update_titles(win *w)
{
	session *s = cur_sess(w);
	int n = (int)(w - wins) + 1;
	if (!s) return;
	const char *k = s->kind[0] ? s->kind : APPNAME;
	if (s->title[0]) snprintf(w->title, sizeof w->title, " %s %d: %s ", k, n, s->title);
	else snprintf(w->title, sizeof w->title, " %s %d ", k, n);
	wind_set_str(w->wh, WF_NAME, w->title);
}

static session *new_session(win *w)
{
	session *s = 0;
	int i;
	for (i = 0; i < MAXSESS; i++) if (!sess[i].used) { s = &sess[i]; break; }
	if (!s) return 0;
	memset(s, 0, sizeof *s);
	s->chars = malloc((long)sb_lines * width);
	s->attrs = malloc((long)sb_lines * attr_w);
	s->dirty = malloc(max_rows + 1);
	s->b = calloc(1, sizeof *s->b);
	if (!s->chars || !s->attrs || !s->dirty || !s->b) {
		free(s->chars); free(s->attrs); free(s->dirty); free(s->b);
		s->b = 0;
		return 0;
	}
	memset(s->chars, ' ', (long)sb_lines * width);
	memset(s->attrs, 0, (long)sb_lines * attr_w);
	memset(s->dirty, 0, max_rows + 1);
	s->used = 1;
	s->win = w;
	s->wrap = s->curs_on = 1;
	s->drawn_cy = -1;
	s->rows = 25; s->cols = 80;
	s->filled = s->rows;
	s->master = s->to_child = s->from_child = -1;
	s->child_pid = -1;
	s->title[0] = 0;
	return s;
}

static void free_session(session *s)
{
	/* its colours leave the pens: a new tab that gets its number has its own */
	if (pal_applied == SID(s)) meagre_palette(0);
	stop_child(s);
	free(s->img); s->img = 0; s->img_ok = 0;
	img_total -= s->img_size; s->img_size = 0;
	free(s->chars); free(s->attrs); free(s->dirty); free(s->paste_buf); free(s->b);
	s->b = 0;
	s->used = 0;
}

static void mlog(const char *fmt, long a, long b, long c, long d);
/* ---- tab pictures: one plane each, whatever the screen's depth ----
 * Leaving a tab, its text area is copied from the screen a strip at a
 * time (vro_cpyfm), each strip turned into the standard form (vr_trnfm),
 * and every pixel that isn't the background kept as a 1.  Coming back,
 * vrt_cpyfm draws that plane in the tab's text and background colours.
 * Only copies by the VDI: nothing is drawn into memory, no screen format
 * is assumed (the standard form is the documented one). */
#define IMG_MAX 163840L                    /* at most this much per tab */
#define IMG_ALL 524288L                    /* and for all of them */
#define IMG_STRIP 8                        /* rows of pixels per strip */

static short *img_dev, *img_std;           /* one strip, screen and standard form */
static long img_strip_size;

/* what a tab's picture depends on besides its text */
static long img_sig(session *s)
{
	return ((long)look_gen << 20) ^ ((long)s->font_mode << 24) ^ ((long)s->gdos_id << 12) ^
	       ((long)s->gdos_pt << 4) ^ ((long)s->inverse << 1) ^ (long)s->mcol ^
	       ((long)s->view << 16) ^ ((long)s->sel_on << 3);
}

static void img_mfdb(MFDB *m, void *addr, short w, short h, short planes, short stand)
{
	m->fd_addr = addr;
	m->fd_w = (short)((w + 15) & ~15);
	m->fd_h = h;
	m->fd_wdwidth = (short)((w + 15) / 16);
	m->fd_stand = stand;
	m->fd_nplanes = planes;
	m->fd_r1 = m->fd_r2 = m->fd_r3 = 0;
}

/* a strip of the screen, x y w h, into img_std (standard form) */
static int img_grab(short x, short y, short w, short h)
{
	short planes = scr_planes > 0 ? scr_planes : 1, pxy[8];
	long need = (long)((w + 15) / 16) * 2L * h * planes;
	MFDB scr, dev, std;
	if (need > img_strip_size) {
		free(img_dev); free(img_std);
		img_dev = malloc(need); img_std = malloc(need);
		img_strip_size = img_dev && img_std ? need : 0;
		if (!img_strip_size) { free(img_dev); free(img_std); img_dev = img_std = 0; return 0; }
	}
	scr.fd_addr = 0;
	img_mfdb(&dev, img_dev, w, h, planes, 0);
	img_mfdb(&std, img_std, w, h, planes, 1);
	pxy[0] = x; pxy[1] = y; pxy[2] = x + w - 1; pxy[3] = y + h - 1;
	pxy[4] = 0; pxy[5] = 0; pxy[6] = w - 1; pxy[7] = h - 1;
	vro_cpyfm(vdih, S_ONLY, pxy, &scr, &dev);
	vr_trnfm(vdih, &dev, &std);
	return 1;
}

/* the tab in front, shown and up to date: its text area as one plane */
static void img_save(win *w, session *s)
{
	GRECT text;
	short planes = scr_planes > 0 ? scr_planes : 1;
	long need, bgval = 0;
	int wd, y0 = 0, r, c, found = 0, p, k;
	s->img_ok = 0;
	if (!tab_pictures || !unobscured(w) || s->held) return;
	if (w->geom_until) w->geom_until = 1;     /* now */
	if (s->all_dirty || s->scrolled || memchr(s->dirty, 1, s->rows)) refresh(s);
	text_area(w, &text);
	wd = (text.g_w + 15) / 16;
	need = (long)wd * 2L * text.g_h;
	if (need > IMG_MAX) return;
	if (!s->img || s->img_size != need) {
		if (img_total - s->img_size + need > IMG_ALL) return;
		free(s->img);
		img_total -= s->img_size;
		s->img = malloc(need);
		s->img_size = s->img ? need : 0;
		img_total += s->img_size;
		if (!s->img) return;
	}
	/* the background's value in screen memory: a blank cell's corner (VDI
	 * pens aren't the values stored) */
	for (r = 0; r < s->rows && !found; r++) {
		int lr = r - s->view;
		unsigned char *ch = line_ch(s, lr), *at = line_at(s, lr);
		long absl = s->abs_top + lr;
		for (c = 0; c < s->cols && c * cell_w < text.g_w; c++)
			if (ch[c] == ' ' && !AT_GET(at, c) && !is_sel(s, absl, c) && !(s->view == 0 && r == s->cy && c == s->cx)) {
				found = 1;
				break;
			}
		if (found) break;
	}
	if (!found) return;                      /* not a blank cell anywhere: redraw instead */
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);                  /* not the pointer in the picture */
	if (!img_grab(text.g_x + c * cell_w, text.g_y + r * cell_h, 16, 1)) goto out;
	for (p = 0; p < planes; p++)
		if ((unsigned short)img_std[p] & 0x8000) bgval |= 1L << p;
	s->img_inv = 0;
	if (planes == 1) {
		/* one plane already: a single copy into the picture (which pen
		 * the 1s are is noted, for drawing it back) */
		MFDB scr, mem;
		short pxy[8];
		scr.fd_addr = 0;
		img_mfdb(&mem, s->img, text.g_w, text.g_h, 1, 0);
		pxy[0] = text.g_x; pxy[1] = text.g_y; pxy[2] = text.g_x + text.g_w - 1; pxy[3] = text.g_y + text.g_h - 1;
		pxy[4] = 0; pxy[5] = 0; pxy[6] = text.g_w - 1; pxy[7] = text.g_h - 1;
		vro_cpyfm(vdih, S_ONLY, pxy, &scr, &mem);
		s->img_inv = bgval != 0;
		y0 = text.g_h;                       /* (no strips) */
	}
	for (; y0 < text.g_h; y0 += IMG_STRIP) {
		int h = text.g_h - y0 < IMG_STRIP ? text.g_h - y0 : IMG_STRIP, y;
		if (!img_grab(text.g_x, text.g_y + y0, text.g_w, h)) goto out;
		for (y = 0; y < h; y++) {
			unsigned short *o = (unsigned short *)s->img + (long)(y0 + y) * wd;
			for (k = 0; k < wd; k++) {
				unsigned short d = 0;
				for (p = 0; p < planes; p++) {
					unsigned short v = (unsigned short)img_std[((long)p * h + y) * wd + k];
					d |= (bgval >> p) & 1 ? (unsigned short)~v : v;   /* differs from the background */
				}
				o[k] = d;
			}
		}
		watch_button();
	}
	s->img_w = text.g_w; s->img_h = text.g_h;
	s->img_sig = img_sig(s);
	s->img_ok = 1;
	mlog("picture of tab %ld saved: %ldx%ld, %ld planes\n", (long)(s - sess) + 1, (long)text.g_w, (long)text.g_h, (long)planes);
out:
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
}

/* the tab's picture back, if it still shows what the tab holds; 1 if so */
static int img_show(win *w, session *s)
{
	GRECT text;
	MFDB scr, mem;
	short pxy[8], col[2];
	if (!tab_pictures || !s->img_ok || !s->img || s->img_sig != img_sig(s) || !unobscured(w)) return 0;
	text_area(w, &text);
	if (text.g_w != s->img_w || text.g_h != s->img_h) return 0;
	use_win(w);
	use_colours(w);
	scr.fd_addr = 0;
	img_mfdb(&mem, s->img, text.g_w, text.g_h, 1, 0);
	pxy[0] = 0; pxy[1] = 0; pxy[2] = text.g_w - 1; pxy[3] = text.g_h - 1;
	pxy[4] = text.g_x; pxy[5] = text.g_y; pxy[6] = text.g_x + text.g_w - 1; pxy[7] = text.g_y + text.g_h - 1;
	col[0] = s->img_inv ? bgc : fgc;
	col[1] = s->img_inv ? fgc : bgc;
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	vrt_cpyfm(vdih, MD_REPLACE, pxy, &mem, &scr, col);   /* the plane in the tab's colours */
	graf_mouse(M_ON, 0);
	wind_update(END_UPDATE);
	draw_tabbar(w);
	mlog("picture of tab %ld shown\n", (long)(s - sess) + 1, 0L, 0L, 0L);
	return 1;
}

static void switch_tab(win *w, int idx)
{
	session *s;
	int reshape, shown = 0;
	if (idx < 0 || idx >= w->ntabs) return;
	if (idx != w->cur && w->cur >= 0 && w->cur < w->ntabs && is_visible(w->tab[w->cur]))
		img_save(w, w->tab[w->cur]);          /* the tab we leave, as it looks */
	w->cur = idx;
	s = w->tab[idx];
	reshape = s->font_mode != w->lay_fm || s->gdos_id != w->lay_gid || s->gdos_pt != w->lay_gpt;
	s->activity = 0;
	s->all_dirty = 1;
	if (w->meagre != s->mcol) {
		w->meagre = s->mcol;
		if (w == pal_win && !w->meagre) { pal_win = 0; meagre_palette(0); }
	}
	w->last_slpos = w->last_slsize = -1;
	update_titles(w);
	watch_button();
	palette_for(w);
	watch_button();
	/* drawn once: a tab with another font (ASH beside MSH, say) is drawn
	 * by the reshape, which used to come before a second full redraw */
	if (reshape) {                            /* this tab's font: whole cells again */
		geom_no_redraw = 1;
		reshape_win(w);
		geom_no_redraw = 0;
	}
	if (img_show(w, s)) shown = 1;            /* unchanged: its picture back */
	else redraw_all(w);
	update_slider(w);
	s->all_dirty = 0;
	s->scrolled = 0;
	memset(s->dirty, 0, max_rows);
	s->drawn_cy = s->view == 0 ? s->cy : -1;
	s->drawn_cx = s->cx;
	if (shown && s->drawn_cy >= 0 && s->drawn_cy < s->rows) {
		/* the cursor's row drawn properly (ASH's orange cursor is a third
		 * colour, which one plane can't keep) */
		GRECT text, row;
		text_area(w, &text);
		row = text;
		row.g_y = text.g_y + s->drawn_cy * cell_h;
		row.g_h = cell_h;
		s->dirty[s->drawn_cy] = 1;
		redraw(w, &row, 1);
		s->dirty[s->drawn_cy] = 0;
	}
}

/* tabs in one window: as many as fit across the screen at TAB_MINC
 * characters each (5 on a 320-pixel screen), at most MAXTAB; a new
 * window takes more */
static int max_tabs(void)
{
	int n = desk_w / (TAB_MINC * tab_cw);
	return n < 2 ? 2 : n > MAXTAB ? MAXTAB : n;
}

static int add_tab(win *w)
{
	session *s;
	int had_bar = win_tabh(w) > 0;
	GRECT text;
	if (w->ntabs >= max_tabs()) {
		alert(1, AL_MAXTABS);
		return -1;
	}
	s = new_session(w);
	if (!s) {
		alert(1, AL_NOMEMSH);
		return -1;
	}
	s->pk = newtab_pk >= 0 ? newtab_pk : prog_from_cmdline ? P_OWN : pk_of_kind(shell_kind);
	newtab_pk = -1;
	s->font_mode = prof[s->pk].font_mode;            /* its shell's font, to start with */
	s->gdos_id = prof[s->pk].gdos_id;
	s->gdos_pt = prof[s->pk].gdos_pt;
	strcpy(s->b->startdir, newtab_dir);
	newtab_dir[0] = 0;
	w->tab[w->ntabs++] = s;
	w->cur = w->ntabs - 1;
	use_win(w);
	if (!had_bar && win_tabh(w) > 0) reshape_win(w);   /* tab bar appears */
	use_win(w);
	text_area(w, &text);
	resize_session(s, text.g_h / cell_h, text.g_w / cell_w);
	s->top_line = 0; s->abs_top = 0; s->filled = s->rows; s->cx = s->cy = 0;
	start_child(s);
	switch_tab(w, w->cur);
	return 0;
}

static void close_window(win *w);

static void close_tab(win *w, int idx)
{
	int i, had_bar = win_tabh(w) > 0;
	if (idx < 0 || idx >= w->ntabs) return;
	free_session(w->tab[idx]);
	for (i = idx; i < w->ntabs - 1; i++) w->tab[i] = w->tab[i + 1];
	w->ntabs--;
	if (w->ntabs == 0) { close_window(w); return; }
	if (w->cur >= w->ntabs) w->cur = w->ntabs - 1;
	if (had_bar && win_tabh(w) == 0) reshape_win(w);   /* tab bar goes away */
	switch_tab(w, w->cur);
}

static int any_window(void)
{
	int i;
	for (i = 0; i < MAXWIN; i++) if (wins[i].used) return 1;
	return 0;
}

static void close_window(win *w)
{
	while (w->ntabs > 0) { free_session(w->tab[--w->ntabs]); }
	wind_close(w->wh);
	wind_delete(w->wh);
	w->used = 0;
	if (!any_window()) quit();
}

/* Open an empty window, sized for profile pk.  at: where its outer
 * rectangle goes (its size too, if g_w and g_h are set), or 0 for the
 * middle of the screen, a little lower and to the right of the others. */
#define NO_POS (-32000)
static win *open_win(int pk, const GRECT *at)
{
	win *w = 0;
	GRECT r;
	int i, n = 0;
	for (i = 0; i < MAXWIN; i++) {
		if (!wins[i].used) { if (!w) w = &wins[i]; }
		else n++;
	}
	if (!w) {
		alert(1, AL_NOWIN);
		return 0;
	}
	memset(w, 0, sizeof *w);
	w->kind = vcon && !n ? 0 : wkind;         /* the first one is the console; more of them can be moved */
	w->wh = wind_create(w->kind, desk_x, desk_y, desk_w, desk_h);
	memset(w->glass, 0, sizeof w->glass);
	if (w->wh < 0) {
		alert(1, AL_AESWIN);
		return 0;
	}
	w->used = 1;
	w->meagre = 0;                    /* set by the first tab's shell */
	w->last_slpos = w->last_slsize = -1;
	load_prof(pk);
	w->lay_fm = req_fm; w->lay_gid = req_gid; w->lay_gpt = req_gpt;
	wind_calc(WC_BORDER, w->kind, desk_x, desk_y, 80 * cell_w, 25 * cell_h,
	          &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	if (at && at->g_w > 0 && at->g_h > 0) { r.g_w = at->g_w; r.g_h = at->g_h; }
	if (r.g_w > desk_w) r.g_w = desk_w;
	if (r.g_h > desk_h) r.g_h = desk_h;
	r.g_x = desk_x + (desk_w - r.g_w) / 2 + n * 16;
	r.g_y = desk_y + (desk_h - r.g_h) / 2 + n * 16;
	if (at && at->g_x != NO_POS) r.g_x = at->g_x;     /* NO_POS: NEWSHELL left it out */
	if (at && at->g_y != NO_POS) r.g_y = at->g_y;
	if (r.g_x + r.g_w > desk_x + desk_w) r.g_x = desk_x + desk_w - r.g_w;
	if (r.g_y + r.g_h > desk_y + desk_h) r.g_y = desk_y + desk_h - r.g_h;
	if (r.g_x < desk_x) r.g_x = desk_x;
	if (r.g_y < desk_y) r.g_y = desk_y;
	if (!w->kind) wind_calc(WC_BORDER, 0, desk_x, desk_y, desk_w, desk_h, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	snap(w, &r);
	sprintf(w->title, " %s %d ", APPNAME, (int)(w - wins) + 1);
	wind_set_str(w->wh, WF_NAME, w->title);
	wind_open(w->wh, r.g_x, r.g_y, r.g_w, r.g_h);
	w->geom_until = hz200() + 12;             /* drawn once, when the AES asks for it */
	return w;
}

static int new_window(void)
{
	win *w = open_win(prog_from_cmdline ? P_OWN : pk_of_kind(shell_kind), 0);
	if (!w) return -1;
	if (add_tab(w) < 0) { close_window(w); return -1; }
	return 0;
}

/* Move tab idx of window w, shell and all, into window `to` - or, with
 * to 0, into a new window at `at` (as open_win).  The shell goes on
 * running: only its window changes.  A window left with no tabs closes. */
static void move_tab(win *w, int idx, win *to, const GRECT *at)
{
	session *s;
	GRECT text;
	int i, had_bar;
	if (idx < 0 || idx >= w->ntabs || to == w) return;
	if (!to && w->ntabs < 2 && !at) return;       /* it has a window to itself */
	if (to && to->ntabs >= max_tabs()) {
		alert(1, AL_MAXTABS);
		return;
	}
	s = w->tab[idx];
	if (!to) {
		if (w->ntabs < 2) {
			/* the only tab: just move its window */
			GRECT r;
			wind_get(w->wh, WF_CURRXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
			r.g_x = at->g_x; r.g_y = at->g_y;
			if (r.g_x + r.g_w > desk_x + desk_w) r.g_x = desk_x + desk_w - r.g_w;
			if (r.g_y + r.g_h > desk_y + desk_h) r.g_y = desk_y + desk_h - r.g_h;
			if (r.g_x < desk_x) r.g_x = desk_x;
			if (r.g_y < desk_y) r.g_y = desk_y;
			apply_geometry(w, &r);
			return;
		}
		to = open_win(s->pk, at);
		if (!to) return;
	}

	/* out of the old window */
	had_bar = win_tabh(w) > 0;
	for (i = idx; i < w->ntabs - 1; i++) w->tab[i] = w->tab[i + 1];
	w->ntabs--;
	if (w->ntabs == 0) {
		wind_close(w->wh);
		wind_delete(w->wh);
		w->used = 0;
		if (pal_win == w) pal_win = 0;
		if (pending_newtab == w) pending_newtab = 0;
	} else {
		if (w->cur >= w->ntabs) w->cur = w->ntabs - 1;
		if (had_bar && win_tabh(w) == 0) reshape_win(w);   /* tab bar goes away */
		switch_tab(w, w->cur);
	}

	/* into the new one, as its current tab */
	had_bar = win_tabh(to) > 0;
	s->win = to;
	s->sel_on = 0;
	to->tab[to->ntabs++] = s;
	if (to->ntabs == 1) to->cur = 0;
	switch_tab(to, to->ntabs - 1);
	if (!had_bar && win_tabh(to) > 0) reshape_win(to);   /* tab bar appears */
	use_win(to);
	text_area(to, &text);
	resize_session(s, text.g_h / cell_h, text.g_w / cell_w);
	s->all_dirty = 1;
	to->last_slpos = to->last_slsize = -1;
	update_titles(to);
	wind_set(to->wh, WF_TOP, 0, 0, 0, 0);
	palette_for(to);
	redraw_all(to);
	update_slider(to);
}

/* File > Tab to new window: the top window's tab, a little below it */
static void split_tab(win *w)
{
	GRECT r;
	if (!w || w->ntabs < 2) return;
	wind_get(w->wh, WF_CURRXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	r.g_x += 16;
	r.g_y += 16;
	move_tab(w, w->cur, 0, &r);
}

/* A tab dragged out of the tab bar: dropped on another MShell window it
 * joins that window's tabs; dropped anywhere else (the desktop, another
 * program's window) it gets a window of its own there. */
static void drag_tab(win *w, int idx, const GRECT *tab)
{
	short ex, ey, mx, my, mb, ks;
	short h;
	GRECT cur, work;
	win *to;
	/* only while the button is still held: an AES can take the next
	 * click as the end of a drag that began after the button went up,
	 * and that click is then lost (switching tabs took two or three) */
	graf_mkstate(&mx, &my, &mb, &ks);
	if (!(mb & 1)) return;
	wind_update(BEG_MCTRL);
	graf_mouse(FLAT_HAND, 0);
	graf_dragbox(tab->g_w, tab->g_h, tab->g_x, tab->g_y,
	             desk_x, desk_y, desk_w, desk_h, &ex, &ey);
	graf_mouse(ARROW, 0);
	wind_update(END_MCTRL);
	graf_mkstate(&mx, &my, &mb, &ks);
	if (ex - tab->g_x < 4 && tab->g_x - ex < 4 && ey - tab->g_y < 4 && tab->g_y - ey < 4)
		return;                                     /* hardly moved: just a click */
	get_work(w, &work);
	if (mx >= work.g_x && mx < work.g_x + work.g_w && my >= work.g_y && my < work.g_y + work.g_h) {
		/* still in its own window: on the tab bar, the tab moves to where
		 * it was dropped (the tabs between shift up one) */
		GRECT text;
		int tw, to_idx, i;
		session *s;
		text_area(w, &text);
		if (w->ntabs < 2 || my >= text.g_y) return;
		tw = work.g_w / w->ntabs;
		if (tw > TAB_MAXC * tab_cw) tw = TAB_MAXC * tab_cw;
		to_idx = (mx - work.g_x) / tw;
		if (to_idx >= w->ntabs) to_idx = w->ntabs - 1;   /* past the last: to the end */
		if (to_idx == idx) return;
		s = w->tab[idx];
		if (to_idx > idx) for (i = idx; i < to_idx; i++) w->tab[i] = w->tab[i + 1];
		else for (i = idx; i > to_idx; i--) w->tab[i] = w->tab[i - 1];
		w->tab[to_idx] = s;
		w->cur = to_idx;
		update_titles(w);
		draw_tabbar(w);
		return;
	}
	h = wind_find(mx, my);
	to = h > 0 ? find_win(h) : 0;
	if (to && to != w) { move_tab(w, idx, to, 0); return; }
	/* a new window whose tab bar is about where the tab was dropped */
	wind_get(w->wh, WF_CURRXYWH, &cur.g_x, &cur.g_y, &cur.g_w, &cur.g_h);
	cur.g_x = ex - (work.g_x - cur.g_x);
	cur.g_y = ey - (work.g_y - cur.g_y);
	move_tab(w, idx, 0, &cur);
}

/* ---------------------------------------------------------------- */
/* clipboard                                                         */
/* ---------------------------------------------------------------- */
static void clip_file(char *path)
{
	char dir[256];
	size_t n;
	dir[0] = 0;
	scrp_read(dir);
	if (!dir[0]) {
		long map = Drvmap();
		strcpy(dir, (map & 4) ? "C:\\CLIPBRD" : "A:\\CLIPBRD");
		(void)Dcreate(dir);
		scrp_write(dir);
	}
	n = strlen(dir);
	/* some programs store the file name, not just the folder */
	if (n > 4 && dir[n - 4] == '.') {
		char *b = strrchr(dir, '\\');
		if (b) b[1] = 0;
		n = strlen(dir);
	}
	if (n && dir[n - 1] != '\\') strcat(dir, "\\");
	sprintf(path, "%sSCRAP.TXT", dir);
}

static void copy_selection(session *s)
{
	long l1, l2, l;
	int c1, c2;
	char path[300];
	FILE *f;
	if (!s || !s->sel_on) return;
	sel_range(s, &l1, &c1, &l2, &c2);
	if (l1 < oldest_line(s)) { l1 = oldest_line(s); c1 = 0; }
	clip_file(path);
	f = fopen(path, "wb");
	if (!f) {                       /* the AES has a name for the folder, but nobody made it */
		char *b = strrchr(path, '\\');
		if (b) {
			*b = 0;
			(void)Dcreate(path);
			*b = '\\';
			f = fopen(path, "wb");
		}
	}
	if (!f) {
		alert(1, AL_CLIP);
		return;
	}
	for (l = l1; l <= l2; l++) {
		unsigned char *ch = line_ch(s, (int)(l - s->abs_top));
		int a = (l == l1) ? c1 : 0, b = (l == l2) ? c2 : s->cols - 1;
		if (b >= width) b = width - 1;
		while (b >= a && ch[b] == ' ') b--;
		if (b >= a) fwrite(ch + a, 1, b - a + 1, f);
		if (l < l2) fputs("\r\n", f);
	}
	fclose(f);
}

static void paste_clipboard(session *s)
{
	char path[300];
	FILE *f;
	long n, i, j;
	if (!s || s->child_gone) return;
	clip_file(path);
	f = fopen(path, "rb");
	if (!f) return;
	free(s->paste_buf);
	s->paste_buf = malloc(32768L);
	if (!s->paste_buf) { fclose(f); return; }
	n = fread(s->paste_buf, 1, 32767L, f);
	fclose(f);
	/* CR LF and LF become CR, as if typed */
	for (i = j = 0; i < n; i++) {
		char c = s->paste_buf[i];
		if (c == '\r' && i + 1 < n && s->paste_buf[i + 1] == '\n') continue;
		if (c == '\n') c = '\r';
		s->paste_buf[j++] = c;
	}
	s->paste_len = j;
	s->paste_pos = 0;
}

/* ---------------------------------------------------------------- */
/* drag and drop: files and folders dropped on a window are typed     */
/* into its shell as paths, in that shell's own form                  */
/* ---------------------------------------------------------------- */
/* The desktop (or Thing, Jinnee, a file manager) sends AP_DRAGDROP
 * (MultiTOS and MagiC: the data comes through U:\PIPE\DRAGDROP.xx) or,
 * from an AV server, VA_DRAGACCWIND with a pointer to the names.  Both
 * give TOS paths, separated by spaces, folders ending in '\', names
 * with spaces in single quotes ('' for a quote).  A drop on a tab in the
 * tab bar goes to that tab, anywhere else to the window's current tab. */
#define AP_DRAGDROP    63
#define AV_PROTOKOLL   0x4700
#define VA_PROTOSTATUS 0x4701
#define VA_DRAGACCWIND 0x4725
#define DD_OK   0
#define DD_NAK  1
#define DD_EXT  2

static void dd_add(char *out, long max, long *n, const char *t)
{
	while (*t && *n < max - 1) out[(*n)++] = *t++;
	out[*n] = 0;
}

/* is the path (TOS form, no trailing '\') a folder? */
static int dd_isdir(const char *tos)
{
	long a;
	if (tos[0] && tos[1] == ':' && !tos[2]) return 1;           /* "C:" */
	a = Fattrib(tos, 0, 0);
	return a >= 0 && (a & 0x10);
}

/* one dropped path (TOS form) in the form of the tab's shell */
static void dd_path(session *s, const char *tos, char *out, long max, long *n)
{
	char p[300], q[340], *c;
	int dir = 0, letter = 0, lower = 1, k = 0;
	const char *rest;
	long len;
	snprintf(p, sizeof p, "%s", tos);
	len = (long)strlen(p);
	if (len > 3 && p[len - 1] == '\\') { p[--len] = 0; dir = 1; }
	else if (len == 3 && p[1] == ':' && p[2] == '\\') { p[2] = 0; dir = 1; }
	else dir = dd_isdir(p);
	if (isalpha((unsigned char)p[0]) && p[1] == ':') { letter = toupper((unsigned char)p[0]); rest = p + 2; }
	else rest = p;
	if (*rest == '\\') rest++;
	for (c = p; *c; c++) if (islower((unsigned char)*c)) lower = 0;   /* all capitals: a TOS file system */
	if (lower && Dpathconf(p, 3) > 12) lower = 0;   /* a drive with long names: as it is */

	switch (s->pk) {
	case P_ASH:                               /* DH0:Folder/File (A: B: are DF0: DF1:) */
		if (letter == 'A' || letter == 'B') k = snprintf(q, sizeof q, "DF%d:", letter - 'A');
		else if (letter >= 'C' && letter <= 'L') k = snprintf(q, sizeof q, "DH%d:", letter - 'C');
		else if (letter) k = snprintf(q, sizeof q, "%c:", letter);
		for (; *rest && k < (int)sizeof q - 1; rest++) q[k++] = *rest == '\\' ? '/' : *rest;
		q[k] = 0;
		if (strchr(q, ' ')) { dd_add(out, max, n, "\""); dd_add(out, max, n, q); dd_add(out, max, n, "\""); }
		else dd_add(out, max, n, q);
		return;
	case P_VSH: {                             /* C:[FOLDER.SUB]FILE.TXT, folders C:[FOLDER.SUB] */
		const char *base = rest, *e;
		for (e = rest; *e; e++) if (*e == '\\') base = e + 1;
		if (dir) base = rest + strlen(rest);  /* the whole path is the folder */
		k = snprintf(q, sizeof q, "%c:[", letter ? letter : 'C');
		if (base == rest) k += snprintf(q + k, sizeof q - k, "000000");
		for (e = rest; e < base && *e && k < (int)sizeof q - 2; e++) {
			if (*e == '\\') { if (e[1] && e + 1 < base) q[k++] = '.'; }
			else q[k++] = (char)toupper((unsigned char)*e);
		}
		/* drop the '.' left before the name */
		if (k > 0 && q[k - 1] == '.') k--;
		q[k++] = ']';
		for (e = base; *e && k < (int)sizeof q - 1; e++) q[k++] = (char)toupper((unsigned char)*e);
		q[k] = 0;
		dd_add(out, max, n, q);
		return;
	}
	case P_DOS:
	case P_CPM:                               /* the TOS path (CPM: for MOUNT d: path) */
		if (letter) k = snprintf(q, sizeof q, "%c:\\", letter);
		k += snprintf(q + k, sizeof q - k, "%s", rest);
		if (strchr(q, ' ')) { dd_add(out, max, n, "\""); dd_add(out, max, n, q); dd_add(out, max, n, "\""); }
		else dd_add(out, max, n, q);
		return;
	default: {                                /* MSH: /c/folder/file, folders end in '/' */
		int quote = 0;
		if (letter) k = snprintf(q, sizeof q, "/%c", tolower(letter));
		if (letter == 'U') k = 0;             /* U:\X is /X */
		if (*rest || !letter) q[k++] = '/';
		for (; *rest && k < (int)sizeof q - 2; rest++) {
			char ch = *rest == '\\' ? '/' : *rest;
			if (lower) ch = (char)tolower((unsigned char)ch);
			if (strchr(" \t'\"$&;|<>()*?[]`!#~{}\\", ch)) quote = 1;
			q[k++] = ch;
		}
		if (dir && k > 1 && q[k - 1] != '/') q[k++] = '/';
		q[k] = 0;
		if (quote) {
			dd_add(out, max, n, "'");
			for (c = q; *c; c++) {
				char one[2];
				one[0] = *c; one[1] = 0;
				dd_add(out, max, n, *c == '\'' ? "'\\''" : one);
			}
			dd_add(out, max, n, "'");
		} else dd_add(out, max, n, q);
		return;
	}
	}
}

/* type the dropped names (a drag and drop ARGS list) into a tab */
static void dd_type(session *s, const char *list)
{
	char name[300], *out;
	long n = 0, max = 4096, old = 0;
	const char *c = list;
	if (!s || s->child_gone || !list) return;
	if (s->paste_buf) old = s->paste_len - s->paste_pos;     /* a paste still going: add to it */
	out = malloc(max + old);
	if (!out) return;
	if (old) { memcpy(out, s->paste_buf + s->paste_pos, old); }
	while (*c) {
		int k = 0;
		while (*c == ' ') c++;
		if (!*c) break;
		if (*c == '\'') {                     /* 'name with spaces', '' is a quote */
			for (c++; *c; c++) {
				if (*c == '\'') { if (c[1] == '\'') c++; else { c++; break; } }
				if (k < (int)sizeof name - 1) name[k++] = *c;
			}
		} else while (*c && *c != ' ') { if (k < (int)sizeof name - 1) name[k++] = *c; c++; }
		name[k] = 0;
		if (!k) continue;
		dd_path(s, name, out + old, max, &n);
		dd_add(out + old, max, &n, " ");
	}
	if (!n) { free(out); return; }
	free(s->paste_buf);
	s->paste_buf = out;
	s->paste_len = old + n;
	s->paste_pos = 0;
}

/* the tab a drop at (mx, my) is for: one in the tab bar, else the current one */
static session *dd_target(win *w, short mx, short my)
{
	GRECT text, work;
	text_area(w, &text);
	if (my < text.g_y && w->ntabs > 1) {
		int tw;
		get_work(w, &work);
		tw = work.g_w / w->ntabs;
		if (tw > TAB_MAXC * tab_cw) tw = TAB_MAXC * tab_cw;
		if (mx >= work.g_x && mx - work.g_x < tw * w->ntabs) {
			int idx = (mx - work.g_x) / tw;
			switch_tab(w, idx);
		}
	}
	return cur_sess(w);
}

/* AP_DRAGDROP: msg[7] names the pipe U:\PIPE\DRAGDROP.xx */
static void dd_receive(win *w, short *msg)
{
	char pipe[24], hdr[256], types[33];
	long fd, size;
	short hlen;
	unsigned char reply;
	session *s;
	sprintf(pipe, "U:\\PIPE\\DRAGDROP.%c%c", (char)((msg[7] >> 8) & 0xff), (char)(msg[7] & 0xff));
	fd = Fopen(pipe, 2);
	if (fd < 0) return;
	s = w ? dd_target(w, msg[4], msg[5]) : 0;
	reply = s ? DD_OK : DD_NAK;
	memset(types, 0, sizeof types);
	memcpy(types, "ARGS", 4);                 /* the only kind we take */
	Fwrite((short)fd, 1, &reply);
	if (!s) { Fclose((short)fd); return; }
	Fwrite((short)fd, 32, types);
	for (;;) {
		if (Fread((short)fd, 2, &hlen) != 2 || hlen < 8) break;
		memset(hdr, 0, sizeof hdr);
		if (hlen <= (short)sizeof hdr) {
			if (Fread((short)fd, hlen, hdr) != hlen) break;
		} else {                              /* keep what fits, skip the rest */
			long left = hlen - (long)sizeof hdr;
			char skip[64];
			if (Fread((short)fd, sizeof hdr, hdr) != (long)sizeof hdr) break;
			while (left > 0) {
				long k = left > (long)sizeof skip ? (long)sizeof skip : left;
				if (Fread((short)fd, k, skip) != k) break;
				left -= k;
			}
		}
		size = ((long)(unsigned char)hdr[4] << 24) | ((long)(unsigned char)hdr[5] << 16) |
		       ((long)(unsigned char)hdr[6] << 8) | (long)(unsigned char)hdr[7];
		if (!memcmp(hdr, "ARGS", 4) && size > 0 && size < 32768L) {
			char *data = malloc(size + 1);
			reply = data ? DD_OK : DD_NAK;
			Fwrite((short)fd, 1, &reply);
			if (data) {
				if (Fread((short)fd, size, data) == size) {
					data[size] = 0;
					dd_type(s, data);
				}
				free(data);
			}
			break;
		}
		reply = DD_EXT;                       /* not that: ask for another kind */
		Fwrite((short)fd, 1, &reply);
	}
	Fclose((short)fd);
}

/* AV: tell the AV server (AVSERVER=name, e.g. Thing) we take VA_DRAGACCWIND */
static char *av_name;
static short av_server = -1;
static void av_register(void)
{
	char srv[12], *e = getenv("AVSERVER");
	short id, m[8];
	int i;
	if (!e || !*e) return;
	for (i = 0; i < 8; i++) srv[i] = *e ? (char)toupper((unsigned char)*e++) : ' ';
	srv[8] = 0;
	id = appl_find(srv);
	if (id < 0) return;
	if (!av_name) {                           /* global memory: the server reads it */
		av_name = (char *)Mxalloc(16, 0x23);
		if ((long)av_name == -32L || !av_name) av_name = (char *)Malloc(16);
		if ((long)av_name <= 0) { av_name = 0; return; }
		strcpy(av_name, "MSHELL  ");
	}
	m[0] = AV_PROTOKOLL; m[1] = ap_id; m[2] = 0;
	m[3] = 0x0010;                            /* bit 4: we understand quoted names */
	m[4] = m[5] = 0;
#ifdef __LP64__
	m[6] = (short)(SYSTEM_ADDRESS(av_name) >> 16); m[7] = (short)SYSTEM_ADDRESS(av_name);
#else
	m[6] = (short)((long)av_name >> 16); m[7] = (short)(long)av_name;
#endif
	appl_write(id, 16, m);
	av_server = id;
}

/* leaving: tell the AV server */
static void av_exit(void)
{
	short m[8];
	if (av_server < 0) return;
	m[0] = 0x4736; m[1] = ap_id; m[2] = 0; m[3] = ap_id;    /* AV_EXIT */
	m[4] = m[5] = m[6] = m[7] = 0;
	appl_write(av_server, 16, m);
}

/* send the next piece of a paste */
static void pump_paste(session *s)
{
	long n;
	if (!s->paste_buf) return;
	n = s->paste_len - s->paste_pos;
	if (n > 64) n = 64;
	if (n > 0) {
		if (s->tty_mode) send_bytes(s, s->paste_buf + s->paste_pos, n);
		else {
			long i;
			for (i = 0; i < n; i++) cooked_key(s, (unsigned char)s->paste_buf[s->paste_pos + i]);
		}
		s->paste_pos += n;
	}
	if (s->paste_pos >= s->paste_len) {
		free(s->paste_buf);
		s->paste_buf = 0;
	}
}

static void clear_selection(session *s)
{
	if (s && s->sel_on) {
		s->sel_on = 0;
		s->all_dirty = 1;
		refresh(s);
	}
}

static void select_all(session *s)
{
	if (!s) return;
	s->sel_on = 1;
	s->sel_al = oldest_line(s); s->sel_ac = 0;
	s->sel_bl = s->abs_top + s->rows - 1; s->sel_bc = s->cols - 1;
	s->all_dirty = 1;
	refresh(s);
}

/* mouse position -> absolute line / column of session s */
static void mouse_cell(win *w, session *s, short mx, short my, long *line, int *col)
{
	GRECT text;
	int r, c;
	use_win(w);
	text_area(w, &text);
	c = (mx - text.g_x) / cell_w;
	r = (my - text.g_y) / cell_h;
	if (my < text.g_y) r = -1;
	if (c < 0) c = 0;
	if (c >= s->cols) c = s->cols - 1;
	if (r < 0) r = 0;
	if (r >= s->rows) r = s->rows - 1;
	*line = s->abs_top + r - s->view;
	*col = c;
}

static int is_word_char(unsigned char c) { return c > ' ' && !strchr("\"'()<>[]{}|;", c); }

static void mouse_select(win *w, short mx, short my, short clicks, short kstate)
{
	session *s = cur_sess(w);
	GRECT text;
	long line;
	int col;
	short mb, ks;

	if (!s) return;
	text_area(w, &text);

	/* click in the tab bar: switch tab */
	if (my < text.g_y && w->ntabs > 1) {
		GRECT work;
		int tw;
		get_work(w, &work);
		tw = work.g_w / w->ntabs;
		if (tw > TAB_MAXC * tab_cw) tw = TAB_MAXC * tab_cw;
		if (mx - work.g_x < tw * w->ntabs) {
			int idx = (mx - work.g_x) / tw;
			GRECT tab;
			short bx, by;
			int drag = 0;
			long t0 = hz200();                     /* when the button went down */
			switch_tab(w, idx);
			/* held down for a moment (a third of a second): the flat hand,
			 * and the tab can be dragged off.
			 * An ordinary click, however the mouse moves during it, only
			 * switches - a drag begun by moving alone could swallow the
			 * next click. */
			if (!replaying) {
				for (;;) {
					graf_mkstate(&bx, &by, &mb, &ks);
					if (!(mb & 1)) break;
					if (hz200() - t0 >= 60) { drag = 1; break; }   /* 300 ms */
					evnt_timer(10);
				}
			}
			if (drag) {
				tab.g_x = work.g_x + idx * tw;
				tab.g_y = work.g_y;
				tab.g_w = tw;
				tab.g_h = tab_h;
				drag_tab(w, idx, &tab);
			}
		} else new_shell_popup(mx, my);          /* the empty part of the bar: New shell... */
		return;
	}

	mouse_cell(w, s, mx, my, &line, &col);
	if (clicks >= 2) {
		/* double click: select a word */
		unsigned char *ch = line_ch(s, (int)(line - s->abs_top));
		int a = col, b = col;
		if (!is_word_char(ch[col])) return;
		while (a > 0 && is_word_char(ch[a - 1])) a--;
		while (b < s->cols - 1 && is_word_char(ch[b + 1])) b++;
		s->sel_on = 1;
		s->sel_al = s->sel_bl = line;
		s->sel_ac = a; s->sel_bc = b;
		s->all_dirty = 1;
		refresh(s);
		return;
	}
	if ((kstate & 3) && s->sel_on) {
		s->sel_bl = line; s->sel_bc = col;      /* shift-click extends */
	} else {
		int was = s->sel_on;
		s->sel_on = 0;
		s->sel_al = s->sel_bl = line;
		s->sel_ac = s->sel_bc = col;
		if (was) { s->all_dirty = 1; refresh(s); }
	}
	/* drag */
	if (replaying) return;                    /* (a button that is down now is another press) */
	wind_update(BEG_MCTRL);
	for (;;) {
		long nl;
		int nc;
		graf_mkstate(&mx, &my, &mb, &ks);
		if (!(mb & 1)) break;
		use_win(w);
		if (my < text.g_y && s->view < s->filled - s->rows) set_view(s, s->view + 1);
		else if (my >= text.g_y + s->rows * cell_h && s->view > 0) set_view(s, s->view - 1);
		mouse_cell(w, s, mx, my, &nl, &nc);
		if (nl != s->sel_bl || nc != s->sel_bc || !s->sel_on) {
			if (nl != s->sel_al || nc != s->sel_ac) s->sel_on = 1;
			s->sel_bl = nl; s->sel_bc = nc;
			s->all_dirty = 1;
			refresh(s);
		}
		evnt_timer(20L);
	}
	wind_update(END_MCTRL);
}

/* ---------------------------------------------------------------- */
/* settings: environment for the shells, saved in MSHELL.INF         */
/* ---------------------------------------------------------------- */
static const char *s_key[S_COUNT] = {
	"PATH", "HOME", "MANPATH", "PAGER", "SHELLPRG", "STARTDIR", "EXTRA"
};

/* Default settings: the shell's PATH and MANPATH are MSHELL's own
 * folders, wherever it was started from, and are not
 * inherited from the desktop's environment.  MSHELL.INF (written by the
 * Environment dialog) overrides them. */
#define INSTALL_DIR "C:\\APPS\\MSHELL"

static void own_folder(char *to, const char *name)
{
	if (app_dir[0] && app_dir[1] == ':' && strlen(app_dir) + strlen(name) <= SLEN) sprintf(to, "%s%s", app_dir, name);
	else sprintf(to, "%s\\%s", INSTALL_DIR, name);
}

static void settings_from_env(void)
{
	const char *home = getenv("HOME");
	int k;
	own_folder(settings[S_PATH], "BIN");
	own_folder(settings[S_MANPATH], "MAN");
	strncpy(settings[S_HOME], home ? home : "", SLEN);
	settings[S_HOME][SLEN] = 0;
	strcpy(settings[S_PAGER], "less");
	/* every shell starts from these, with its own look */
	for (k = 0; k < NPROF; k++) {
		profile *p = &prof[k];
		memset(p, 0, sizeof *p);
		memcpy(p->set, settings, sizeof settings);
		p->font_mode = -1;                       /* decided at start-up */
		p->gdos_id = 1;
		p->gdos_pt = 10;
		memcpy(p->pal, k == P_VSH ? vms_pal12 : k == P_CPM ? cpm_pal12 : k == P_DOS ? dos_pal12 : pal_wb13, sizeof p->pal);
		p->cols = k == P_ASH || k == P_VSH || k == P_CPM || k == P_DOS;
	}
}

/* which settings an MSHELL.INF gave for each shell */
enum { G_FONT = 1, G_GDOS = 2, G_INV = 4, G_COLS = 8, G_PAL = 16, G_ENV = 64 };
static int prof_given[NPROF];

/* one per-shell key of MSHELL.INF into profile k */
static int prof_key(int k, const char *key, const char *val)
{
	profile *p = &prof[k];
	int i;
	for (i = 0; i < S_COUNT; i++)
		if (!strcmp(key, s_key[i])) {
			strncpy(p->set[i], val, SLEN); p->set[i][SLEN] = 0;
			prof_given[k] |= G_ENV;
			return 1;
		}
	if (!strcmp(key, "FONT")) { p->font_mode = atoi(val); prof_given[k] |= G_FONT; return 1; }
	if (!strcmp(key, "GDOSFONT")) { p->gdos_id = atoi(val); prof_given[k] |= G_GDOS; return 1; }
	if (!strcmp(key, "GDOSPT")) { p->gdos_pt = atoi(val); prof_given[k] |= G_GDOS; return 1; }
	if (!strcmp(key, "INVERSE")) { p->inverse = atoi(val) != 0; prof_given[k] |= G_INV; return 1; }
	if (!strcmp(key, "MEAGRECOLOURS") || !strcmp(key, "COLOURS")) { p->cols = atoi(val) != 0; prof_given[k] |= G_COLS; return 1; }
	if (!strcmp(key, "MEAGREPALETTE") || !strcmp(key, "PALETTE")) {
		unsigned a, b2, c, d;
		if (sscanf(val, "%x,%x,%x,%x", &a, &b2, &c, &d) == 4) {
			p->pal[0] = a & 0xfff; p->pal[1] = b2 & 0xfff; p->pal[2] = c & 0xfff; p->pal[3] = d & 0xfff;
			prof_given[k] |= G_PAL;
		}
		return 1;
	}
	/* the colour themes of older versions: accepted and left alone */
	if (!strcmp(key, "THEME") || !strcmp(key, "THEMECOLOURS")) return 1;
	return 0;
}

static void load_inf(void)
{
	FILE *f = fopen(inf_path, "r");
	char line[400];
	int k, have_kind = 0;
	if (!f) {
		/* settings saved before the rename: MSTERM.INF (saving writes
		 * MSHELL.INF from then on) */
		char old[300];
		sprintf(old, "%sMSTERM.INF", app_dir);
		f = fopen(old, "r");
	}
	if (!f) return;
	while (fgets(line, sizeof line, f)) {
		char *eq, *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		if (line[0] == '#' || !(eq = strchr(line, '='))) continue;
		*eq++ = 0;
		for (k = 1; k < NPROF; k++)
			if (!strncmp(line, prof_tag[k], strlen(prof_tag[k]))) break;
		if (k < NPROF) { prof_key(k, line + strlen(prof_tag[k]), eq); continue; }
		if (prof_key(P_MSH, line, eq)) continue;
		if (!strcmp(line, "SCROLLBACK")) sb_lines = atoi(eq);
		if (!strcmp(line, "MEAGREFONT")) { strncpy(ff_path, eq, sizeof ff_path - 1); ff_path[sizeof ff_path - 1] = 0; }
		if (!strcmp(line, "MEAGREFONTDOUBLE")) ff_dbl_pref = atoi(eq);
		if (!strcmp(line, "PTY")) use_pty = atoi(eq) != 0;
		else if (!strcmp(line, "PICTURES")) tab_pictures = atoi(eq) != 0;
		else if (!strcmp(line, "BOOST")) pri_boost = atoi(eq) < 0 ? 0 : atoi(eq) > 10 ? 10 : atoi(eq);
		if (!strcmp(line, "DEBUG")) debug_log = atoi(eq) != 0;
		if (!strcmp(line, "LANG")) { strncpy(lang, eq, sizeof lang - 1); lang[sizeof lang - 1] = 0; }
		if (!strcmp(line, "ASHUNIX")) ash_unix = atoi(eq) != 0;
		if (!strcmp(line, "PERSONALITY")) {
			shell_kind = !strcasecmp(eq, "meagre") ? SH_ASH : !strcasecmp(eq, "own") ? SH_OWN :
			             !strcasecmp(eq, "vms") ? SH_VSH : !strcasecmp(eq, "cpm") ? SH_CPM : !strcasecmp(eq, "dos") ? SH_DOS : SH_MSH;
			have_kind = 1;
		}
	}
	fclose(f);
	/* saved when it was in C:\APPS\MSHELL, or by a version that took that for granted */
	for (k = 0; k < NPROF; k++) {
		if (!strcasecmp(prof[k].set[S_PATH], INSTALL_DIR "\\BIN")) own_folder(prof[k].set[S_PATH], "BIN");
		if (!strcasecmp(prof[k].set[S_MANPATH], INSTALL_DIR "\\MAN")) own_folder(prof[k].set[S_MANPATH], "MAN");
	}
	/* older MSHELL.INF files: one set of settings for every shell */
	for (k = 1; k < NPROF; k++) {
		profile *p = &prof[k], *m = &prof[P_MSH];
		if (!(prof_given[k] & G_ENV)) memcpy(p->set, m->set, sizeof p->set);
		if (!(prof_given[k] & G_FONT) && k != P_ASH) p->font_mode = m->font_mode;
		if (!(prof_given[k] & G_GDOS)) { p->gdos_id = m->gdos_id; p->gdos_pt = m->gdos_pt; }
		if (!(prof_given[k] & G_INV)) p->inverse = m->inverse;
		if (k == P_ASH && !(prof_given[k] & G_PAL) && (prof_given[P_MSH] & G_PAL)) memcpy(p->pal, m->pal, sizeof p->pal);
	}
	/* (MEAGRECOLOURS=1 of an older file meant "MeagRE colours in new windows") */
	if (!have_kind && prof[P_MSH].set[S_SHELL][0]) shell_kind = SH_OWN;
}

static int save_inf(void)
{
	FILE *f = fopen(inf_path, "w");
	int i, k;
	store_prof();
	if (!f) return -1;
	fprintf(f, "# MSHELL.INF - settings for MShell\n");
	fprintf(f, "# plain keys: MSH (and anything not given for the others);\n");
	fprintf(f, "# ASH.x, VSH.x, CPM.x, DOS.x and OWN.x: the settings of those shells\n");
	fprintf(f, "SCROLLBACK=%d\nPTY=%d\nBOOST=%d\n", sb_lines, use_pty, pri_boost);
	fprintf(f, "MEAGREFONT=%s\nMEAGREFONTDOUBLE=%d\n", ff_path, ff_dbl_pref);
	if (lang[0]) fprintf(f, "LANG=%s\n", lang);
	fprintf(f, "PERSONALITY=%s\n", shell_kind == SH_ASH ? "meagre" : shell_kind == SH_OWN ? "own" :
	        shell_kind == SH_VSH ? "vms" : shell_kind == SH_CPM ? "cpm" : shell_kind == SH_DOS ? "dos" : "mint");
	fprintf(f, "ASHUNIX=%d\n", ash_unix);
	for (k = 0; k < NPROF; k++) {
		profile *p = &prof[k];
		const char *t = prof_tag[k];
		fprintf(f, "%s", k ? "\n" : "");
		for (i = 0; i < S_COUNT; i++) fprintf(f, "%s%s=%s\n", t, s_key[i], p->set[i]);
		fprintf(f, "%sFONT=%d\n%sGDOSFONT=%d\n%sGDOSPT=%d\n%sINVERSE=%d\n", t, p->font_mode, t, p->gdos_id,
		        t, p->gdos_pt, t, p->inverse);
		fprintf(f, "%s%s=%d\n", t, k ? "COLOURS" : "MEAGRECOLOURS", p->cols);
		fprintf(f, "%s%s=%03X,%03X,%03X,%03X\n", t, k ? "PALETTE" : "MEAGREPALETTE",
		        p->pal[0], p->pal[1], p->pal[2], p->pal[3]);
	}
	fclose(f);
	return 0;
}

static void apply_settings_for(int k)
{
	char extra[SLEN + 1], *p, *tok;
	profile *pr = &prof[k];
	int i;
	for (i = 0; i <= S_PAGER; i++) {
		if (pr->set[i][0]) setenv(s_key[i], pr->set[i], 1);
		else unsetenv(s_key[i]);
	}
	setenv("MSH_PERSONALITY", k == P_ASH ? "meagre" : k == P_VSH ? "vms" : k == P_CPM ? "cpm" : k == P_DOS ? "dos" : "mint", 1);
	strcpy(extra, pr->set[S_EXTRA]);
	for (p = extra; (tok = strtok(p, " ")) != 0; p = 0) {
		char *eq = strchr(tok, '=');
		if (eq && eq != tok) { *eq = 0; setenv(tok, eq + 1, 1); }
	}
	if (!prog_from_cmdline) {
		const char *env = getenv("MSHELL");
		if (k == P_OWN && pr->set[S_SHELL][0]) strcpy(prog, pr->set[S_SHELL]);
		else if (k == P_ASH) sprintf(prog, "%sASH.TTP", app_dir);
		else if (k == P_VSH) sprintf(prog, "%sVSH.TTP", app_dir);
		else if (k == P_CPM) sprintf(prog, "%sCPM.TTP", app_dir);
		else if (k == P_DOS) sprintf(prog, "%sDOS.TTP", app_dir);
		else if (env && *env) { strncpy(prog, env, sizeof prog - 1); prog[sizeof prog - 1] = 0; }
		else sprintf(prog, "%sMSH.TTP", app_dir);
	}
}

/* --- the Environment dialog --- */
static char d_text[S_COUNT][SLEN + 1];

static void setup_env_dialog(void)
{
	int i;
	for (i = 0; i < S_COUNT; i++) {
		TEDINFO *t = dlg[DL_F0 + i].ob_spec.tedinfo;
		t->te_ptext = d_text[i];
		t->te_txtlen = SLEN + 1;
	}
}

static void restart_session(session *s);

/* the Shell buttons, in profile order */
static const int env_radio[NPROF] = { DL_PMINT, DL_PMEAGRE, DL_PVMS, DL_PCPM, DL_PDOS, DL_POWN };
static const int env_kind[NPROF] = { SH_MSH, SH_ASH, SH_VSH, SH_CPM, SH_DOS, SH_OWN };
static profile env_ed[NPROF];             /* the settings being edited */

static void env_to_dialog(int k)
{
	int i;
	for (i = 0; i < NPROF; i++) dlg[env_radio[i]].ob_state = i == k ? SELECTED : 0;
	for (i = 0; i < S_COUNT; i++) strcpy(d_text[i], env_ed[k].set[i]);
	/* the built-in fonts; none is lit while a GDOS or MeagRE font is in use */
	dlg[DL_FSYS].ob_state = env_ed[k].font_mode == FONT_SYS ? SELECTED : 0;
	dlg[DL_FSYS8].ob_state = env_ed[k].font_mode == FONT_SYS8 ? SELECTED : 0;
	dlg[DL_F6X8].ob_state = env_ed[k].font_mode == FONT_6X8 ? SELECTED : 0;
}

static void env_from_dialog(int k)
{
	int i;
	for (i = 0; i < S_COUNT; i++) strcpy(env_ed[k].set[i], d_text[i]);
	if (dlg[DL_FSYS].ob_state & SELECTED) env_ed[k].font_mode = FONT_SYS;
	else if (dlg[DL_FSYS8].ob_state & SELECTED) env_ed[k].font_mode = FONT_SYS8;
	else if (dlg[DL_F6X8].ob_state & SELECTED) env_ed[k].font_mode = FONT_6X8;
}

/* File > Environment...: the shell of the current tab (and of new tabs),
 * and each shell's own settings - clicking a Shell button shows that
 * shell's.  OK with another shell chosen switches the tab to it. */
static void env_dialog(void)
{
	short x, y, w, h, btn;
	int i, k, shown, need_restart;
	use_win(top_win());
	store_prof();
	memcpy(env_ed, prof, sizeof env_ed);
	shown = cur_sess(top_win()) ? cur_sess(top_win())->pk : pk_of_kind(shell_kind);
	env_to_dialog(shown);
	dlg[DL_ASHUNIX].ob_state = ash_unix ? SELECTED : 0;
	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);
	form_center(dlg, &x, &y, &w, &h);
	form_dial(FMD_START, 0, 0, 0, 0, x, y, w, h);
	objc_draw(dlg, DL_BOX, 8, x, y, w, h);
	for (;;) {
		btn = form_do(dlg, DL_F0) & 0x7fff;
		for (k = 0; k < NPROF; k++) if (btn == env_radio[k]) break;
		if (k == NPROF) break;
		/* another shell: keep what was typed for this one, show that one's */
		if (k != shown) {
			for (i = 0; i < NPROF; i++) dlg[env_radio[i]].ob_state = i == shown ? SELECTED : 0;
			env_from_dialog(shown);
			shown = k;
			env_to_dialog(shown);
			objc_draw(dlg, DL_BOX, 8, x, y, w, h);
		}
	}
	dlg[btn].ob_state &= ~SELECTED;
	form_dial(FMD_FINISH, 0, 0, 0, 0, x, y, w, h);
	wind_update(END_MCTRL);
	wind_update(END_UPDATE);
	if (btn == DL_CANCEL) return;

	env_from_dialog(shown);
	shell_kind = env_kind[shown];
	if (shell_kind == SH_OWN && !env_ed[P_OWN].set[S_SHELL][0]) alert(1, AL_OWNSHELL);
	{
		/* only a change to what the shell in the top window was started
		 * with (its environment, or the Unix commands for ASH and VSH)
		 * is a reason to offer a restart */
		session *ts = cur_sess(top_win());
		int au = (dlg[DL_ASHUNIX].ob_state & SELECTED) != 0;
		need_restart = ts && (memcmp(env_ed[ts->pk].set, prof[ts->pk].set, sizeof prof[0].set) != 0 ||
		                      (au != ash_unix && (ts->pk == P_ASH || ts->pk == P_VSH || ts->pk == P_CPM || ts->pk == P_DOS)));
		ash_unix = au;
	}
	{
		int font_changed[NPROF];
		for (k = 0; k < NPROF; k++) font_changed[k] = env_ed[k].font_mode != prof[k].font_mode;
		memcpy(prof, env_ed, sizeof prof);
		cur_pk = -1;                          /* the globals from the new settings */
		for (k = 0; k < NPROF; k++) {
			/* a shell's font: its tabs that have no font of their own */
			if (!font_changed[k]) continue;
			for (i = 0; i < MAXSESS; i++)
				if (sess[i].used && sess[i].pk == k && !sess[i].own_font) sess[i].font_mode = prof[k].font_mode;
		}
		use_win(top_win());
		for (k = 0; k < NPROF; k++) if (font_changed[k]) prof_changed(k);
	}
	if (btn == DL_SAVE && save_inf() < 0)
		alert(1, AL_INF);
	{
		win *tw = top_win();
		session *ts = cur_sess(tw);
		if (ts && ts->pk != shown) {
			/* another shell for this tab: start it now, in its own font */
			short ofm = ts->font_mode, ogid = ts->gdos_id, ogpt = ts->gdos_pt;
			ts->pk = shown;
			restart_session(ts);       /* (its shell's font and colours, unless chosen for it) */
			palette_for(tw);
			if (ts->font_mode != ofm || ts->gdos_id != ogid || ts->gdos_pt != ogpt) reshape_win(tw);
			else redraw_all(tw);
		} else if (need_restart) restart_session(ts);   /* the new settings at once */
	}
}


/* ---------------------------------------------------------------- */
/* GDOS font dialog                                                  */
/* ---------------------------------------------------------------- */
static char fd_name_txt[34], fd_size_txt[16], fd_kind_txt[48];

static void setup_font_dialog(void)
{
	fdlg[FD_NAME].ob_spec.free_string = fd_name_txt;
	fdlg[FD_SIZE].ob_spec.free_string = fd_size_txt;
	fdlg[FD_KIND].ob_spec.free_string = fd_kind_txt;
}

/* next size the font really has, upwards (dir 1) or downwards (dir -1) */
static short step_size(short id, short pt, int dir)
{
	short d, got, p;
	vst_font(vdih, id);
	for (p = pt + dir; p >= 4 && p <= 72; p += dir) {
		got = vst_point(vdih, p, &d, &d, &d, &d);
		if (dir > 0 ? got > pt : got < pt) return got;
	}
	return pt;
}

static void fd_update(int idx, short pt)
{
	short d;
	strncpy(fd_name_txt, font_names[idx], 29);
	fd_name_txt[29] = 0;
	sprintf(fd_size_txt, fstr(FS_PT), pt);
	vst_font(vdih, font_ids[idx]);
	vst_point(vdih, pt, &d, &d, &d, &d);
	{
		char of[32];
		sprintf(of, fstr(FS_FONTOF), idx + 1, nfonts);
		sprintf(fd_kind_txt, "%.18s %.26s", fstr(ascii_fixed() ? FS_FIXED : FS_PROP), of);
	}
}

static void fd_redraw(int obj)
{
	short x, y;
	objc_offset(fdlg, obj, &x, &y);
	objc_draw(fdlg, FD_BOX, 8, x - 2, y - 2, fdlg[obj].ob_width + 4, fdlg[obj].ob_height + 4);
}

static void font_dialog(void)
{
	short x, y, w, h, btn;
	int idx;
	short pt;

	use_win(top_win());                   /* the GDOS font of the tab in front */

	if (!gdos_ok) {
		alert(1, AL_NOGDOS);
		return;
	}
	graf_mouse(BUSYBEE, 0);
	load_gdos_fonts();
	graf_mouse(ARROW, 0);
	if (!nfonts) {
		alert(1, AL_NOFONTS);
		return;
	}
	idx = font_index(gdos_id);
	if (idx < 0) idx = 0;
	pt = gdos_pt;
	vst_font(vdih, font_ids[idx]);
	{
		short d;
		pt = vst_point(vdih, pt, &d, &d, &d, &d);
	}
	fd_update(idx, pt);

	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);
	form_center(fdlg, &x, &y, &w, &h);
	form_dial(FMD_START, 0, 0, 0, 0, x, y, w, h);
	objc_draw(fdlg, FD_BOX, 8, x, y, w, h);
	for (;;) {
		short d;
		btn = form_do(fdlg, 0) & 0x7fff;
		if (btn == FD_PREV || btn == FD_NEXT) {
			idx = (idx + (btn == FD_NEXT ? 1 : nfonts - 1)) % nfonts;
			vst_font(vdih, font_ids[idx]);
			pt = vst_point(vdih, pt, &d, &d, &d, &d);
		} else if (btn == FD_MINUS || btn == FD_PLUS) {
			pt = step_size(font_ids[idx], pt, btn == FD_PLUS ? 1 : -1);
		} else break;
		fd_update(idx, pt);
		fd_redraw(FD_NAME);
		fd_redraw(FD_SIZE);
		fd_redraw(FD_KIND);
		evnt_timer(150L);                    /* touch-exit buttons repeat */
	}
	fdlg[btn].ob_state &= ~SELECTED;
	form_dial(FMD_FINISH, 0, 0, 0, 0, x, y, w, h);
	wind_update(END_MCTRL);
	wind_update(END_UPDATE);
	text_font();
	if (btn != FD_OK) return;
	gdos_id = font_ids[idx];
	gdos_pt = pt;
	set_font(FONT_GDOS);
}

/* ---------------------------------------------------------------- */
/* actions                                                           */
/* ---------------------------------------------------------------- */
static void restart_session(session *s)
{
	if (!s) return;
	stop_child(s);
	s->child_gone = 0;
	s->cooked_len = 0;
	s->raw_keys = 0;
	s->rev = 0; s->esc_state = 0;
	free(s->paste_buf);
	s->paste_buf = 0;
	/* a fresh terminal: the old screen goes into the scroll-back */
	if (s->cy > 0 || s->cx > 0) {
		int i, n = s->cy + 1;
		for (i = 0; i < n; i++) scroll_up(s);
	}
	s->cx = s->cy = 0;
	s->osc_len = 0;
	s->wrap = 1; s->curs_on = 1;
	s->view = 0;
	s->sel_on = 0;
	s->scrolled = 0;
	s->title[0] = 0;
	term_puts(s, "\033p");
	term_puts(s, fstr(TM_RESTARTED));
	term_puts(s, "\033q\r\n");
	start_child(s);
	/* redraw the whole window: tab bar, title, text and slider */
	if (s->win && is_visible(s)) {
		s->win->last_slpos = s->win->last_slsize = -1;
		update_titles(s->win);
		palette_for(s->win);
		redraw_all(s->win);
		memset(s->dirty, 0, max_rows);
		s->all_dirty = 0;
		s->drawn_cy = s->cy;
		s->drawn_cx = s->cx;
		update_slider(s->win);
	} else if (s->win) {
		update_titles(s->win);
		draw_tabbar(s->win);
		refresh(s);
	}
}

static void clear_scrollback(session *s)
{
	if (!s) return;
	s->img_ok = 0;
	s->filled = s->rows;
	s->view = 0;
	s->sel_on = 0;
	if (s->win) {
		s->win->last_slpos = s->win->last_slsize = -1;
		s->all_dirty = 1;
		refresh(s);
	}
}

static void rx_close_port(void);

static void quit(void)
{
	int i;
	rx_close_port();
	av_exit();
	for (i = 0; i < MAXSESS; i++) if (sess[i].used) stop_child(&sess[i]);
	for (i = 0; i < MAXWIN; i++)
		if (wins[i].used) { wind_close(wins[i].wh); wind_delete(wins[i].wh); }
	meagre_palette(0);                       /* the desktop's colours back */
	menu_bar(menu, 0);
	rsrc_free();
	if (fonts_loaded) vst_unload_fonts(vdih, 0);
	v_clsvwk(vdih);
	appl_exit();
	exit(0);
}

static void confirm_quit(void)
{
	int i, n = 0;
	for (i = 0; i < MAXSESS; i++) if (sess[i].used && !sess[i].child_gone) n++;
	if (n > 1 && alert(2, AL_QUIT) != 1)
		return;
	quit();
}

static void about(void)
{
	short x, y, w, h, btn;
	adlg[AB_MODE].ob_spec.tedinfo->te_ptext = (char *)fstr(use_pty ? FS_AB_PTY : FS_AB_PIPE);
	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);
	form_center(adlg, &x, &y, &w, &h);
	form_dial(FMD_START, 0, 0, 0, 0, x, y, w, h);
	objc_draw(adlg, AB_BOX, 8, x, y, w, h);
	btn = form_do(adlg, 0) & 0x7fff;
	adlg[btn].ob_state &= ~SELECTED;
	form_dial(FMD_FINISH, 0, 0, 0, 0, x, y, w, h);
	wind_update(END_MCTRL);
	wind_update(END_UPDATE);
}

/* ---------------------------------------------------------------- */
/* sessions: sets of windows and tabs, saved to and opened from a file */
/* ---------------------------------------------------------------- */
/*
 * A session file (*.MSS) is text:
 *   WINDOW x y w h current-tab
 *   TAB shell own-colours folder      (shell: MSH ASH VSH CPM DOS OWN)
 * one WINDOW line followed by its TAB lines, for each window.  The folder
 * is where the tab's shell was (shells report it at their prompt), so the
 * session opens where you left off.  DEFAULT.MSS next to MSHELL.PRG is
 * opened when MShell starts.
 */
static const char *pk_name[NPROF] = { "MSH", "ASH", "VSH", "CPM", "DOS", "OWN" };

static int pk_from_name(const char *n)
{
	int k;
	for (k = 0; k < NPROF; k++) if (!strcasecmp(n, pk_name[k])) return k;
	return P_MSH;
}

/* the file selector, for a *.MSS file: 1 = chosen (full name in out) */
static int pick_session(char *out, int max, int title, const char *defname)
{
	static char dir[300], name[256];          /* (long names: 256 each) */
	short btn = 0;
	char *bs;
	if (!dir[0]) sprintf(dir, "%s*.MSS", app_dir);
	if (defname && !name[0]) strcpy(name, defname);
	if (!fsel_exinput(dir, name, &btn, (char *)fstr(title)) || btn != 1 || !name[0]) return 0;
	snprintf(out, max, "%s", dir);
	bs = strrchr(out, '\\');
	if (bs) bs[1] = 0;
	else out[0] = 0;
	/* no extension on the name (the part after its last dot, any case):
	 * .MSS added, if there's room for it on the drive */
	if (!strrchr(name, '.')) {
		long lim = Dpathconf(out[0] ? out : ".", 3);
		if (lim > 12 || (long)strlen(name) <= 8) strcat(name, ".MSS");
	}
	if (strlen(out) + strlen(name) >= (size_t)max) return 0;
	strcat(out, name);
	return 1;
}

static int save_session_file(const char *path)
{
	FILE *f = fopen(path, "w");
	int i, t;
	if (!f) return -1;
	fprintf(f, "# MShell session: WINDOW x y w h current-tab, then TAB shell colours folder\n"
	           "# and COLOURS background text - cursor ($RGB) inverse for each tab,\n"
	           "# FONT mode gdos-font gdos-size for a tab whose font was chosen for it\n");
	for (i = 0; i < MAXWIN; i++) {
		win *w = &wins[i];
		short x, y, ww, hh;
		if (!w->used) continue;
		wind_get(w->wh, WF_CURRXYWH, &x, &y, &ww, &hh);
		fprintf(f, "WINDOW %d %d %d %d %d\n", x, y, ww, hh, w->cur);
		for (t = 0; t < w->ntabs; t++) {
			session *s = w->tab[t];
			const char *dir = s->b->cwd[0] ? s->b->cwd : s->b->startdir;
			fprintf(f, "TAB %s %d %s\n", pk_name[s->pk], s->mcol ? 1 : 0, dir);
			fprintf(f, "COLOURS %03X %03X %03X %03X %d\n", s->pal[0], s->pal[1], s->pal[2], s->pal[3], s->inverse);
			if (s->own_font) fprintf(f, "FONT %d %d %d\n", s->font_mode, s->gdos_id, s->gdos_pt);
		}
	}
	return fclose(f) == 0 ? 0 : -1;
}

/* open a session's windows (as well as those already open): how many */
static int open_session_file(const char *path)
{
	FILE *f = fopen(path, "r");
	char line[300];
	win *w = 0;
	int cur = 0, opened = 0;
	if (!f) return -1;
	while (fgets(line, sizeof line, f)) {
		char *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		if (!strncmp(line, "WINDOW ", 7)) {
			GRECT r;
			int x, y, ww, hh;
			if (w && w->ntabs) switch_tab(w, cur < w->ntabs ? cur : 0);
			w = 0;
			if (sscanf(line + 7, "%d %d %d %d %d", &x, &y, &ww, &hh, &cur) < 4) continue;
			r.g_x = (short)x; r.g_y = (short)y; r.g_w = (short)ww; r.g_h = (short)hh;
			w = open_win(P_MSH, &r);
			if (w) opened++;
		} else if (!strncmp(line, "TAB ", 4) && w) {
			char kind[8];
			int cols = 0, n = 0;
			session *s;
			if (sscanf(line + 4, "%7s %d %n", kind, &cols, &n) < 2) continue;
			newtab_pk = pk_from_name(kind);
			snprintf(newtab_dir, sizeof newtab_dir, "%s", n ? line + 4 + n : "");
			if (add_tab(w) < 0) { newtab_dir[0] = 0; continue; }
			s = w->tab[w->ntabs - 1];
			if (n_colours >= 4) {
				s->own_look = 1;
				s->mcol = cols ? SID(s) : 0;
				if (is_visible(s)) { w->meagre = s->mcol; redraw_all(w); }
			}
		} else if (!strncmp(line, "FONT ", 5) && w && w->ntabs) {
			/* the last tab's own font (shown when its tab is) */
			session *s = w->tab[w->ntabs - 1];
			int fm, gid, gpt;
			if (sscanf(line + 5, "%d %d %d", &fm, &gid, &gpt) == 3 && fm >= FONT_SYS && fm <= FONT_FILE &&
			    !(fm == FONT_FILE && !ff_loaded) && !(fm == FONT_GDOS && !gdos_ok)) {
				s->font_mode = (short)fm; s->gdos_id = (short)gid; s->gdos_pt = (short)gpt;
				s->own_font = 1;
				if (is_visible(s)) reshape_win(w); else layout_win(w);
			}
		} else if (!strncmp(line, "COLOURS ", 8) && w && w->ntabs) {
			/* the last tab's own colours */
			session *s = w->tab[w->ntabs - 1];
			unsigned int c[4];
			int inv = -1;
			if (sscanf(line + 8, "%x %x %x %x %d", &c[0], &c[1], &c[2], &c[3], &inv) >= 4) {
				int k;
				for (k = 0; k < 4; k++) s->pal[k] = (unsigned short)(c[k] & 0xfff);
				if (inv >= 0) { s->inverse = inv != 0; if (is_visible(s)) inverse = s->inverse; }
				if (s->mcol && pal_applied == s->mcol) meagre_palette(s->mcol);
				if (is_visible(s)) redraw_all(w);
			}
		}
	}
	fclose(f);
	if (w && w->ntabs) switch_tab(w, cur < w->ntabs ? cur : 0);
	/* a window that got no tabs closes again */
	{
		int i;
		for (i = 0; i < MAXWIN; i++)
			if (wins[i].used && wins[i].ntabs == 0) {
				wind_close(wins[i].wh);
				wind_delete(wins[i].wh);
				wins[i].used = 0;
				opened--;
			}
	}
	update_palette();
	return opened;
}

static void open_session(void)
{
	char path[400];
	if (!pick_session(path, sizeof path, TM_SESOPEN, 0)) return;
	if (open_session_file(path) < 0) alert(1, AL_SESREAD);
}

/* a file changed on a drive: the desktop's windows on it shown again
 * (SH_WDRAW, word 3 the drive, 0 = A:, -1 = all) */
static void tell_desktop(const char *path)
{
	short msg[8];
	memset(msg, 0, sizeof msg);
	msg[0] = 72;                              /* SH_WDRAW */
	msg[1] = ap_id;
	msg[3] = (path && isalpha((unsigned char)path[0]) && path[1] == ':')
	         ? (short)(toupper((unsigned char)path[0]) - 'A') : -1;
	if (_AESversion >= 0x0400) shel_write(7, 0, 0, (char *)msg, NULL);   /* to every program */
	else appl_write(0, 16, msg);              /* (single TOS: the desktop) */
}

static void save_session(void)
{
	char path[400];
	if (!pick_session(path, sizeof path, TM_SESSAVE, "DEFAULT.MSS")) return;
	if (save_session_file(path) < 0) alert(1, AL_SESWRITE);
	else tell_desktop(path);
}

static void next_tab(win *w, int dir)
{
	if (!w || w->ntabs < 2) return;
	switch_tab(w, (w->cur + dir + w->ntabs) % w->ntabs);
}

/* show a popup menu (a G_BOX of n G_STRING lines, pt[1..n], text set)
 * at the mouse, laying it out first: the AES's own popup where it has
 * one (AES 4, MagiC), else a simple one of ours.  Returns the line
 * chosen (1..n), or 0. */
/* the last popup, for STREX's LASTMENU: where it was opened, the line
 * chosen (0: none) and where the mouse was when it closed */
static short lm_x, lm_y, lm_first, lm_choice, lm_cx, lm_cy;

static int run_popup(OBJECT *pt, int n, short mx, short my, int first)
{
	static int has_popup = -1;
	short cw, ch, d, wch = 0;
	int i, choice = -1;
	/* every button up first: the AES's popup takes a button still down
	 * from the click before (choosing in the job menu's first part, say)
	 * as dragging onto a line, and chose whatever was under the mouse
	 * as soon as it went up */
	for (i = 0; i < 300; i++) {
		short b, k, x, y;
		graf_mkstate(&x, &y, &b, &k);
		if (!(b & 3)) break;
		evnt_timer(10);
	}
	if (has_popup < 0) {
		/* menu_popup: AES 4.0 and up, or an AES that says so (MagiC) */
		short a = 0, b = 0, c = 0, e = 0;
		has_popup = _AESversion >= 0x0400;
		if (!has_popup && appl_find("?AGI") == 0 && appl_getinfo(9, &a, &b, &c, &e)) has_popup = b != 0;
	}
	graf_handle(&cw, &ch, &d, &d);
	for (i = 1; i <= n; i++) {
		short l = (short)strlen(pt[i].ob_spec.free_string);
		if (l > wch) wch = l;
	}
	/* the box round them */
	memset(&pt[0], 0, sizeof pt[0]);
	pt[0].ob_type = G_BOX;
	pt[0].ob_spec.index = 0x00FF1100L;          /* 1-pixel border, white inside */
	pt[0].ob_next = -1;
	pt[0].ob_head = 1;
	pt[0].ob_tail = (short)n;
	pt[0].ob_width = (short)((wch + 1) * cw);
	pt[0].ob_height = (short)(n * ch);
	for (i = 1; i <= n; i++) {
		pt[i].ob_next = (short)(i < n ? i + 1 : 0);
		pt[i].ob_head = pt[i].ob_tail = -1;
		pt[i].ob_x = 0;
		pt[i].ob_y = (short)((i - 1) * ch);
		pt[i].ob_width = pt[0].ob_width;
		pt[i].ob_height = ch;
		pt[i].ob_flags = i == n ? LASTOB : 0;
	}

	if (has_popup) {
		MENU m, out;
		m.mn_tree = pt;
		m.mn_menu = 0;
		m.mn_item = (short)first;
		m.mn_scroll = SCROLL_NO;
		m.mn_keystate = 0;
		memset(&out, 0, sizeof out);
		if (menu_popup(&m, mx, my, &out) && out.mn_tree == pt) choice = out.mn_item;
	} else {
		/* our own: shown at the mouse until the next click */
		/* placed as the AES places its own: the first item at the mouse */
		short x = mx, y = (short)(my - (first - 1) * ch), bx, by, bb, bk;
		if (x + pt[0].ob_width > desk_x + desk_w) x = desk_x + desk_w - pt[0].ob_width;
		if (y + pt[0].ob_height > desk_y + desk_h) y = desk_y + desk_h - pt[0].ob_height;
		if (x < desk_x) x = desk_x;
		if (y < desk_y) y = desk_y;
		pt[0].ob_x = x; pt[0].ob_y = y;
		wind_update(BEG_UPDATE);
		wind_update(BEG_MCTRL);
		form_dial(FMD_START, 0, 0, 0, 0, x - 2, y - 2, pt[0].ob_width + 4, pt[0].ob_height + 4);
		objc_draw(pt, 0, 1, x - 2, y - 2, pt[0].ob_width + 4, pt[0].ob_height + 4);
		evnt_button(1, 1, 0, &bx, &by, &bb, &bk);        /* the button that opened it, up */
		evnt_button(1, 1, 1, &bx, &by, &bb, &bk);        /* the choice */
		choice = objc_find(pt, 0, 1, bx, by);
		evnt_button(1, 1, 0, &bx, &by, &bb, &bk);
		form_dial(FMD_FINISH, 0, 0, 0, 0, x - 2, y - 2, pt[0].ob_width + 4, pt[0].ob_height + 4);
		wind_update(END_MCTRL);
		wind_update(END_UPDATE);
	}
	{
		short b, k;
		lm_x = mx; lm_y = my; lm_first = (short)first;
		graf_mkstate(&lm_cx, &lm_cy, &b, &k);
		lm_choice = (short)(choice < 1 || choice > n ? 0 : choice);
	}
	if (choice < 1 || choice > n || (pt[choice].ob_state & DISABLED)) return 0;
	return choice;
}

/* Right-click on a tab: the job manager for an MSH tab - its jobs (the
 * shell reports them at its prompt, OSC 777;jobs), and for the one
 * picked: bring it to the foreground, continue it in the background, or
 * kill it, by typing fg/bg/kill %n into the shell.  (A right-click in
 * the text does the same for the tab in front.)  Only for shells that
 * report jobs (MSH with job control: not under MagiC, which has none),
 * and only at the prompt (greyed otherwise). */
#define JB_MAX 9
static void jobs_popup(win *w, int idx, short mx, short my)
{
	static OBJECT pt[JB_MAX + 3];
	static char txt[JB_MAX + 3][52];
	int ids[JB_MAX], stopped[JB_MAX], nj = 0, n, i, c;
	char cmd[80];
	const char *p;
	session *s;
	if (!w || idx < 0 || idx >= w->ntabs) return;
	s = w->tab[idx];
	if (!s || s->child_gone || !s->b->jobs_known) return;
	if (idx != w->cur) switch_tab(w, idx);

	/* the list: "id R|S command", RS (036) between */
	n = 0;
	memset(pt, 0, sizeof pt);
	snprintf(txt[++n], sizeof txt[0], " %s", fstr(FS_JB_HEAD));
	pt[n].ob_state = DISABLED;
	for (p = s->b->jobs; *p && nj < JB_MAX; ) {
		const char *e = strchr(p, '\036');
		int len = e ? (int)(e - p) : (int)strlen(p), id = atoi(p);
		const char *q = strchr(p, ' ');
		if (id > 0 && q && q - p < len) {
			int st = q[1] == 'S';
			const char *c2 = q + 3 <= p + len ? q + 3 : p + len;
			ids[nj] = id;
			stopped[nj] = st;
			int room = narrow ? 14 : 30;        /* the command: what fits on the screen */
			snprintf(txt[++n], sizeof txt[0], "   [%d] %-9s %.*s ", id, fstr(st ? FS_JB_STOP : FS_JB_RUN),
			         (int)(p + len - c2) > room ? room : (int)(p + len - c2), c2);
			if (!s->at_prompt) pt[n].ob_state = DISABLED;
			nj++;
		}
		p = e ? e + 1 : p + len;
	}
	if (!nj) {
		snprintf(txt[++n], sizeof txt[0], "   %s ", fstr(FS_JB_NONE));
		pt[n].ob_state = DISABLED;
	}
	for (i = 1; i <= n; i++) { pt[i].ob_type = G_STRING; pt[i].ob_spec.free_string = txt[i]; }
	c = run_popup(pt, n, mx, my, nj ? 2 : 1);
	if (c < 2 || !nj) return;
	i = c - 2;

	/* what to do with it */
	memset(pt, 0, sizeof pt);
	snprintf(txt[1], sizeof txt[0], " [%d] ", ids[i]);
	pt[1].ob_state = DISABLED;
	snprintf(txt[2], sizeof txt[0], "   %s (fg) ", fstr(FS_JB_FG));
	snprintf(txt[3], sizeof txt[0], "   %s (bg) ", fstr(FS_JB_BG));
	if (!stopped[i]) pt[3].ob_state = DISABLED;
	snprintf(txt[4], sizeof txt[0], "   %s (kill) ", fstr(FS_JB_KILL));
	for (n = 1; n <= 4; n++) { pt[n].ob_type = G_STRING; pt[n].ob_spec.free_string = txt[n]; }
	c = run_popup(pt, 4, mx, my, 2);
	if (c < 2 || !s->at_prompt) return;
	/* ^E ^U: whatever was typed on the line goes, then the command */
	snprintf(cmd, sizeof cmd, "\005\025%s %%%d\r", c == 2 ? "fg" : c == 3 ? "bg" : "kill", ids[i]);
	if (s->tty_mode || s->raw_keys) send_bytes(s, cmd, (long)strlen(cmd));
	else { for (i = 0; cmd[i]; i++) cooked_key(s, (unsigned char)cmd[i]); refresh(s); }
}

/* a right-click: on a tab, its job manager; in the text, the current tab's */
static void right_click(short mx, short my)
{
	short wh = wind_find(mx, my);
	win *w = find_win(wh);
	GRECT text, work;
	int tw, k;
	short bx, by, bb, bk;
	if (!w || !w->ntabs) return;
	/* the menu opens once the button is let go (a click), so it always
	 * waits for a click to choose, whichever popup the AES has */
	for (k = 0; k < 150; k++) {
		graf_mkstate(&bx, &by, &bb, &bk);
		if (!(bb & 2)) break;
		evnt_timer(20);
	}
	text_area(w, &text);
	get_work(w, &work);
	if (mx < work.g_x || mx >= work.g_x + work.g_w || my < work.g_y || my >= work.g_y + work.g_h) return;
	if (my >= text.g_y || w->ntabs == 1) { jobs_popup(w, w->cur, mx, my); return; }   /* the text: this tab */
	tw = work.g_w / w->ntabs;
	if (tw > TAB_MAXC * tab_cw) tw = TAB_MAXC * tab_cw;
	if (mx - work.g_x < tw * w->ntabs) jobs_popup(w, (mx - work.g_x) / tw, mx, my);
}

/* File > New shell... (Alt-M), or a click on the empty part of the tab
 * bar: a popup to open a tab or a window of any shell.  The AES's own
 * popup menu where it has one (AES 4, MagiC), else a simple one. */
static void new_shell_popup(short mx, short my)
{
	static const int order[NPROF] = { P_MSH, P_ASH, P_VSH, P_CPM, P_DOS, P_OWN };
	static OBJECT pt[3 + 2 * NPROF];             /* the box, then the n lines */
	static char txt[3 + 2 * NPROF][32];
	int n = 2 + 2 * NPROF, i, choice, pk;
	win *w;

	for (i = 0; i < n; i++) {
		int sect = i / (NPROF + 1), k = i % (NPROF + 1);
		OBJECT *o = &pt[i + 1];
		char *t = txt[i + 1];
		memset(o, 0, sizeof *o);
		o->ob_type = G_STRING;
		o->ob_spec.free_string = t;
		if (k == 0) {
			/* a heading: New tab / New window */
			snprintf(t, sizeof txt[0], " %s", fstr(sect ? FS_PP_WIN : FS_PP_TAB));
			o->ob_state = DISABLED;
		} else {
			pk = order[k - 1];
			snprintf(t, sizeof txt[0], "    %s ", dlg[env_radio[pk]].ob_spec.free_string);
			if (pk == P_OWN && !prof[P_OWN].set[S_SHELL][0]) o->ob_state = DISABLED;   /* none set */
		}
	}
	choice = run_popup(pt, n, mx, my, 2);
	if (choice < 1 || (pt[choice].ob_state & DISABLED)) return;
	i = choice - 1;                              /* its place in the list */
	pk = order[i % (NPROF + 1) - 1];
	if (i / (NPROF + 1) == 0 && (w = top_win()) != 0) {
		newtab_pk = pk;                          /* a tab in the window in front */
		add_tab(w);
	} else {
		w = open_win(pk, 0);                     /* a window of its own */
		if (!w) return;
		newtab_pk = pk;
		if (add_tab(w) < 0) close_window(w);
	}
}

/* NEWSHELL, NEWCLI: a window of its own for a shell of the same kind,
 * in the same folder.  spec is what follows CON: on the Amiga,
 * x/y/width/height/title, any part left out (pixels, from the desktop's
 * corner; the size is the whole window's) */
static void newshell_window(session *from, const char *spec)
{
	GRECT at;
	short *v[4];
	char title[40];
	const char *p = spec;
	int i;
	win *w;
	at.g_x = at.g_y = NO_POS;
	at.g_w = at.g_h = 0;
	v[0] = &at.g_x; v[1] = &at.g_y; v[2] = &at.g_w; v[3] = &at.g_h;
	title[0] = 0;
	for (i = 0; i < 4 && *p; i++) {
		if (isdigit((unsigned char)*p)) *v[i] = (short)atoi(p);
		while (*p && *p != '/') p++;
		if (*p == '/') p++;
	}
	if (i == 4) {                                  /* the title, up to a /qualifier */
		int k = 0;
		while (*p && *p != '/' && k < (int)sizeof title - 1) title[k++] = *p++;
		title[k] = 0;
	}
	if (at.g_x != NO_POS) at.g_x += desk_x;
	if (at.g_y != NO_POS) at.g_y += desk_y;
	w = open_win(from->pk, &at);
	if (!w) return;
	newtab_pk = from->pk;
	snprintf(newtab_dir, sizeof newtab_dir, "%s", from->b->cwd);
	if (add_tab(w) < 0) { newtab_dir[0] = 0; close_window(w); return; }
	if (title[0]) {
		session *s = cur_sess(w);
		strcpy(s->fixed_title, title);
		set_title(s, s->fixed_title);
	}
}

/* the priority boost (BOOST=, View > Boost MultiShell, STREX's BOOST):
 * MShell runs n higher than the shells.  Only on MiNT, which has
 * Prenice(); changing it moves MShell alone, as shells already running
 * were put at the normal priority when they started, and new ones are
 * put there from the new setting. */
static void set_boost(int n)
{
	int want = n < 0 ? 0 : n > 10 ? 10 : n;
	if (pri_ok < 0) {
		cookie_id = 0x4D694E54L;              /* 'MiNT' */
		pri_ok = !on_magic && Supexec(find_cookie_super) != 0;
		if (!pri_ok) menu_ienable(menu, I_BOOST, 0);
	}
	pri_boost = want;
	if (want) pri_last = want;
	if (pri_ok && want != pri_done) {
		/* Prenice() lowers by delta: the new priority, or an error (< 0) */
		if (Prenice(Pgetpid(), pri_done - want) >= 0 || want < pri_done) pri_done = want;
	}
	menu_icheck(menu, I_BOOST, pri_done > 0);
}

static void do_menu(short title, short item)
{
	win *w = top_win();
	session *s = cur_sess(w);
	switch (item) {
	case I_ABOUT:    about(); break;
	case I_NEWWIN:   new_window(); break;
	case I_NEWTAB:   if (w) add_tab(w); else new_window(); break;
	case I_NEWPICK:  { short mx, my, mb, ks; graf_mkstate(&mx, &my, &mb, &ks); new_shell_popup(mx, my); break; }
	case I_CLOSETAB: if (w) close_tab(w, w->cur); break;
	case I_SPLITTAB: split_tab(w); break;
	case I_OPENSESS: open_session(); break;
	case I_SAVESESS: save_session(); break;
	case I_ENV:      env_dialog(); look_gen++; break;
	case I_BOOST:    set_boost(pri_done ? 0 : pri_last); break;
	case I_RESTART:  restart_session(s); break;
	case I_CLEAR:    clear_scrollback(s); break;
	case I_QUIT:     confirm_quit(); break;
	case I_COPY:     copy_selection(s); break;
	case I_PASTE:    paste_clipboard(s); break;
	case I_SELALL:   select_all(s); break;
	case I_FSYS:     set_font(FONT_SYS); break;
	case I_FSYS8:    set_font(FONT_SYS8); break;
	case I_F6X8:     set_font(FONT_6X8); break;
	case I_FFILE:    font_file_dialog(); look_gen++; break;
	case I_FGDOS:    font_dialog(); look_gen++; break;
	case I_INVERSE:  set_inverse(s ? !s->inverse : 0); break;
	case I_MEAGRECOL: { win *t = top_win(); set_meagre_cols(t ? !t->meagre : !prof[win_pk(t)].cols); break; }
	case I_MEAGREEDIT: colour_dialog(); look_gen++; break;
	case I_NEXTTAB:  next_tab(w, 1); break;
	case I_PREVTAB:  next_tab(w, -1); break;
	}
	menu_tnormal(menu, title, 1);
}

static void do_key(short key, short kstate)
{
	int ascii = key & 0xff, scan = (key >> 8) & 0xff;
	int shift = kstate & 3, ctrl = kstate & 4, alt = kstate & 8;
	win *w = top_win();
	session *s = cur_sess(w);

	if (alt && ascii == 0) {
		switch (scan) {
		case 0x10: confirm_quit(); return;                       /* Alt-Q */
		case 0x31: new_window(); return;                         /* Alt-N */
		case 0x14: if (w) add_tab(w); else new_window(); return; /* Alt-T */
		case 0x32: { short mx, my, mb, ks; graf_mkstate(&mx, &my, &mb, &ks); new_shell_popup(mx, my); return; }  /* Alt-M */
		case 0x11: if (w) close_tab(w, w->cur); return;          /* Alt-W */
		case 0x20: split_tab(w); return;                         /* Alt-D */
		case 0x18: open_session(); return;                       /* Alt-O */
		case 0x1f: save_session(); return;                       /* Alt-S */
		case 0x25: clear_scrollback(s); return;                  /* Alt-K */
		case 0x12: env_dialog(); look_gen++; return;                         /* Alt-E */
		case 0x13: restart_session(s); return;                   /* Alt-R */
		case 0x2e: copy_selection(s); return;                    /* Alt-C */
		case 0x2f: paste_clipboard(s); return;                   /* Alt-V */
		case 0x1e: select_all(s); return;                        /* Alt-A */
		case 0x17: set_inverse(s ? !s->inverse : 0); return;     /* Alt-I */
		case 0x19: if (w) set_meagre_cols(!w->meagre); return;     /* Alt-P */
		case 0x78: set_font(FONT_SYS); return;                   /* Alt-1 */
		case 0x79: set_font(FONT_SYS8); return;                  /* Alt-2 */
		case 0x7a: set_font(FONT_6X8); return;                   /* Alt-3 */
		case 0x7b: if (ff_loaded) set_font(FONT_FILE); else font_file_dialog(); look_gen++; return; /* Alt-4 */
		case 0x22: font_dialog(); look_gen++; return;                        /* Alt-G */
		}
	}
	if (!s) return;
	if (ctrl && scan == 0x0f) { next_tab(w, shift ? -1 : 1); return; }   /* ^Tab */

	if (s->child_gone) { close_tab(w, w->cur); return; }

	/* Shift + cursor up/down/Clr: page through the scroll-back */
	if (shift && scan == 0x48) { set_view(s, s->view + s->rows - 1); return; }
	if (shift && scan == 0x50) { set_view(s, s->view - (s->rows - 1)); return; }
	if (shift && scan == 0x47) { set_view(s, s->filled); return; }

	/* Control with C and Shift, or with marked text; with V and Shift */
	if (ctrl && ascii == 3 && (shift || s->sel_on)) {
		copy_selection(s);
		clear_selection(s);
		return;
	}
	if (ctrl && ascii == 22 && shift) { paste_clipboard(s); return; }

	if (s->view) set_view(s, 0);
	if (s->sel_on) clear_selection(s);

	if (!s->tty_mode && !s->raw_keys) {
		if (ascii) cooked_key(s, ascii);
		refresh(s);
		return;
	}
	if (s->held || (ascii && ash_running(s))) {      /* ASH: the AmigaDOS pause */
		if (!ascii) return;                           /* cursor keys while held */
		if (ash_key(s, ascii == '\n' ? '\r' : ascii)) { refresh(s); return; }
	}
	switch (scan) {
	case 0x48: send_bytes(s, "\033A", 2); return;
	case 0x50: send_bytes(s, "\033B", 2); return;
	case 0x4d: send_bytes(s, "\033C", 2); return;
	case 0x4b: send_bytes(s, "\033D", 2); return;
	case 0x47: send_bytes(s, "\033H", 2); return;
	case 0x53: send_bytes(s, "\177", 1); return;
	case 0x0e: send_bytes(s, "\b", 1); return;
	}
	if (ascii) {
		char c = (char)ascii;
		if (c == '\n') c = '\r';
		send_bytes(s, &c, 1);
	}
}

static void do_button(short mx, short my, short clicks, short kstate);
static void do_message(short *msg)
{
	GRECT r;
	win *w;
	if (msg[0] == MN_SELECTED) { do_menu(msg[3], msg[4]); return; }
	if (msg[0] == AP_TERM) quit();
	if (msg[0] == 0x5448) { update_palette(); return; }    /* the control panel: a setting has changed */
	w = find_win(msg[3]);
	if (msg[0] == AP_DRAGDROP) { dd_receive(w, msg); return; }   /* (refused if not ours) */
	if (!w) return;
	if (msg[0] == VA_DRAGACCWIND) {
		session *s = dd_target(w, msg[4], msg[5]);
		dd_type(s, (const char *)(((long)msg[6] << 16) | (unsigned short)msg[7]));
		return;
	}
	switch (msg[0]) {
	case WM_REDRAW:
		r.g_x = msg[4]; r.g_y = msg[5]; r.g_w = msg[6]; r.g_h = msg[7];
		redraw_asked(w, &r);
		break;
	case WM_TOPPED:
		wind_set(w->wh, WF_TOP, 0, 0, 0, 0);
		update_palette();
		{
			/* a click on a window behind: the AES only tops it, and the
			 * click itself never comes.  On the tab bar it still switches
			 * tab (no click lost to bringing the window forward). */
			short mx, my, mb, ks;
			GRECT work, text;
			graf_mkstate(&mx, &my, &mb, &ks);
			get_work(w, &work);
			text_area(w, &text);
			if (w->ntabs > 1 && mx >= work.g_x && mx < work.g_x + work.g_w &&
			    my >= work.g_y && my < text.g_y)
				do_button(mx, my, 1, ks);
		}
		break;
	case WM_UNTOPPED:      /* AES 4.0: another window was topped */
	case WM_ONTOP:         /* AES 4.0: ours came to the top by itself */
		update_palette();
		break;
	case WM_CLOSED:
		if (w->ntabs > 1 &&
		    alert(1, AL_CLOSEWIN) != 1)
			break;
		close_window(w);
		break;
	case WM_MOVED:
		r.g_x = msg[4]; r.g_y = msg[5]; r.g_w = msg[6]; r.g_h = msg[7];
		snap(w, &r);
		wind_set(w->wh, WF_CURRXYWH, r.g_x, r.g_y, r.g_w, r.g_h);
		w->is_full = 0;
		break;
	case WM_SIZED:
		r.g_x = msg[4]; r.g_y = msg[5]; r.g_w = msg[6]; r.g_h = msg[7];
		w->is_full = 0;
		apply_geometry(w, &r);
		break;
	case WM_FULLED:
		if (w->is_full) r = w->prev;
		else {
			wind_get(w->wh, WF_CURRXYWH, &w->prev.g_x, &w->prev.g_y, &w->prev.g_w, &w->prev.g_h);
			r.g_x = desk_x; r.g_y = desk_y; r.g_w = desk_w; r.g_h = desk_h;
		}
		w->is_full = !w->is_full;
		apply_geometry(w, &r);
		break;
	case WM_ARROWED: {
		session *s = cur_sess(w);
		if (!s) break;
		switch (msg[4]) {
		case WA_UPPAGE: set_view(s, s->view + s->rows - 1); break;
		case WA_DNPAGE: set_view(s, s->view - (s->rows - 1)); break;
		case WA_UPLINE: set_view(s, s->view + 1); break;
		case WA_DNLINE: set_view(s, s->view - 1); break;
		}
		break;
	}
	case WM_VSLID: {
		session *s = cur_sess(w);
		int maxview = s ? s->filled - s->rows : 0;
		if (maxview > 0) set_view(s, maxview - (int)((long)msg[4] * maxview / 1000L));
		break;
	}
	}
}

/* is this place in the contents of one of our windows, and where are they? */
static int press_inside(short x, short y, short *wh, short *ox, short *oy)
{
	win *w = find_win(wind_find(x, y));
	GRECT r;
	if (!w) return 0;
	get_work(w, &r);
	*wh = w->wh; *ox = r.g_x; *oy = r.g_y;
	return x >= r.g_x && y >= r.g_y && x < r.g_x + r.g_w && y < r.g_y + r.g_h;
}

/* the window has moved since the press: the same place in it.  0: it has
 * gone, or it was the press that moved it */
static int pend_moved(int k)
{
	win *w = find_win(pend_wh[k]);
	GRECT r;
	if (!w) return 0;
	get_work(w, &r);
	if (!pend_sure[k] && (r.g_x != pend_ox[k] || r.g_y != pend_oy[k])) return 0;
	pend_x[k] += r.g_x - pend_ox[k];
	pend_y[k] += r.g_y - pend_oy[k];
	return 1;
}

static void do_button(short mx, short my, short clicks, short kstate)
{
	/* the window under the mouse, not the top one: a click is taken
	 * at once wherever it lands in one of ours (topping it as well),
	 * not lost because the AES or another program had a different
	 * window on top a moment before */
	win *w = find_win(wind_find(mx, my));
	GRECT work;
	if (!w) return;
	if (top_win() != w) { wind_set(w->wh, WF_TOP, 0, 0, 0, 0); update_palette(); }
	get_work(w, &work);
	if (mx < work.g_x || my < work.g_y || mx >= work.g_x + work.g_w || my >= work.g_y + work.g_h)
		return;
	mouse_select(w, mx, my, clicks, kstate);
}

/* read from every shell, reap finished ones, keep pastes going */
static int poll_all(void)
{
	int i, busy = 0;
	long r;

	/* the button is only asked for after something that took time: each
	 * time is a call of the AES, and five of them in every round, with
	 * nothing to do, took a 68000 half of its time */
	for (i = 0; i < MAXSESS; i++) {
		session *s = &sess[i];
		if (!s->used) continue;
		magic_pipes_keep(s);
		if (s->paste_buf) { pump_paste(s); busy = 1; }
		if (drain(s) > 0) { busy = 1; watch_button(); }   /* (a quick click while we read) */
		if (DRAW_STOPS()) break;
	}
	for (i = 0; i < 16 && (r = Pwait3(1, 0L)) > 0; i++) {   /* WNOHANG */
		int k;
		long pid = (r >> 16) & 0xffff;
		for (k = 0; k < MAXSESS; k++) {
			session *s = &sess[k];
			if (s->used && !s->child_gone && s->child_pid == pid) {
				if (s->held) hold_end(s);
				s->cooked_len = 0;
				drain(s);
				s->child_gone = 1;
				term_puts(s, "\r\n\033p");
				term_puts(s, fstr(TM_FINISHED));
				term_puts(s, "\033q");
				if (vcon && !(r & 0xffff) && any_window() == 1 && s->win && s->win->ntabs == 1)
					vcon_over = 1;          /* a console goes with its shell, unless that was an error */
			}
		}
	}
	for (i = 0; i < MAXSESS; i++) if (sess[i].used) {
		long was = st_redraw_n;
		if (DRAW_STOPS()) break;
		refresh(&sess[i]);
		if (st_redraw_n != was) watch_button();
	}
	rx_tick();
	return busy;
}

/* ---------------------------------------------------------------- */
/* startup                                                           */
/* ---------------------------------------------------------------- */
static void find_app_dir(void)
{
	char cmd[256], tail[128], *p;
	cmd[0] = 0;
	shel_read(cmd, tail);
	p = strrchr(cmd, '\\');
	if (!p) p = strrchr(cmd, '/');
	if (p) p[1] = 0; else cmd[0] = 0;
	strcpy(app_dir, cmd);
	sprintf(inf_path, "%sMSHELL.INF", app_dir);
}

static void on_signal(int sig) { (void)sig; }

static int open_vdi(void)
{
	short work_in[11], work_out[57], i, d;
	vdih = graf_handle(&d, &char_h_aes, &d, &d);
	for (i = 0; i < 10; i++) work_in[i] = 1;
	work_in[0] = Getrez() + 2;
	work_in[10] = 2;
	v_opnvwk(work_in, &vdih, work_out);
	n_sysfonts = work_out[10] > 0 ? work_out[10] : 1;
	n_colours = work_out[13];
	{
		/* more than 8 planes: high or true colour, where changing a pen
		 * doesn't recolour the screen.  (The "lookup table" flag in
		 * ext[5] can't be trusted: some VDIs report one in true colour.) */
		short ext[57];
		vq_extnd(vdih, 1, ext);
		direct_colour = ext[4] > 8;
		scr_planes = ext[4];
		scr_lut = ext[5];
	}
	pix_w = work_out[3] > 0 ? work_out[3] : 1;
	pix_h = work_out[4] > 0 ? work_out[4] : 1;
	{
		long g = vq_gdos();
		gdos_ok = g != 0 && g != -2;        /* -2: GDOS_NONE */
	}
	return vdih > 0;
}

#include "msrexx.c"                   /* the STREX port, MSHELL.1 */

#ifdef __GNUC__
#include "sprthrd.h"
#define WATCH_THREADS() ((void)0)     /* (the C library is not used in there) */
#else
#include <sprthrd.h>
#define WATCH_THREADS() work_threads()
#endif
#ifndef WATCH_OUTPUT
#define WATCH_OUTPUT 0x4d53           /* our own message: a shell has written something */
#endif
static short watch_vain;                        /* something is there, but nobody may read it yet */
/*
 * An idle MShell looked ten times a second whether a shell has written something, and an ST needs
 * a twelfth of its time for that. Under SpriNT a thread waits for it instead: it sleeps in Fselect,
 * and sends us a message (WATCH_OUTPUT). Then only the right mouse button has to be looked at, while a window of
 * ours is in front (the SpIDE version; main() asks the AES for both).
 */
static volatile long watch_mask, watch_go;
static volatile short watch_on;                 /* 1: the thread waits */
static short watch_there;                       /* 1: there is that thread; -1: there can be none */
static short watch_me;

static long watcher(void *nothing)
{
    (void)nothing;
    for (;;)
    {
        long seen = watch_go, mask = watch_mask, n;
        if (!watch_on)
        {
            spr_wait(&watch_go, seen, THR_FOREVER);
            continue;
        }
        n = Fselect(2000, &mask, 0L, 0L);
        if (n && watch_on)
        {
            short m[8];
            memset(m, 0, sizeof m);
            m[0] = WATCH_OUTPUT;
            m[1] = watch_me;
            watch_on = 0;
            thr_message(watch_me, m);
        }
    }
    return 0;
}
static int watch(void)                          /* 1: somebody tells us when there is something to read */
{
    long mask = 0;
    int i;
    if (!watch_there)
    {
        watch_there = -1;
        if (thr_there())
        {
            watch_me = ap_id;
            WATCH_THREADS();
            watch_there = spr_thread(watcher, NULL, NULL, 2048, THREAD_DETACHED) > 0 ? 1 : -1;
        }
    }
    if (watch_there < 0 || watch_vain)
    {
        return 0;
    }
    for (i = 0; i < MAXSESS; i++)
    {
        session *s = &sess[i];
        long fd = s->tty_mode ? s->master : s->from_child;
        if (s->used && !s->child_gone && fd >= 0)
        {
            if (fd > 31)
            {
                return 0;
            }
            mask |= 1L << fd;
        }
    }
    if (!mask)
    {
        return 0;
    }
    watch_mask = mask;
    if (!watch_on)
    {
        watch_on = 1;
        watch_go++;
        spr_wakeup(&watch_go, 1);
    }
    return 1;
}

int main(int argc, char **argv)
{
	int i, want_font = -1;

	nice_first = nice_now(0);
	ap_id = appl_init();
	if (ap_id < 0) return 1;
	/* long file names from the file selector (we take 256-byte names), and
	 * AP_TERM understood (we quit); AES 4 and up only - older ones would
	 * try to start a program when we quit */
	if (_AESversion >= 0x0400) shel_write(9, 0x0101, 0, NULL, NULL);
	if (!open_vdi()) { appl_exit(); return 1; }
	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-v")) vcon = 1;
		else if (!strcmp(argv[i], "-e")) break;
	wind_get(0, WF_WORKXYWH, &desk_x, &desk_y, &desk_w, &desk_h);

	find_app_dir();
	settings_from_env();
	font_mode = -1;
	load_inf();
	mlog("screen: %ld planes, lookup table %ld, %ld pens, direct colour %ld\n",
	     scr_planes, scr_lut, n_colours, direct_colour);
	if (load_rsc() < 0) { v_clsvwk(vdih); appl_exit(); return 1; }
	/* (narrower than 640 pixels: the 40-column dialogs, see load_rsc;
	 * narrower than those, no use) */
	if (desk_x + desk_w < 320) {
		alert(1, AL_LOWRES);
		rsrc_free(); v_clsvwk(vdih); appl_exit(); return 1;
	}
	if (ff_path[0] && load_font_file(ff_path, 0) < 0) ff_path[0] = 0;

	prog[0] = 0;
	strcpy(prog_args, "-i");
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-f") && i + 1 < argc) {
			i++;
			want_font = argv[i][0] == '6' ? FONT_6X8 : argv[i][0] == '8' ? FONT_SYS8 : FONT_SYS;
		} else if (!strcmp(argv[i], "-s") && i + 1 < argc) {
			sb_lines = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "-p")) {
			use_pty = 0;
		} else if (!strcmp(argv[i], "-e") && i + 1 < argc) {
			static const char *const names[] = { "msh", "ash", "vsh", "cpm", "dos" };
			static const char kinds[] = { SH_MSH, SH_ASH, SH_VSH, SH_CPM, SH_DOS };
			int k;
			i++;
			for (k = 0; k < 5 && strcasecmp(argv[i], names[k]); k++) ;
			if (k < 5) {                                    /* one of ours, with its settings */
				shell_kind = kinds[k];
				no_session = 1;
				break;
			}
			strncpy(prog, argv[i], sizeof prog - 1);
			prog_from_cmdline = 1;
			prog_args[0] = 0;
			for (i++; i < argc; i++) {
				if (strlen(prog_args) + strlen(argv[i]) + 2 > sizeof prog_args) break;
				if (prog_args[0]) strcat(prog_args, " ");
				strcat(prog_args, argv[i]);
			}
		}
	}
	if (Kbshift(-1) & 3) use_pty = 0;     /* Shift held at start: safe mode */
	on_magic = detect_magic();
	if (on_magic) use_pty = 0;            /* MagiC: pipes, the shell edits and echoes */
	if (on_magic) start_mcpu();           /* MagiC: CPU times for ps and top */

	width = desk_w / 6;
	if (width > MAXWIDTH) width = MAXWIDTH;
	max_rows = desk_h / 8 + 1;
	if (sb_lines < max_rows + 10) sb_lines = max_rows + 10;
	rowbm_words = (width * 16 + 15) / 16 + 1;           /* cells up to 16 pixels */
	rowbm = malloc((long)rowbm_words * 2 * RB_ROWS);
	if (!rowbm) {
		alert(1, AL_NOMEM);
		v_clsvwk(vdih); appl_exit(); return 1;
	}

	/* fonts: system font sizes, and the tab bar's: the size the AES uses
	 * for menus and dialogs (8x16 on high resolutions, 8x8 on low and
	 * medium), so tabs look the same whatever the VDI does with a small
	 * height */
	{
		short d, cw, ch;
		sys_h_big = char_h_aes >= 16 ? 13 : 6;
		vst_font(vdih, 1);
		vst_height(vdih, sys_h_big, &d, &d, &cw, &ch);
		tab_cw = cw; tab_ch = ch;
		tab_h = ch + 6;
	}

	setup_env_dialog();
	setup_font_dialog();
	if (!gdos_ok) menu_ienable(menu, I_FGDOS, 0);
	menu_bar(menu, 1);
	{
		/* over the whole screen there is one shell, and the menu of the workspaces tells which */
		static const char *const names[] = { "  MSH ", "  ASH ", "  VSH ", "  CP/M ", "  DOS " };
		menu_register(ap_id, vcon && !prog_from_cmdline ? names[shell_kind == SH_ASH ? 1 : shell_kind == SH_VSH ? 2 : shell_kind == SH_CPM ? 3 : shell_kind == SH_DOS ? 4 : 0] : "  MShell ");
	}
	set_boost(pri_boost);                     /* View > Boost MultiShell */

	/* each shell's font: as saved, else the system font (8x8 on low and
	 * medium resolution); ASH starts in the MeagRE font if one is set;
	 * -f on the command line for all of them */
	for (i = 0; i < NPROF; i++) {
		profile *p = &prof[i];
		if (want_font >= 0) p->font_mode = want_font;
		if (p->font_mode == FONT_FILE && !ff_loaded) p->font_mode = -1;
		if (p->font_mode == FONT_GDOS && !gdos_ok) p->font_mode = -1;
		if (p->font_mode < FONT_SYS || p->font_mode > FONT_FILE)
			p->font_mode = (i == P_ASH && ff_loaded) ? FONT_FILE : narrow ? FONT_6X8 : (desk_h < 300) ? FONT_SYS8 : FONT_SYS;
	}
	cur_pk = -1;
	load_prof(pk_of_kind(shell_kind));
	update_menu_checks();
	meagre_base = n_colours >= 16 ? 12 : 0;
	setup_colour_dialog();
	if (n_colours < 4) { menu_ienable(menu, I_MEAGRECOL, 0); menu_ienable(menu, I_MEAGREEDIT, 0); }

	/* A stopped GEM program would freeze MultiTOS, so MShell ignores the
	 * job-control signals (the shell resets them for the programs it runs)
	 * and SIGPIPE (writing to a shell that has just ended). */
	signal(SIGINT, on_signal);
	signal(SIGQUIT, on_signal);
	signal(SIGHUP, on_signal);
	signal(SIGTSTP, SIG_IGN);
	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);

	{
		/* DEFAULT.MSS next to MSHELL.PRG: the session to start with */
		char def[300];
		sprintf(def, "%sDEFAULT.MSS", app_dir);
		if (vcon || no_session || prog_from_cmdline || open_session_file(def) <= 0)
			if (new_window() < 0) quit();
	}
	/* STREX: the port MSHELL.1, while REXXD runs (nothing without it) */
	{
		/* the double-click time the user set (Control Panel): 0 slow .. 4 fast */
		static const short ms[5] = { 450, 330, 275, 220, 165 };
		short r = evnt_dclick(0, 0);
		if (r >= 0 && r <= 4) dclick_ticks = ms[r] / 5;
	}
	rx_port = rxs_open("MSHELL", ap_id, rx_command, NULL);
	av_register();                            /* drops from an AV server (Thing ...) */
	/* the arrow: as the autostart program nobody else sets it, and the
	 * busy bee stayed on screen */
	graf_mouse(ARROW, 0);

	for (;;) {
		short msg[8], mx, my, mb, ks, key, nc;
		/* Poll the shells every 20 ms while something is happening, every
		 * 50 ms when nothing has come for 100 ms and every 100 ms after
		 * another second: on a 68000 polling at 50 Hz takes a good part of
		 * the time from the program that we are waiting for. */
		static int quiet, right_was;
		/* Under SpriNT an idle MShell sleeps: watcher() tells when a shell has written
		 * something, and the AES wakes us for either button (0x100: when they are no
		 * longer both up).  Looking ten times a second took a tenth of an ST's time,
		 * iconified and on other workspaces, too.  Then this is the time to wait, in ms */
		static long idle;
		/* single clicks from the AES (double clicks are counted below):
		 * asked for double clicks it waits after every press, and a click
		 * on another tab within that time came back as the second click
		 * of the first one - the new tab's click was lost */
		short ev = evnt_multi(MU_MESAG | MU_KEYBD | MU_TIMER | MU_BUTTON,
		                      idle ? 0x101 : 1, idle ? 3 : 1, idle ? 0 : 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		                      msg, rxs_pending(rx_port) ? 0L : idle ? idle : rx_nwait || quiet < 5 ? 20L : quiet < 25 ? 50L : 100L,
		                      &mx, &my, &mb, &ks, &key, &nc);
		if (ev & (MU_MESAG | MU_KEYBD | MU_BUTTON)) quiet = 0;
		if (idle && (ev & MU_BUTTON) && !(mb & 1)) ev &= ~MU_BUTTON;     /* the right one: below */
		idle = 0;
		if ((ev & MU_MESAG) && msg[0] == WATCH_OUTPUT) watch_vain = 1;
		else
		if ((ev & MU_MESAG) && !rxs_message(rx_port, msg)) do_message(msg);
		rxs_idle(rx_port);
		if (rx_quit || vcon_over) quit();
		if (ev & MU_KEYBD) {
			/* every key typed so far, then one wait for the echo: a fast
			 * typist's keys went one per pass, each waiting on its echo */
			int nk = 0;
			do_key(key, ks);
			while (++nk < 32) {
				short m2[8], x2, y2, b2, k2, key2, c2;
				short e2 = evnt_multi(MU_KEYBD | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
				                      m2, 0L, &x2, &y2, &b2, &k2, &key2, &c2);
				if (!(e2 & MU_KEYBD)) break;
				do_key(key2, k2);
			}
			wait_echo(cur_sess(top_win()));
		}
		{
			/* The clicks: those pressed while we were busy (a redraw takes
			 * longer than a click on a plain ST, and the AES keeps none made
			 * while we aren't waiting), in order, then the one held now.
			 * The last press seen busy, if the button hasn't been seen up
			 * since, is the one held now: not counted twice. */
			short qx[PEND_MAX + 1], qy[PEND_MAX + 1];
			int q = 0, k;
			if ((ev & MU_BUTTON) && pend_n && !seen_up && pend_held) pend_n--;
			for (k = 0; k < pend_n; k++) if (pend_moved(k)) { qx[q] = pend_x[k]; qy[q] = pend_y[k]; q++; }
			pend_n = 0;
			if (ev & MU_BUTTON) { qx[q] = mx; qy[q] = my; q++; }
			seen_up = !(mb & 1);
			for (k = 0; k < q; k++) {
				/* a double click: a second press soon after, near the first */
				static long last_t = -1000;
				static short last_x, last_y, n;
				long t = hz200();
				short bx, by, bb, bk;
				int j;
				if (t - last_t < dclick_ticks && qx[k] - last_x < 4 && last_x - qx[k] < 4 &&
				    qy[k] - last_y < 4 && last_y - qy[k] < 4) n++;
				else n = 1;
				last_t = t; last_x = qx[k]; last_y = qy[k];
				replaying = k < q - 1 || !(ev & MU_BUTTON);
				do_button(qx[k], qy[k], n, ks);
				replaying = 0;
				/* the button up before the next (the press isn't seen again) */
				for (j = 0; j < 200; j++) {
					graf_mkstate(&bx, &by, &bb, &bk);
					if (!(bb & 1)) { seen_up = 1; break; }
					if (k < q - 1) break;         /* a queued one: already let go */
					evnt_timer(10);
				}
			}
		}
		{
			/* the right button: the events above wait for the left one only,
			 * so its state is watched here (it comes with every event) */
			int right = (mb & 2) != 0;
			if (right && !right_was) right_click(mx, my);
			right_was = right;
		}
		{
			long t0 = hz200(), t;
			int busy = poll_all();
			t = hz200() - t0;
			st_pass_sum += t; st_pass_n++;
			if (t > st_pass_max) st_pass_max = t;
			watch_vain = !busy && watch_vain;
			if (busy) quiet = 0;
			else if (quiet < 50) quiet += watch_there > 0 ? 10 : 1;
			if (quiet > 50) quiet = 50;
		}
		if (direct_colour && pal_applied) meagre_palette(0);   /* pens back for others */
		/* the MeagRE colours follow the active window: the AES 4.0 messages
		 * WM_UNTOPPED / WM_ONTOP do it at once (see do_message); this also
		 * catches older AESes and windows closed by other programs */
		{
			static int tick;
			if (++tick >= 25) { tick = 0; update_palette(); }
		}
		if (inv_sess) {
			/* inverse colours for the tab whose shell asked */
			session *t = inv_sess;
			inv_sess = 0;
			if (t->used) set_tab_inverse(t, inv_val == 2 ? !t->inverse : inv_val);
		}
		if (pending_newtab) {
			win *w = pending_newtab;
			pending_newtab = 0;
			if (w->used) add_tab(w);
			else newtab_dir[0] = 0;
		}
		if (pending_newwin) {
			session *from = pending_newwin;
			pending_newwin = 0;
			if (from->used) newshell_window(from, newwin_spec);
			quiet = 0;
		}
		if (quiet == 50 && !rx_nwait && !inv_sess && !pend_n && !(mb & 3) && watch()) idle = 5000L;
	}
	return 0;
}
