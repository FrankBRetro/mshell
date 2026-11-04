/*
 * MSH tools - Copyright (c) 2026 Francis C Bullen
 * Released under the MIT License; see the file LICENSE.
 *
 * SPDX-License-Identifier: MIT
 */
/*
 * MSTERM.PRG - GEM console windows for MultiTOS / MiNT
 *
 *  - several windows, each with several tabs; every tab runs its own shell
 *  - VT52 terminal emulation (the TOS/MiNT console standard), plus the
 *    xterm title sequence ESC ] 0 ; title BEL for tab/window titles
 *  - scroll-back with slider; system font (8x16 / 8x8) or built-in 6x8 font
 *  - mouse text selection, copy and paste through the GEM clipboard
 *  - normal or inverse colours
 *  - Environment dialog (PATH, HOME, MANPATH, PAGER, shell...) saved in
 *    MSTERM.INF next to the program
 *  - shells run on MiNT pseudo-tty pipes (U:\PIPE\MSTERM.n), so the kernel
 *    provides line discipline, ^C/^Z signals and window size; falls back
 *    to plain pipes with local line editing if no pseudo-tty can be made.
 *
 * Build: m68k-atari-mint-gcc -O2 -o msterm.prg msterm.c font6x8.c -lgem
 *
 * Command line:
 *   -f s|8|6         start with system / system 8x8 / 6x8 font
 *   -s N             scroll-back lines per tab (default 500)
 *   -e prog [args]   run prog instead of the shell
 *
 * Environment: MSHELL=path overrides the shell to run.
 */

#include <gem.h>
#include <osbind.h>
#include <mintbind.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <ctype.h>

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

#define APPNAME     "MSTerm"
#define SB_DEFAULT  500
#define MAXWIDTH    256
#define MAXWIN      8
#define MAXTAB      8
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

typedef struct session {
	int used;
	struct win *win;
	char title[40];
	int activity;                 /* output while not the visible tab */

	/* text buffer: ring of sb_lines lines, each `width` cells wide */
	unsigned char *chars, *attrs; /* attrs bit0 = reverse          */
	unsigned char *dirty;         /* per screen row                 */
	int top_line;                 /* ring index of screen row 0     */
	long abs_top;                 /* absolute number of screen row 0 */
	int filled;                   /* valid lines, oldest..screen bottom */
	int rows, cols;
	int cx, cy, view;
	int rev, wrap, curs_on, sav_x, sav_y;
	int esc_state, esc_arg;
	char osc[48];
	int osc_len;
	int all_dirty, scrolled, drawn_cy, drawn_cx;

	/* selection, in absolute line numbers */
	int sel_on;
	long sel_al, sel_bl;
	int sel_ac, sel_bc;

	/* child process */
	long master, to_child, from_child;
	int tty_mode;
	long child_pid;
	int child_gone;
	char cooked[256];
	int cooked_len;
	int raw_keys;                 /* pipe mode: the shell edits, send keys raw */

	/* paste in progress */
	char *paste_buf;
	long paste_len, paste_pos;
} session;

typedef struct win {
	int used;
	short wh;
	session *tab[MAXTAB];
	int ntabs, cur;
	short is_full;
	GRECT prev;
	char title[80];
	int last_slpos, last_slsize;
	int amiga;                    /* uses the Amiga colours when active */
} win;

static session sess[MAXSESS];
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
static const short wkind = NAME | CLOSER | FULLER | MOVER | SIZER |
                           UPARROW | DNARROW | VSLIDE;
static int sb_lines = SB_DEFAULT;
static int width;                 /* cells per stored line */
static int max_rows;
static unsigned short *rowbm;     /* 1-plane bitmap for one text row */
static int rowbm_words;
#define RB_ROWS 32                /* rows of rowbm (bitmap fonts up to 16, doubled) */

/* a bitmap font loaded from a file (View > Amiga font...): an Amiga
 * diskfont such as FONTS:topaz/8, or a raw 8x8 / 8x16 font dump */
static unsigned short ff_rows[256][16];  /* glyph rows, leftmost pixel = bit 15 */
static int ff_w, ff_h;                    /* cell size in font pixels */
static int ff_loaded, ff_dbl;             /* ff_dbl: each row drawn twice */
static int ff_dbl_pref = -1;              /* AMIGAFONTDOUBLE: -1 auto, 0, 1 */
static char ff_path[256], ff_name[40];
static short pix_w = 1, pix_h = 1;        /* pixel size in microns (aspect) */

/* colours: normal = black (1) on white (0); inverse swaps them */
static int inverse;
static short fgc = 1, bgc = 0;

/* Amiga colours.  The Workbench 1.3 Shell window is white text on
 * blue with an orange cursor; the default palette entries are the
 * Amiga's 12-bit $RGB values (0-15 per gun): colour 0 $05A blue,
 * 1 $FFF white, 2 $002 black (dark blue), 3 $F80 orange.  They can be
 * changed in View > Amiga colours..., and each window can use them or
 * not.  The hardware palette is shared by the whole screen and no AES
 * switches it per window, so MSTerm does: the Amiga colours are in the
 * palette only while a window that uses them is the active (topped)
 * one, and that window alone is drawn with them. */
static unsigned short pal12[4] = { 0x05A, 0xFFF, 0x002, 0xF80 };
static const unsigned short pal_wb13[4] = { 0x05A, 0xFFF, 0x002, 0xF80 };
static const unsigned short pal_wb20[4] = { 0xAAA, 0x000, 0xFFF, 0x68B };
static int amiga_cols;            /* default for new windows (and saved) */
static int n_colours = 2;         /* pens the screen has */
static short amiga_base;          /* first of the 4 pens used */
static short saved_rgb[4][3];
static int pal_applied;           /* the Amiga colours are in the palette now */
static struct win *pal_win;       /* the active window that uses them */
static int draw_amiga;            /* drawing a window with the Amiga colours */
static short cur_pen = 1;         /* cursor colour (0: XOR) */
/* GDOS fonts */
static int gdos_ok, n_sysfonts = 1, fonts_loaded, nfonts;
static short font_ids[MAXFONTS];
static char font_names[MAXFONTS][34];
static short gdos_id = 1, gdos_pt = 10;
static int prop_font;             /* proportional: draw char by char */
static unsigned char adv[256];    /* advance widths of the GDOS font */
static int use_pty = 1;           /* 0: plain pipes (PTY=0, -p, Shift at start) */
static int amiga = 0;             /* shell personality: 0 MiNT (bash-like), 1 AmigaDOS */
static win *pending_newtab;       /* a shell asked for a new tab (NEWSHELL) */

/* settings (see the Environment dialog) */
enum { S_PATH, S_HOME, S_MANPATH, S_PAGER, S_SHELL, S_STARTDIR, S_EXTRA, S_COUNT };
#define SLEN 64
static char settings[S_COUNT][SLEN + 1];
static char app_dir[256];
static char inf_path[300];
static char prog[256], prog_args[128];
static int prog_from_cmdline;

static void quit(void);
static void refresh(session *s);
static void use_colours(struct win *w);

/* ---------------------------------------------------------------- */
/* menu bar, built at run time (no RSC file needed)                  */
/* ---------------------------------------------------------------- */
enum {
	M_ROOT, M_BAR, M_ACTIVE, T_DESK, T_FILE, T_EDIT, T_VIEW, M_SCREEN,
	D_DESK, I_ABOUT, I_DSEP, I_ACC1, I_ACC2, I_ACC3, I_ACC4, I_ACC5, I_ACC6,
	D_FILE, I_NEWWIN, I_NEWTAB, I_CLOSETAB, I_FSEP0, I_ENV, I_RESTART, I_FSEP1,
	        I_CLEAR, I_FSEP, I_QUIT,
	D_EDIT, I_COPY, I_PASTE, I_ESEP, I_SELALL,
	D_VIEW, I_FSYS, I_FSYS8, I_F6X8, I_FGDOS, I_FFILE, I_VSEP, I_INVERSE, I_AMIGACOL, I_AMIGAEDIT, I_VSEP2,
	        I_NEXTTAB, I_PREVTAB,
	M_COUNT
};

static OBJECT menu[M_COUNT];

static const struct mdef {
	short next, head, tail, type, flags, state;
	long  spec;          /* used for boxes */
	const char *text;    /* used for strings / titles */
	short x, y, w, h;    /* character units (high byte = pixel offset) */
} mdefs[M_COUNT] = {
/* ROOT    */ { -1, M_BAR, M_SCREEN, G_IBOX, 0, 0, 0L, 0, 0, 0, 80, 25 },
/* BAR     */ { M_SCREEN, M_ACTIVE, M_ACTIVE, G_BOX, 0, 0, 0x00001100L, 0, 0, 0, 80, 0x0201 },
/* ACTIVE  */ { M_BAR, T_DESK, T_VIEW, G_IBOX, 0, 0, 0L, 0, 2, 0, 26, 0x0301 },
/* T_DESK  */ { T_FILE, -1, -1, G_TITLE, 0, 0, 0L, " MSTerm ", 0, 0, 8, 0x0301 },
/* T_FILE  */ { T_EDIT, -1, -1, G_TITLE, 0, 0, 0L, " File ", 8, 0, 6, 0x0301 },
/* T_EDIT  */ { T_VIEW, -1, -1, G_TITLE, 0, 0, 0L, " Edit ", 14, 0, 6, 0x0301 },
/* T_VIEW  */ { M_ACTIVE, -1, -1, G_TITLE, 0, 0, 0L, " View ", 20, 0, 6, 0x0301 },
/* SCREEN  */ { M_ROOT, D_DESK, D_VIEW, G_IBOX, 0, 0, 0L, 0, 0, 0x0301, 80, 19 },
/* D_DESK  */ { D_FILE, I_ABOUT, I_ACC6, G_BOX, 0, 0, 0x00FF1100L, 0, 2, 0, 22, 8 },
/* ABOUT   */ { I_DSEP, -1, -1, G_STRING, 0, 0, 0L, "  About MSTerm...    ", 0, 0, 22, 1 },
/* DSEP    */ { I_ACC1, -1, -1, G_STRING, 0, DISABLED, 0L, "----------------------", 0, 1, 22, 1 },
/* ACC1..6 */ { I_ACC2, -1, -1, G_STRING, 0, 0, 0L, "  Desk Accessory 1  ", 0, 2, 22, 1 },
              { I_ACC3, -1, -1, G_STRING, 0, 0, 0L, "  Desk Accessory 2  ", 0, 3, 22, 1 },
              { I_ACC4, -1, -1, G_STRING, 0, 0, 0L, "  Desk Accessory 3  ", 0, 4, 22, 1 },
              { I_ACC5, -1, -1, G_STRING, 0, 0, 0L, "  Desk Accessory 4  ", 0, 5, 22, 1 },
              { I_ACC6, -1, -1, G_STRING, 0, 0, 0L, "  Desk Accessory 5  ", 0, 6, 22, 1 },
              { D_DESK, -1, -1, G_STRING, 0, 0, 0L, "  Desk Accessory 6  ", 0, 7, 22, 1 },
/* D_FILE  */ { D_EDIT, I_NEWWIN, I_QUIT, G_BOX, 0, 0, 0x00FF1100L, 0, 10, 0, 26, 11 },
/* NEWWIN  */ { I_NEWTAB, -1, -1, G_STRING, 0, 0, 0L, "  New window         \007N ", 0, 0, 26, 1 },
/* NEWTAB  */ { I_CLOSETAB, -1, -1, G_STRING, 0, 0, 0L, "  New tab            \007T ", 0, 1, 26, 1 },
/* CLOSETAB*/ { I_FSEP0, -1, -1, G_STRING, 0, 0, 0L, "  Close tab          \007W ", 0, 2, 26, 1 },
/* FSEP0   */ { I_ENV, -1, -1, G_STRING, 0, DISABLED, 0L, "--------------------------", 0, 3, 26, 1 },
/* ENV     */ { I_RESTART, -1, -1, G_STRING, 0, 0, 0L, "  Environment...     \007E ", 0, 4, 26, 1 },
/* RESTART */ { I_FSEP1, -1, -1, G_STRING, 0, 0, 0L, "  Restart shell      \007R ", 0, 5, 26, 1 },
/* FSEP1   */ { I_CLEAR, -1, -1, G_STRING, 0, DISABLED, 0L, "--------------------------", 0, 6, 26, 1 },
/* CLEAR   */ { I_FSEP, -1, -1, G_STRING, 0, 0, 0L, "  Clear scrollback   \007K ", 0, 7, 26, 1 },
/* FSEP    */ { I_QUIT, -1, -1, G_STRING, 0, DISABLED, 0L, "--------------------------", 0, 8, 26, 1 },
/* QUIT    */ { D_FILE, -1, -1, G_STRING, 0, 0, 0L, "  Quit                \007Q ", 0, 9, 26, 1 },
/* D_EDIT  */ { D_VIEW, I_COPY, I_SELALL, G_BOX, 0, 0, 0x00FF1100L, 0, 16, 0, 22, 4 },
/* COPY    */ { I_PASTE, -1, -1, G_STRING, 0, 0, 0L, "  Copy           \007C ", 0, 0, 22, 1 },
/* PASTE   */ { I_ESEP, -1, -1, G_STRING, 0, 0, 0L, "  Paste          \007V ", 0, 1, 22, 1 },
/* ESEP    */ { I_SELALL, -1, -1, G_STRING, 0, DISABLED, 0L, "----------------------", 0, 2, 22, 1 },
/* SELALL  */ { D_EDIT, -1, -1, G_STRING, 0, 0, 0L, "  Select all     \007A ", 0, 3, 22, 1 },
/* D_VIEW  */ { M_SCREEN, I_FSYS, I_PREVTAB, G_BOX, 0, 0, 0x00FF1100L, 0, 22, 0, 28, 12 },
/* FSYS    */ { I_FSYS8, -1, -1, G_STRING, 0, 0, 0L, "  System font           \0071 ", 0, 0, 28, 1 },
/* FSYS8   */ { I_F6X8, -1, -1, G_STRING, 0, 0, 0L, "  System font 8x8       \0072 ", 0, 1, 28, 1 },
/* F6X8    */ { I_FGDOS, -1, -1, G_STRING, 0, 0, 0L, "  6x8 font              \0073 ", 0, 2, 28, 1 },
/* FGDOS   */ { I_FFILE, -1, -1, G_STRING, 0, 0, 0L, "  GDOS font...          \007G ", 0, 3, 28, 1 },
/* FFILE   */ { I_VSEP, -1, -1, G_STRING, 0, 0, 0L, "  Amiga font (Topaz)... \0074 ", 0, 4, 28, 1 },
/* VSEP    */ { I_INVERSE, -1, -1, G_STRING, 0, DISABLED, 0L, "----------------------------", 0, 5, 28, 1 },
/* INVERSE */ { I_AMIGACOL, -1, -1, G_STRING, 0, 0, 0L, "  Inverse colours       \007I ", 0, 6, 28, 1 },
/* AMIGACOL*/ { I_AMIGAEDIT, -1, -1, G_STRING, 0, 0, 0L, "  Amiga colours         \007P ", 0, 7, 28, 1 },
/* AMIGAED */ { I_VSEP2, -1, -1, G_STRING, 0, 0, 0L, "  Amiga colour settings...  ", 0, 8, 28, 1 },
/* VSEP2   */ { I_NEXTTAB, -1, -1, G_STRING, 0, DISABLED, 0L, "----------------------------", 0, 9, 28, 1 },
/* NEXTTAB */ { I_PREVTAB, -1, -1, G_STRING, 0, 0, 0L, "  Next tab         ^Tab ", 0, 10, 28, 1 },
/* PREVTAB */ { D_VIEW, -1, -1, G_STRING, LASTOB, 0, 0L, "  Previous tab   ^\001Tab ", 0, 11, 28, 1 },
};
/* note: \007 is the Atari "Alternate" key symbol, \001 an up arrow (Shift) */

static void build_menu(void)
{
	int i;
	for (i = 0; i < M_COUNT; i++) {
		const struct mdef *d = &mdefs[i];
		menu[i].ob_next = d->next;
		menu[i].ob_head = d->head;
		menu[i].ob_tail = d->tail;
		menu[i].ob_type = d->type;
		menu[i].ob_flags = d->flags;
		menu[i].ob_state = d->state;
		menu[i].ob_spec.index = d->text ? (long)d->text : d->spec;
		menu[i].ob_x = d->x;
		menu[i].ob_y = d->y;
		menu[i].ob_width = d->w;
		menu[i].ob_height = d->h;
		rsrc_obfix(menu, i);
	}
	menu[M_ROOT].ob_width = menu[M_BAR].ob_width = menu[M_SCREEN].ob_width =
		desk_x + desk_w;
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
static unsigned char *line_at(session *s, int row) { return s->attrs + (long)ring(s, row) * width; }

static void clear_cells(session *s, int row, int from, int to)
{
	if (from < 0) from = 0;
	if (to > width) to = width;
	if (to <= from) return;
	memset(line_ch(s, row) + from, ' ', to - from);
	memset(line_at(s, row) + from, 0, to - from);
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
	memcpy(line_at(s, dst), line_at(s, src), width);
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

static void set_title(session *s, const char *t)
{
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
			s->osc[s->osc_len] = 0;
			s->esc_state = 0;
			if ((s->osc[0] == '0' || s->osc[0] == '2') && s->osc[1] == ';') set_title(s, s->osc + 2);
			else if (!strcmp(s->osc, "777;raw")) s->raw_keys = 1;       /* msh at its prompt */
			else if (!strcmp(s->osc, "777;cooked")) s->raw_keys = 0;    /* msh running a command */
			else if (!strcmp(s->osc, "777;newtab")) pending_newtab = s->win;  /* NEWSHELL */
		} else if (s->osc_len < (int)sizeof s->osc - 1) s->osc[s->osc_len++] = c;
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
	line_at(s, s->cy)[s->cx] = s->rev ? 1 : 0;
	s->dirty[s->cy] = 1;
	s->cx++;
}

static void term_write(session *s, const char *p, long n)
{
	while (n-- > 0) term_putc(s, (unsigned char)*p++);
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
static void draw_row(session *s, int r, const GRECT *area)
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
			int inv = (at[c] & 1) ^ (c == cur && !draw_amiga) ^ is_sel(s, absl, c);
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
		if (cur >= 0 && draw_amiga) {
			/* Amiga cursor: an orange block with the character in blue */
			short p2[4];
			int inv = (at[cur] & 1) ^ is_sel(s, absl, cur);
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

	fill_rect(x, y, ncols * cell_w, cell_h, bgc);
	for (c = 0; c < ncols; ) {
		char buf[MAXWIDTH + 1];
		int start = c, a = (at[c] & 1) ^ is_sel(s, absl, c), n = 0;
		while (c < ncols && ((at[c] & 1) ^ is_sel(s, absl, c)) == a) buf[n++] = ch[c++];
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
	if (cur >= 0 && draw_amiga) {
		/* Amiga cursor: an orange block with the character in blue */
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
	short d;
	if (w->ntabs < 2) return;
	use_colours(w);
	get_work(w, &work);
	tw = work.g_w / w->ntabs;
	if (tw > 22 * tab_cw) tw = 22 * tab_cw;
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
	vst_height(vdih, 6, &d, &d, &d, &d);
	for (i = 0; i < w->ntabs; i++) {
		session *s = w->tab[i];
		char label[64];
		short x = work.g_x + i * tw, pxy[10];
		int maxc = (tw - 6) / tab_cw, active = i == w->cur;
		fill_rect(x + 1, work.g_y + (active ? 1 : 2), tw - 2, tab_h - (active ? 1 : 3), active ? bgc : 0);
		pxy[0] = x; pxy[1] = work.g_y + tab_h - 1;
		pxy[2] = x; pxy[3] = work.g_y + (active ? 0 : 1);
		pxy[4] = x + tw - 1; pxy[5] = pxy[3];
		pxy[6] = x + tw - 1; pxy[7] = pxy[1];
		vswr_mode(vdih, MD_REPLACE);
		vsl_color(vdih, 1);
		v_pline(vdih, 4, pxy);
		snprintf(label, sizeof label, "%s%d %s", s->activity ? "*" : "", i + 1, s->title);
		if (maxc < 1) maxc = 1;
		if ((int)strlen(label) > maxc) label[maxc] = 0;
		vswr_mode(vdih, MD_TRANS);
		vst_color(vdih, active ? fgc : 1);
		v_gtext(vdih, x + 4, work.g_y + (tab_h - tab_ch) / 2, label);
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

/* redraw area of a window; if only_dirty, just rows flagged dirty */
static void redraw(win *w, const GRECT *area, int only_dirty)
{
	GRECT text, r, rowr, bar;
	session *s = cur_sess(w);
	int i;

	if (!s) return;
	use_colours(w);
	text_area(w, &text);
	get_work(w, &bar);
	bar.g_h = win_tabh(w);
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, 0);
	text_font();
	wind_get(w->wh, WF_FIRSTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	while (r.g_w > 0 && r.g_h > 0) {
		if (rect_isect(area, &r)) {
			GRECT rb = r;
			if (!only_dirty && bar.g_h && rect_isect(&bar, &rb)) draw_tabbar_clip(w, &rb);
			rb = r;
			if (rect_isect(&text, &rb)) {
				set_clip(&rb, 1);
				if (!only_dirty) fill_rect(rb.g_x, rb.g_y, rb.g_w, rb.g_h, bgc);
				for (i = 0; i < s->rows; i++) {
					if (only_dirty && !s->dirty[i]) continue;
					rowr.g_x = text.g_x; rowr.g_y = text.g_y + i * cell_h;
					rowr.g_w = text.g_w; rowr.g_h = cell_h;
					if (rect_isect(&rb, &rowr)) draw_row(s, i, &text);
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
	get_work(w, &r);
	redraw(w, &r, 0);
}

/* is the whole window work area visible as one rectangle? */
static int unobscured(win *w)
{
	GRECT r, work, d;
	if (top_win() != w) return 0;
	get_work(w, &work);
	d = work;
	{
		GRECT desk;
		desk.g_x = desk_x; desk.g_y = desk_y; desk.g_w = desk_w; desk.g_h = desk_h;
		if (!rect_isect(&desk, &d)) return 0;
		if (d.g_w != work.g_w || d.g_h != work.g_h) return 0;   /* partly off screen */
	}
	wind_get(w->wh, WF_FIRSTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	if (r.g_x != work.g_x || r.g_y != work.g_y || r.g_w != work.g_w || r.g_h != work.g_h) return 0;
	wind_get(w->wh, WF_NEXTXYWH, &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	return r.g_w == 0 || r.g_h == 0;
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
	} else if (s->all_dirty || s->scrolled >= s->rows) {
		redraw(w, &text, 0);
	} else {
		if (s->scrolled > 0) {
			if (unobscured(w) && !s->sel_on) blit_up(s, &text, s->scrolled);
			else for (i = 0; i < s->rows; i++) s->dirty[i] = 1;
		}
		redraw(w, &text, 1);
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
	text_area(w, &text);
	for (i = 0; i < w->ntabs; i++) resize_session(w->tab[i], text.g_h / cell_h, text.g_w / cell_w);
	w->last_slpos = w->last_slsize = -1;
}

/* snap a window's outer rectangle so the text area is whole cells */
static void snap(win *w, GRECT *r)
{
	short wx, wy, ww, wh2;
	int th = win_tabh(w);
	wind_calc(WC_WORK, wkind, r->g_x, r->g_y, r->g_w, r->g_h, &wx, &wy, &ww, &wh2);
	/* The window may be any size, so it can reach the screen edge (as
	 * an Amiga Shell window does); the text uses whole character cells
	 * and the strip left over at the right and bottom is background. */
	wh2 -= th;
	if (ww > width * cell_w) ww = width * cell_w;       /* no wider than the buffers */
	if (wh2 > max_rows * cell_h) wh2 = max_rows * cell_h;
	if (ww < 10 * cell_w) ww = 10 * cell_w;
	if (wh2 < 3 * cell_h) wh2 = 3 * cell_h;
	wh2 += th;
	wind_calc(WC_BORDER, wkind, wx, wy, ww, wh2, &r->g_x, &r->g_y, &r->g_w, &r->g_h);
}

static void apply_geometry(win *w, GRECT *r)
{
	snap(w, r);
	wind_set(w->wh, WF_CURRXYWH, r->g_x, r->g_y, r->g_w, r->g_h);
	layout_win(w);
	redraw_all(w);
	update_slider(w);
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

/* An Amiga diskfont (e.g. FONTS:topaz/8): an AmigaDOS load file whose
 * first hunk holds  MOVEQ #-1,D0 / RTS, a DiskFontHeader and the
 * TextFont.  Its pointers, not yet relocated, are offsets into the hunk. */
static int parse_amiga_font(const unsigned char *b, long len)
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
		if (loud) form_alert(1, "[1][ Can't open the font file. ][ OK ]");
		return -1;
	}
	len = Fseek(0, (short)fd, 2);
	Fseek(0, (short)fd, 0);
	b = (len > 0 && len < 200000L) ? malloc(len) : 0;
	if (b && Fread((short)fd, len, b) == len) {
		if (parse_amiga_font(b, len) == 0) ok = 0;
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
		if (loud) form_alert(1, "[1][ That is not a font MSTerm | can read: an Amiga diskfont | (FONTS:topaz/8 ...) or a raw | 8x8 / 8x16 font of 2048 or | 4096 bytes. ][ OK ]");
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

/* View > Amiga font...: pick a font file with the file selector */
static void font_file_dialog(void)
{
	static char dir[300], name[20];
	short btn = 0;
	char full[330], *bs;
	if (!dir[0]) {
		if (ff_path[0]) {
			strncpy(dir, ff_path, sizeof dir - 1);
			bs = strrchr(dir, '\\');
			if (bs) { strncpy(name, bs + 1, sizeof name - 1); strcpy(bs + 1, "*.*"); }
		} else sprintf(dir, "%sFONTS\\*.*", app_dir);
	}
	if (!fsel_exinput(dir, name, &btn, "Amiga font (e.g. topaz/8)") || btn != 1 || !name[0]) return;
	strcpy(full, dir);
	bs = strrchr(full, '\\');
	if (bs) bs[1] = 0;
	strcat(full, name);
	if (load_font_file(full, 1) < 0) return;
	strcpy(ff_path, full);
	set_font(FONT_FILE);
}

static void set_font(int mode)
{
	short d, cellw, cellh;
	int i;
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
		 * the Amiga's 640x256 pixels are about twice as tall as wide,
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
	menu_icheck(menu, I_FSYS, mode == FONT_SYS);
	menu_icheck(menu, I_FSYS8, mode == FONT_SYS8);
	menu_icheck(menu, I_F6X8, mode == FONT_6X8);
	menu_icheck(menu, I_FGDOS, mode == FONT_GDOS);
	menu_icheck(menu, I_FFILE, mode == FONT_FILE);
	for (i = 0; i < MAXWIN; i++) if (wins[i].used) reshape_win(&wins[i]);
}

/* text and background pens for drawing window w: the Amiga pens only
 * for the active window that uses them, the normal ones elsewhere */
static void use_colours(struct win *w)
{
	draw_amiga = w && w->amiga && w == pal_win && pal_applied;
	if (draw_amiga) {
		short blue = amiga_base, white = amiga_base + 1;
		fgc = inverse ? blue : white;
		bgc = inverse ? white : blue;
		cur_pen = amiga_base + 3;
	} else {
		fgc = inverse ? 0 : 1;
		bgc = inverse ? 1 : 0;
		cur_pen = 1;
	}
}

static void set_inverse(int on)
{
	int i;
	inverse = on;
	menu_icheck(menu, I_INVERSE, on);
	for (i = 0; i < MAXWIN; i++) if (wins[i].used) redraw_all(&wins[i]);
}

static void pal_vdi(unsigned short rgb12, short *out)
{
	out[0] = (short)(((rgb12 >> 8) & 15) * 1000L / 15);
	out[1] = (short)(((rgb12 >> 4) & 15) * 1000L / 15);
	out[2] = (short)((rgb12 & 15) * 1000L / 15);
}

/* put the Amiga colours into the palette (again, if they changed), or
 * the screen's own colours back */
static void amiga_palette(int on)
{
	int i;
	if (!on && !pal_applied) return;
	for (i = 0; i < 4; i++) {
		if (on) {
			short rgb[3];
			if (!pal_applied) vq_color(vdih, amiga_base + i, 0, saved_rgb[i]);
			pal_vdi(pal12[i], rgb);
			vs_color(vdih, amiga_base + i, rgb);
		} else vs_color(vdih, amiga_base + i, saved_rgb[i]);
	}
	pal_applied = on;
}

/* follow the active window: called on window messages and regularly.
 * With 16 or more colours the Amiga colours go into four spare pens
 * (12-15); with four (ST medium resolution) into the whole palette. */
static void update_palette(void)
{
	win *top = top_win(), *want = top && top->amiga ? top : 0, *old = pal_win;
	static int shown = -1;
	int chk = top ? top->amiga : amiga_cols;
	if (n_colours < 4) want = 0;
	if (chk != shown) { menu_icheck(menu, I_AMIGACOL, chk); shown = chk; }
	if (want == pal_win) return;
	pal_win = want;
	amiga_palette(want != 0);
	if (old && old->used) redraw_all(old);
	if (want) redraw_all(want);
}

/* View > Amiga colours: switch them on or off for the top window */
static void set_amiga_cols(int on)
{
	win *w = top_win();
	if (on && n_colours < 4) {
		form_alert(1, "[1][ The Amiga colours need a | colour screen (4 or more | colours). ][ OK ]");
		return;
	}
	amiga_base = n_colours >= 16 ? 12 : 0;
	amiga_cols = on;                    /* new windows follow the last choice */
	if (w) {
		w->amiga = on;
		if (w == pal_win && !on) { pal_win = 0; amiga_palette(0); }
		redraw_all(w);
	}
	update_palette();
}

/* --- View > Amiga colour settings... --- */
enum { CD_BOX, CD_TITLE, CD_NOTE, CD_BG, CD_TEXT, CD_CUR, CD_WB13, CD_WB20, CD_OK, CD_CANCEL, CD_COUNT };
static OBJECT cdlg[CD_COUNT];
static TEDINFO cted[3];
static char c_text[3][4], c_tmpl[3][24], c_valid[4] = "XXX";
static const char *c_label[3] = { "Background: $", "Text:       $", "Cursor:     $" };
static const int c_pen[3] = { 0, 1, 3 };

static void cd_obj(int i, int type, int flags, int state, long spec, int x, int y, int w, int h)
{
	cdlg[i].ob_next = (i == CD_COUNT - 1) ? CD_BOX : i + 1;
	cdlg[i].ob_head = cdlg[i].ob_tail = -1;
	cdlg[i].ob_type = type;
	cdlg[i].ob_flags = flags;
	cdlg[i].ob_state = state;
	cdlg[i].ob_spec.index = spec;
	cdlg[i].ob_x = x; cdlg[i].ob_y = y; cdlg[i].ob_width = w; cdlg[i].ob_height = h;
}

static void build_colour_dialog(void)
{
	int i;
	cd_obj(CD_BOX, G_BOX, 0, OUTLINED, 0x00021100L, 0, 0, 44, 13);
	cdlg[CD_BOX].ob_next = -1;
	cdlg[CD_BOX].ob_head = CD_TITLE;
	cdlg[CD_BOX].ob_tail = CD_CANCEL;
	cd_obj(CD_TITLE, G_STRING, 0, 0, (long)"MSTerm - Amiga colours", 2, 1, 22, 1);
	cd_obj(CD_NOTE, G_STRING, 0, 0, (long)"Amiga $RGB values, 0-F for each gun", 2, 2, 38, 1);
	for (i = 0; i < 3; i++) {
		memset(&cted[i], 0, sizeof cted[i]);
		sprintf(c_tmpl[i], "%s___", c_label[i]);
		cted[i].te_ptext = c_text[i];
		cted[i].te_ptmplt = c_tmpl[i];
		cted[i].te_pvalid = c_valid;
		cted[i].te_font = 3;
		cted[i].te_color = 0x1180;
		cted[i].te_txtlen = 4;
		cted[i].te_tmplen = strlen(c_tmpl[i]) + 1;
		cd_obj(CD_BG + i, G_FTEXT, EDITABLE, 0, (long)&cted[i], 4, 4 + i, 16, 1);
	}
	cd_obj(CD_WB13, G_BUTTON, SELECTABLE | EXIT, 0, (long)"Workbench 1.3", 4, 8, 16, 1);
	cd_obj(CD_WB20, G_BUTTON, SELECTABLE | EXIT, 0, (long)"Workbench 2.0", 23, 8, 16, 1);
	cd_obj(CD_OK, G_BUTTON, SELECTABLE | DEFAULT | EXIT, 0, (long)"OK", 20, 11, 9, 1);
	cd_obj(CD_CANCEL, G_BUTTON, SELECTABLE | EXIT | LASTOB, 0, (long)"Cancel", 31, 11, 10, 1);
	for (i = 0; i < CD_COUNT; i++) rsrc_obfix(cdlg, i);
}

static void cd_fill(const unsigned short *p)
{
	int i;
	for (i = 0; i < 3; i++) sprintf(c_text[i], "%03X", p[c_pen[i]] & 0xfff);
}

static int cd_parse(unsigned short *p)
{
	int i, k;
	for (i = 0; i < 3; i++) {
		unsigned v = 0;
		if (strlen(c_text[i]) != 3) return -1;
		for (k = 0; k < 3; k++) {
			int c = toupper((unsigned char)c_text[i][k]);
			if (c >= '0' && c <= '9') v = v * 16 + (c - '0');
			else if (c >= 'A' && c <= 'F') v = v * 16 + (c - 'A' + 10);
			else return -1;
		}
		p[c_pen[i]] = v;
	}
	return 0;
}

static void colour_dialog(void)
{
	short x, y, w, h, btn;
	unsigned short np[4];
	int i;
	if (n_colours < 4) {
		form_alert(1, "[1][ The Amiga colours need a | colour screen (4 or more | colours). ][ OK ]");
		return;
	}
	memcpy(np, pal12, sizeof np);
	cd_fill(np);
	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);
	form_center(cdlg, &x, &y, &w, &h);
	form_dial(FMD_START, 0, 0, 0, 0, x, y, w, h);
	objc_draw(cdlg, CD_BOX, 8, x, y, w, h);
	for (;;) {
		btn = form_do(cdlg, CD_BG) & 0x7fff;
		cdlg[btn].ob_state &= ~SELECTED;
		if (btn == CD_WB13 || btn == CD_WB20) {
			memcpy(np, btn == CD_WB13 ? pal_wb13 : pal_wb20, sizeof np);
			cd_fill(np);
			objc_draw(cdlg, CD_BOX, 8, x, y, w, h);
			continue;
		}
		if (btn == CD_OK && cd_parse(np) < 0) {
			form_alert(1, "[1][ Each colour is three hex | digits, 0-9 and A-F, | e.g. 05A. ][ OK ]");
			objc_draw(cdlg, CD_BOX, 8, x, y, w, h);
			continue;
		}
		break;
	}
	form_dial(FMD_FINISH, 0, 0, 0, 0, x, y, w, h);
	wind_update(END_MCTRL);
	wind_update(END_UPDATE);
	if (btn != CD_OK) return;
	memcpy(pal12, np, sizeof pal12);
	if (pal_applied) amiga_palette(1);           /* show the new colours now */
	for (i = 0; i < MAXWIN; i++) if (wins[i].used && wins[i].amiga) redraw_all(&wins[i]);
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

static int start_child(session *s)
{
	char name[40], tail[128], num[16], *env;
	long slave = -1, o0, o1, o2;
	short p_in[2], p_out[2];
	int i;

	s->master = s->to_child = s->from_child = -1;
	s->tty_mode = 0;
	for (i = 0; i < 200 && s->master < 0 && use_pty; i++) {
		sprintf(name, "U:\\PIPE\\MSTERM.%d", pipe_counter++ % 1000);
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
		if (Fpipe(p_in) < 0 || Fpipe(p_out) < 0) return -1;
		s->to_child = p_in[1];
		s->from_child = p_out[0];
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
	setenv("MSTERM_ID", num, 1);              /* AmigaDOS shells show it as the CLI number */
	s->raw_keys = 0;
	if (settings[S_STARTDIR][0] && chdir(settings[S_STARTDIR]) < 0) {
		term_puts(s, "[cannot change to start directory ");
		term_puts(s, settings[S_STARTDIR]);
		term_puts(s, "]\r\n");
	}
	env = build_env(prog, prog_args);

	o0 = Fdup(0); o1 = Fdup(1); o2 = Fdup(2);
	if (s->tty_mode) {
		/* Note: we must NOT make the pseudo-tty our own controlling
		 * terminal (Fforce(-1, ...)).  Once the shell owns it, MiNT's job
		 * control would treat MSTerm as a background job and stop it with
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
	Fforce(0, o0); Fforce(1, o1); Fforce(2, o2);
	Fclose(o0); Fclose(o1); Fclose(o2);
	if (s->tty_mode) Fclose(slave);
	else { Fclose(p_in[0]); Fclose(p_out[1]); }
	free(env);

	if (s->child_pid < 0) {
		char msg[300];
		sprintf(msg, "Cannot start %s (error %ld)\r\n", prog, s->child_pid);
		term_puts(s, msg);
		s->child_gone = 1;
		return -1;
	}
	if (!s->tty_mode)
		term_puts(s, "[no pseudo-tty available: using pipes, local line editing]\r\n");
	return 0;
}

static void stop_child(session *s)
{
	if (s->child_pid > 0 && !s->child_gone) {
		Pkill(-s->child_pid, SIGHUP);
		Pkill(s->child_pid, SIGHUP);
	}
	if (s->master >= 0) Fclose(s->master);
	if (s->to_child >= 0) Fclose(s->to_child);
	if (s->from_child >= 0) Fclose(s->from_child);
	s->master = s->to_child = s->from_child = -1;
	s->child_pid = -1;
}

static void send_bytes(session *s, const char *p, long n)
{
	long fd = s->tty_mode ? s->master : s->to_child;
	if (fd >= 0 && !s->child_gone) Fwrite(fd, n, p);
}

/* read whatever the child wrote; returns bytes read */
static long drain(session *s)
{
	char buf[2048];
	long fd = s->tty_mode ? s->master : s->from_child, n, total = 0;
	int loops = 8;
	if (fd < 0) return 0;
	while (loops-- > 0) {
		n = Finstat(fd);
		if (n <= 0) break;
		if (n > (long)sizeof buf) n = sizeof buf;
		n = Fread(fd, n, buf);
		if (n <= 0) break;
		term_write(s, buf, n);
		total += n;
	}
	return total;
}

/* fallback mode: we do the line editing and echo ourselves */
static void cooked_key(session *s, int ascii)
{
	if (ascii == 3 || ascii == 26) {                    /* ^C ^Z */
		int sig = ascii == 3 ? SIGINT : SIGTSTP;
		if (s->child_pid > 0) { Pkill(-s->child_pid, sig); Pkill(s->child_pid, sig); }
		s->cooked_len = 0;
		term_puts(s, ascii == 3 ? "^C\r\n" : "^Z\r\n");
	} else if (ascii == '\r' || ascii == '\n') {
		s->cooked[s->cooked_len++] = '\n';
		send_bytes(s, s->cooked, s->cooked_len);
		s->cooked_len = 0;
		term_puts(s, "\r\n");
	} else if (ascii == 8 || ascii == 127) {
		if (s->cooked_len > 0) { s->cooked_len--; term_puts(s, "\b \b"); }
	} else if (ascii == 21) {
		while (s->cooked_len > 0) { s->cooked_len--; term_puts(s, "\b \b"); }
	} else if (ascii >= 32 && s->cooked_len < (int)sizeof s->cooked - 2) {
		char c = (char)ascii;
		s->cooked[s->cooked_len++] = c;
		term_write(s, &c, 1);
	}
}

/* ---------------------------------------------------------------- */
/* sessions and windows                                              */
/* ---------------------------------------------------------------- */
static void update_titles(win *w)
{
	session *s = cur_sess(w);
	int n = (int)(w - wins) + 1;
	if (!s) return;
	if (s->title[0]) snprintf(w->title, sizeof w->title, " %s %d: %s ", APPNAME, n, s->title);
	else snprintf(w->title, sizeof w->title, " %s %d ", APPNAME, n);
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
	s->attrs = malloc((long)sb_lines * width);
	s->dirty = malloc(max_rows + 1);
	if (!s->chars || !s->attrs || !s->dirty) {
		free(s->chars); free(s->attrs); free(s->dirty);
		return 0;
	}
	memset(s->chars, ' ', (long)sb_lines * width);
	memset(s->attrs, 0, (long)sb_lines * width);
	memset(s->dirty, 0, max_rows + 1);
	s->used = 1;
	s->win = w;
	s->wrap = s->curs_on = 1;
	s->drawn_cy = -1;
	s->rows = 25; s->cols = 80;
	s->filled = s->rows;
	s->master = s->to_child = s->from_child = -1;
	s->child_pid = -1;
	strcpy(s->title, amiga ? "AmigaShell" : "msh");
	return s;
}

static void free_session(session *s)
{
	stop_child(s);
	free(s->chars); free(s->attrs); free(s->dirty); free(s->paste_buf);
	s->used = 0;
}

static void switch_tab(win *w, int idx)
{
	session *s;
	if (idx < 0 || idx >= w->ntabs) return;
	w->cur = idx;
	s = w->tab[idx];
	s->activity = 0;
	s->all_dirty = 1;
	w->last_slpos = w->last_slsize = -1;
	update_titles(w);
	redraw_all(w);
	update_slider(w);
	s->all_dirty = 0;
	s->scrolled = 0;
	memset(s->dirty, 0, max_rows);
	s->drawn_cy = s->view == 0 ? s->cy : -1;
	s->drawn_cx = s->cx;
}

static int add_tab(win *w)
{
	session *s;
	int had_bar = win_tabh(w) > 0;
	GRECT text;
	if (w->ntabs >= MAXTAB) {
		form_alert(1, "[1][ This window already has | the maximum number of tabs. ][ OK ]");
		return -1;
	}
	s = new_session(w);
	if (!s) {
		form_alert(1, "[3][ Not enough memory for | another shell. ][ OK ]");
		return -1;
	}
	w->tab[w->ntabs++] = s;
	w->cur = w->ntabs - 1;
	if (!had_bar && win_tabh(w) > 0) reshape_win(w);   /* tab bar appears */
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

static int new_window(void)
{
	win *w = 0;
	GRECT r;
	int i, n = 0;
	for (i = 0; i < MAXWIN; i++) {
		if (!wins[i].used) { if (!w) w = &wins[i]; }
		else n++;
	}
	if (!w) {
		form_alert(1, "[1][ No more windows available. ][ OK ]");
		return -1;
	}
	memset(w, 0, sizeof *w);
	w->wh = wind_create(wkind, desk_x, desk_y, desk_w, desk_h);
	if (w->wh < 0) {
		form_alert(1, "[3][ The AES has no more windows. ][ OK ]");
		return -1;
	}
	w->used = 1;
	w->amiga = amiga_cols && n_colours >= 4;
	w->last_slpos = w->last_slsize = -1;
	wind_calc(WC_BORDER, wkind, desk_x, desk_y, 80 * cell_w, 25 * cell_h,
	          &r.g_x, &r.g_y, &r.g_w, &r.g_h);
	if (r.g_w > desk_w) r.g_w = desk_w;
	if (r.g_h > desk_h) r.g_h = desk_h;
	r.g_x = desk_x + (desk_w - r.g_w) / 2 + n * 16;
	r.g_y = desk_y + (desk_h - r.g_h) / 2 + n * 16;
	if (r.g_x + r.g_w > desk_x + desk_w) r.g_x = desk_x + desk_w - r.g_w;
	if (r.g_y + r.g_h > desk_y + desk_h) r.g_y = desk_y + desk_h - r.g_h;
	snap(w, &r);
	sprintf(w->title, " %s %d ", APPNAME, (int)(w - wins) + 1);
	wind_set_str(w->wh, WF_NAME, w->title);
	wind_open(w->wh, r.g_x, r.g_y, r.g_w, r.g_h);
	if (add_tab(w) < 0) { close_window(w); return -1; }
	return 0;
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
		Dcreate(dir);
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
	if (!f) {
		form_alert(1, "[3][ Cannot write the clipboard | (SCRAP.TXT). ][ OK ]");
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
		if (tw > 22 * tab_cw) tw = 22 * tab_cw;
		if (mx - work.g_x < tw * w->ntabs) switch_tab(w, (mx - work.g_x) / tw);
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
	wind_update(BEG_MCTRL);
	for (;;) {
		long nl;
		int nc;
		graf_mkstate(&mx, &my, &mb, &ks);
		if (!(mb & 1)) break;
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
/* settings: environment for the shells, saved in MSTERM.INF         */
/* ---------------------------------------------------------------- */
static const char *s_label[S_COUNT] = {
	"PATH:     ", "HOME:     ", "MANPATH:  ", "PAGER:    ",
	"Shell:    ", "Start in: ", "Other:    "
};
static const char *s_key[S_COUNT] = {
	"PATH", "HOME", "MANPATH", "PAGER", "SHELLPRG", "STARTDIR", "EXTRA"
};

/* Default settings: the shell's PATH and MANPATH are MSHELL's own
 * folders, assuming the installation in C:\MSHELL\ATARI, and are not
 * inherited from the desktop's environment.  MSTERM.INF (written by the
 * Environment dialog) overrides them. */
#define INSTALL_DIR "C:\\MSHELL\\ATARI"

static void settings_from_env(void)
{
	const char *home = getenv("HOME");
	strcpy(settings[S_PATH], INSTALL_DIR "\\BIN");
	strcpy(settings[S_MANPATH], INSTALL_DIR "\\MAN");
	strncpy(settings[S_HOME], home ? home : "", SLEN);
	settings[S_HOME][SLEN] = 0;
	strcpy(settings[S_PAGER], "less");
}

static int want_inverse = -1, want_amiga = -1;

static void load_inf(void)
{
	FILE *f = fopen(inf_path, "r");
	char line[400];
	int i;
	if (!f) return;
	while (fgets(line, sizeof line, f)) {
		char *eq, *e = line + strlen(line);
		while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
		if (line[0] == '#' || !(eq = strchr(line, '='))) continue;
		*eq++ = 0;
		for (i = 0; i < S_COUNT; i++)
			if (!strcmp(line, s_key[i])) { strncpy(settings[i], eq, SLEN); settings[i][SLEN] = 0; }
		if (!strcmp(line, "FONT")) font_mode = atoi(eq);
		if (!strcmp(line, "GDOSFONT")) gdos_id = atoi(eq);
		if (!strcmp(line, "GDOSPT")) gdos_pt = atoi(eq);
		if (!strcmp(line, "SCROLLBACK")) sb_lines = atoi(eq);
		if (!strcmp(line, "INVERSE")) want_inverse = atoi(eq);
		if (!strcmp(line, "AMIGACOLOURS")) want_amiga = atoi(eq);
		if (!strcmp(line, "AMIGAFONT")) { strncpy(ff_path, eq, sizeof ff_path - 1); ff_path[sizeof ff_path - 1] = 0; }
		if (!strcmp(line, "AMIGAFONTDOUBLE")) ff_dbl_pref = atoi(eq);
		if (!strcmp(line, "AMIGAPALETTE")) {
			unsigned a, b2, c, d;
			if (sscanf(eq, "%x,%x,%x,%x", &a, &b2, &c, &d) == 4) {
				pal12[0] = a & 0xfff; pal12[1] = b2 & 0xfff; pal12[2] = c & 0xfff; pal12[3] = d & 0xfff;
			}
		}
		if (!strcmp(line, "PTY")) use_pty = atoi(eq) != 0;
		if (!strcmp(line, "PERSONALITY")) amiga = !strcasecmp(eq, "amiga");
	}
	fclose(f);
}

static int save_inf(void)
{
	FILE *f = fopen(inf_path, "w");
	int i;
	if (!f) return -1;
	fprintf(f, "# MSTERM.INF - settings for MSTerm\n");
	for (i = 0; i < S_COUNT; i++) fprintf(f, "%s=%s\n", s_key[i], settings[i]);
	fprintf(f, "FONT=%d\nSCROLLBACK=%d\nINVERSE=%d\nPTY=%d\n", font_mode, sb_lines, inverse, use_pty);
	fprintf(f, "GDOSFONT=%d\nGDOSPT=%d\n", gdos_id, gdos_pt);
	fprintf(f, "AMIGAFONT=%s\nAMIGAFONTDOUBLE=%d\n", ff_path, ff_dbl_pref);
	fprintf(f, "PERSONALITY=%s\n", amiga ? "amiga" : "mint");
	fprintf(f, "AMIGACOLOURS=%d\nAMIGAPALETTE=%03X,%03X,%03X,%03X\n", amiga_cols,
	        pal12[0], pal12[1], pal12[2], pal12[3]);
	fclose(f);
	return 0;
}

static void apply_settings(void)
{
	char extra[SLEN + 1], *p, *tok;
	int i;
	for (i = 0; i <= S_PAGER; i++) {
		if (settings[i][0]) setenv(s_key[i], settings[i], 1);
		else unsetenv(s_key[i]);
	}
	setenv("MSH_PERSONALITY", amiga ? "amiga" : "mint", 1);
	strcpy(extra, settings[S_EXTRA]);
	for (p = extra; (tok = strtok(p, " ")) != 0; p = 0) {
		char *eq = strchr(tok, '=');
		if (eq && eq != tok) { *eq = 0; setenv(tok, eq + 1, 1); }
	}
	if (!prog_from_cmdline) {
		const char *env = getenv("MSHELL");
		if (settings[S_SHELL][0]) strcpy(prog, settings[S_SHELL]);
		else if (env && *env) { strncpy(prog, env, sizeof prog - 1); prog[sizeof prog - 1] = 0; }
		else sprintf(prog, "%sMSH.TTP", app_dir);
	}
}

/* --- the Environment dialog --- */
enum { DL_BOX, DL_TITLE, DL_F0, DL_PLABEL = DL_F0 + S_COUNT, DL_PMINT, DL_PAMIGA, DL_NOTE,
       DL_OK, DL_SAVE, DL_CANCEL, DL_COUNT };
static OBJECT dlg[DL_COUNT];
static TEDINFO ted[S_COUNT];
static char d_text[S_COUNT][SLEN + 1];
static char d_tmpl[S_COUNT][SLEN + 16];
static char d_valid[SLEN + 1];

static void dlg_obj(int i, int type, int flags, int state, long spec, int x, int y, int w, int h)
{
	dlg[i].ob_next = (i == DL_COUNT - 1) ? DL_BOX : i + 1;
	dlg[i].ob_head = dlg[i].ob_tail = -1;
	dlg[i].ob_type = type;
	dlg[i].ob_flags = flags;
	dlg[i].ob_state = state;
	dlg[i].ob_spec.index = spec;
	dlg[i].ob_x = x; dlg[i].ob_y = y; dlg[i].ob_width = w; dlg[i].ob_height = h;
}

static void build_dialog(void)
{
	int i, w = SLEN + 14;
	memset(d_valid, 'X', SLEN);
	d_valid[SLEN] = 0;
	dlg_obj(DL_BOX, G_BOX, 0, OUTLINED, 0x00021100L, 0, 0, w, S_COUNT + 9);
	dlg[DL_BOX].ob_next = -1;
	dlg[DL_BOX].ob_head = DL_TITLE;
	dlg[DL_BOX].ob_tail = DL_CANCEL;
	dlg_obj(DL_TITLE, G_STRING, 0, 0, (long)"MSTerm - shell environment", 2, 1, 26, 1);
	for (i = 0; i < S_COUNT; i++) {
		memset(&ted[i], 0, sizeof ted[i]);
		strcpy(d_tmpl[i], s_label[i]);
		memset(d_tmpl[i] + strlen(s_label[i]), '_', SLEN);
		d_tmpl[i][strlen(s_label[i]) + SLEN] = 0;
		ted[i].te_ptext = d_text[i];
		ted[i].te_ptmplt = d_tmpl[i];
		ted[i].te_pvalid = d_valid;
		ted[i].te_font = 3;
		ted[i].te_just = 0;
		ted[i].te_color = 0x1180;
		ted[i].te_thickness = 0;
		ted[i].te_txtlen = SLEN + 1;
		ted[i].te_tmplen = strlen(d_tmpl[i]) + 1;
		dlg_obj(DL_F0 + i, G_FTEXT, EDITABLE, 0, (long)&ted[i], 2, 3 + i, w - 4, 1);
	}
	/* shell personality: two radio buttons */
	dlg_obj(DL_PLABEL, G_STRING, 0, 0, (long)"Personality:", 2, S_COUNT + 4, 12, 1);
	dlg_obj(DL_PMINT, G_BUTTON, SELECTABLE | RBUTTON, 0, (long)"MiNT (bash-like)", 15, S_COUNT + 4, 18, 1);
	dlg_obj(DL_PAMIGA, G_BUTTON, SELECTABLE | RBUTTON, 0, (long)"AmigaDOS", 35, S_COUNT + 4, 12, 1);
	dlg_obj(DL_NOTE, G_STRING, 0, 0,
	        (long)"Shell empty = MSH.TTP next to MSTERM. Other: NAME=value ...", 2, S_COUNT + 6, w - 4, 1);
	dlg_obj(DL_OK, G_BUTTON, SELECTABLE | DEFAULT | EXIT, 0, (long)"OK", w - 34, S_COUNT + 7, 8, 1);
	dlg_obj(DL_SAVE, G_BUTTON, SELECTABLE | EXIT, 0, (long)"Save", w - 24, S_COUNT + 7, 8, 1);
	dlg_obj(DL_CANCEL, G_BUTTON, SELECTABLE | EXIT | LASTOB, 0, (long)"Cancel", w - 14, S_COUNT + 7, 10, 1);
	for (i = 0; i < DL_COUNT; i++) rsrc_obfix(dlg, i);
}

static void restart_session(session *s);

static void env_dialog(void)
{
	short x, y, w, h, btn;
	int i;
	for (i = 0; i < S_COUNT; i++) strcpy(d_text[i], settings[i]);
	dlg[DL_PMINT].ob_state = amiga ? 0 : SELECTED;
	dlg[DL_PAMIGA].ob_state = amiga ? SELECTED : 0;
	wind_update(BEG_UPDATE);
	wind_update(BEG_MCTRL);
	form_center(dlg, &x, &y, &w, &h);
	form_dial(FMD_START, 0, 0, 0, 0, x, y, w, h);
	objc_draw(dlg, DL_BOX, 8, x, y, w, h);
	btn = form_do(dlg, DL_F0) & 0x7fff;
	dlg[btn].ob_state &= ~SELECTED;
	form_dial(FMD_FINISH, 0, 0, 0, 0, x, y, w, h);
	wind_update(END_MCTRL);
	wind_update(END_UPDATE);
	if (btn == DL_CANCEL) return;

	for (i = 0; i < S_COUNT; i++) strcpy(settings[i], d_text[i]);
	{
		int was = amiga;
		amiga = (dlg[DL_PAMIGA].ob_state & SELECTED) != 0;
		/* the Amiga personality brings the Amiga font, if one is set */
		if (amiga && !was && ff_loaded) set_font(FONT_FILE);
		else if (!amiga && was && font_mode == FONT_FILE) set_font(desk_h < 300 ? FONT_SYS8 : FONT_SYS);
	}
	if (btn == DL_SAVE && save_inf() < 0)
		form_alert(1, "[3][ Could not write MSTERM.INF ][ OK ]");
	apply_settings();
	if (form_alert(1, "[2][ The new settings apply to shells | started from now on. | "
	                  "Restart the shell in this tab? ][Restart|Later]") == 1)
		restart_session(cur_sess(top_win()));
}


/* ---------------------------------------------------------------- */
/* GDOS font dialog                                                  */
/* ---------------------------------------------------------------- */
enum { FD_BOX, FD_TITLE, FD_FLABEL, FD_PREV, FD_NAME, FD_NEXT, FD_SLABEL, FD_MINUS,
       FD_SIZE, FD_PLUS, FD_KIND, FD_NOTE, FD_OK, FD_CANCEL, FD_COUNT };
static OBJECT fdlg[FD_COUNT];
static char fd_name_txt[34], fd_size_txt[12], fd_kind_txt[40];

static void fd_obj(int i, int type, int flags, int state, long spec, int x, int y, int w, int h)
{
	fdlg[i].ob_next = (i == FD_COUNT - 1) ? FD_BOX : i + 1;
	fdlg[i].ob_head = fdlg[i].ob_tail = -1;
	fdlg[i].ob_type = type;
	fdlg[i].ob_flags = flags;
	fdlg[i].ob_state = state;
	fdlg[i].ob_spec.index = spec;
	fdlg[i].ob_x = x; fdlg[i].ob_y = y; fdlg[i].ob_width = w; fdlg[i].ob_height = h;
}

static void build_font_dialog(void)
{
	int i;
	fd_obj(FD_BOX, G_BOX, 0, OUTLINED, 0x00021100L, 0, 0, 48, 12);
	fdlg[FD_BOX].ob_next = -1;
	fdlg[FD_BOX].ob_head = FD_TITLE;
	fdlg[FD_BOX].ob_tail = FD_CANCEL;
	fd_obj(FD_TITLE, G_STRING, 0, 0, (long)"MSTerm - console font (GDOS)", 2, 1, 28, 1);
	fd_obj(FD_FLABEL, G_STRING, 0, 0, (long)"Font:", 2, 3, 5, 1);
	fd_obj(FD_PREV, G_BUTTON, TOUCHEXIT, 0, (long)"\004", 8, 3, 3, 1);   /* left arrow */
	fd_obj(FD_NAME, G_BUTTON, 0, 0, (long)fd_name_txt, 12, 3, 30, 1);
	fd_obj(FD_NEXT, G_BUTTON, TOUCHEXIT, 0, (long)"\003", 43, 3, 3, 1);  /* right arrow */
	fd_obj(FD_SLABEL, G_STRING, 0, 0, (long)"Size:", 2, 5, 5, 1);
	fd_obj(FD_MINUS, G_BUTTON, TOUCHEXIT, 0, (long)"-", 8, 5, 3, 1);
	fd_obj(FD_SIZE, G_BUTTON, 0, 0, (long)fd_size_txt, 12, 5, 10, 1);
	fd_obj(FD_PLUS, G_BUTTON, TOUCHEXIT, 0, (long)"+", 23, 5, 3, 1);
	fd_obj(FD_KIND, G_STRING, 0, 0, (long)fd_kind_txt, 12, 7, 34, 1);
	fd_obj(FD_NOTE, G_STRING, 0, 0, (long)"Fixed-width fonts suit a console best.", 2, 8, 44, 1);
	fd_obj(FD_OK, G_BUTTON, SELECTABLE | DEFAULT | EXIT, 0, (long)"OK", 24, 10, 9, 1);
	fd_obj(FD_CANCEL, G_BUTTON, SELECTABLE | EXIT | LASTOB, 0, (long)"Cancel", 36, 10, 10, 1);
	for (i = 0; i < FD_COUNT; i++) rsrc_obfix(fdlg, i);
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
	sprintf(fd_size_txt, "%d pt", pt);
	vst_font(vdih, font_ids[idx]);
	vst_point(vdih, pt, &d, &d, &d, &d);
	sprintf(fd_kind_txt, "%-12s (font %d of %d)", ascii_fixed() ? "fixed width" : "proportional",
	        idx + 1, nfonts);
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

	if (!gdos_ok) {
		form_alert(1, "[1][ No GDOS is loaded. | | Install NVDI, SpeedoGDOS, FSMGDOS | "
		              "or AMCGDOS to use other fonts. ][ OK ]");
		return;
	}
	graf_mouse(BUSYBEE, 0);
	load_gdos_fonts();
	graf_mouse(ARROW, 0);
	if (!nfonts) {
		form_alert(1, "[1][ GDOS has no fonts to offer. | Check your ASSIGN.SYS | or font folder. ][ OK ]");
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
	strcpy(s->title, amiga ? "AmigaShell" : "msh");
	term_puts(s, "\033p[shell restarted]\033q\r\n");
	start_child(s);
	/* redraw the whole window: tab bar, title, text and slider */
	if (s->win && is_visible(s)) {
		s->win->last_slpos = s->win->last_slsize = -1;
		update_titles(s->win);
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
	s->filled = s->rows;
	s->view = 0;
	s->sel_on = 0;
	if (s->win) {
		s->win->last_slpos = s->win->last_slsize = -1;
		s->all_dirty = 1;
		refresh(s);
	}
}

static void quit(void)
{
	int i;
	for (i = 0; i < MAXSESS; i++) if (sess[i].used) stop_child(&sess[i]);
	for (i = 0; i < MAXWIN; i++)
		if (wins[i].used) { wind_close(wins[i].wh); wind_delete(wins[i].wh); }
	amiga_palette(0);                       /* the desktop's colours back */
	menu_bar(menu, 0);
	if (fonts_loaded) vst_unload_fonts(vdih, 0);
	v_clsvwk(vdih);
	appl_exit();
	exit(0);
}

static void confirm_quit(void)
{
	int i, n = 0;
	for (i = 0; i < MAXSESS; i++) if (sess[i].used && !sess[i].child_gone) n++;
	if (n > 1 && form_alert(2, "[2][ Quit MSTerm and end | all running shells? ][Quit|Cancel]") != 1)
		return;
	quit();
}

static void about(void)
{
	form_alert(1, use_pty ?
	           "[1][ MSTerm - GEM console for MiNT | | Windows, tabs, VT52, scroll-back, | "
	           "copy & paste, system/6x8 fonts. ][ OK ]" :
	           "[1][ MSTerm - GEM console for MiNT | | Running in plain-pipe mode | "
	           "(no pseudo-terminals). ][ OK ]");
}

static void next_tab(win *w, int dir)
{
	if (!w || w->ntabs < 2) return;
	switch_tab(w, (w->cur + dir + w->ntabs) % w->ntabs);
}

static void do_menu(short title, short item)
{
	win *w = top_win();
	session *s = cur_sess(w);
	switch (item) {
	case I_ABOUT:    about(); break;
	case I_NEWWIN:   new_window(); break;
	case I_NEWTAB:   if (w) add_tab(w); else new_window(); break;
	case I_CLOSETAB: if (w) close_tab(w, w->cur); break;
	case I_ENV:      env_dialog(); break;
	case I_RESTART:  restart_session(s); break;
	case I_CLEAR:    clear_scrollback(s); break;
	case I_QUIT:     confirm_quit(); break;
	case I_COPY:     copy_selection(s); break;
	case I_PASTE:    paste_clipboard(s); break;
	case I_SELALL:   select_all(s); break;
	case I_FSYS:     set_font(FONT_SYS); break;
	case I_FSYS8:    set_font(FONT_SYS8); break;
	case I_F6X8:     set_font(FONT_6X8); break;
	case I_FFILE:    font_file_dialog(); break;
	case I_FGDOS:    font_dialog(); break;
	case I_INVERSE:  set_inverse(!inverse); break;
	case I_AMIGACOL: { win *t = top_win(); set_amiga_cols(t ? !t->amiga : !amiga_cols); break; }
	case I_AMIGAEDIT: colour_dialog(); break;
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
		case 0x11: if (w) close_tab(w, w->cur); return;          /* Alt-W */
		case 0x25: clear_scrollback(s); return;                  /* Alt-K */
		case 0x12: env_dialog(); return;                         /* Alt-E */
		case 0x13: restart_session(s); return;                   /* Alt-R */
		case 0x2e: copy_selection(s); return;                    /* Alt-C */
		case 0x2f: paste_clipboard(s); return;                   /* Alt-V */
		case 0x1e: select_all(s); return;                        /* Alt-A */
		case 0x17: set_inverse(!inverse); return;                /* Alt-I */
		case 0x19: if (w) set_amiga_cols(!w->amiga); return;     /* Alt-P */
		case 0x78: set_font(FONT_SYS); return;                   /* Alt-1 */
		case 0x79: set_font(FONT_SYS8); return;                  /* Alt-2 */
		case 0x7a: set_font(FONT_6X8); return;                   /* Alt-3 */
		case 0x7b: if (ff_loaded) set_font(FONT_FILE); else font_file_dialog(); return; /* Alt-4 */
		case 0x22: font_dialog(); return;                        /* Alt-G */
		}
	}
	if (!s) return;
	if (ctrl && scan == 0x0f) { next_tab(w, shift ? -1 : 1); return; }   /* ^Tab */

	if (s->child_gone) { close_tab(w, w->cur); return; }

	/* Shift + cursor up/down/Clr: page through the scroll-back */
	if (shift && scan == 0x48) { set_view(s, s->view + s->rows - 1); return; }
	if (shift && scan == 0x50) { set_view(s, s->view - (s->rows - 1)); return; }
	if (shift && scan == 0x47) { set_view(s, s->filled); return; }

	if (s->view) set_view(s, 0);
	if (s->sel_on) clear_selection(s);

	if (!s->tty_mode && !s->raw_keys) {
		if (ascii) cooked_key(s, ascii);
		refresh(s);
		return;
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

static void do_message(short *msg)
{
	GRECT r;
	win *w;
	if (msg[0] == MN_SELECTED) { do_menu(msg[3], msg[4]); return; }
	if (msg[0] == AP_TERM) quit();
	w = find_win(msg[3]);
	if (!w) return;
	switch (msg[0]) {
	case WM_REDRAW:
		r.g_x = msg[4]; r.g_y = msg[5]; r.g_w = msg[6]; r.g_h = msg[7];
		redraw(w, &r, 0);
		break;
	case WM_TOPPED:
		wind_set(w->wh, WF_TOP, 0, 0, 0, 0);
		update_palette();
		break;
	case WM_UNTOPPED:      /* AES 4.0: another window was topped */
	case WM_ONTOP:         /* AES 4.0: ours came to the top by itself */
		update_palette();
		break;
	case WM_CLOSED:
		if (w->ntabs > 1 &&
		    form_alert(1, "[2][ Close this window and | all the shells in its tabs? ][Close|Cancel]") != 1)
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

static void do_button(short mx, short my, short clicks, short kstate)
{
	win *w = top_win();
	GRECT work;
	if (!w) return;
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

	for (i = 0; i < MAXSESS; i++) {
		session *s = &sess[i];
		if (!s->used) continue;
		if (s->paste_buf) { pump_paste(s); busy = 1; }
		if (drain(s) > 0) busy = 1;
	}
	for (i = 0; i < 16 && (r = Pwait3(1, 0L)) > 0; i++) {   /* WNOHANG */
		int k;
		long pid = (r >> 16) & 0xffff;
		for (k = 0; k < MAXSESS; k++) {
			session *s = &sess[k];
			if (s->used && !s->child_gone && s->child_pid == pid) {
				drain(s);
				s->child_gone = 1;
				term_puts(s, "\r\n\033p[process finished - press a key to close the tab, "
				             "Alt-R to restart]\033q");
			}
		}
	}
	for (i = 0; i < MAXSESS; i++) if (sess[i].used) refresh(&sess[i]);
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
	sprintf(inf_path, "%sMSTERM.INF", app_dir);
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
	pix_w = work_out[3] > 0 ? work_out[3] : 1;
	pix_h = work_out[4] > 0 ? work_out[4] : 1;
	{
		long g = vq_gdos();
		gdos_ok = g != 0 && g != -2;        /* -2: GDOS_NONE */
	}
	return vdih > 0;
}

int main(int argc, char **argv)
{
	int i, want_font = -1;

	ap_id = appl_init();
	if (ap_id < 0) return 1;
	if (!open_vdi()) { appl_exit(); return 1; }
	wind_get(0, WF_WORKXYWH, &desk_x, &desk_y, &desk_w, &desk_h);

	find_app_dir();
	settings_from_env();
	font_mode = -1;
	load_inf();
	if (ff_path[0] && load_font_file(ff_path, 0) < 0) ff_path[0] = 0;
	if (font_mode >= FONT_SYS && font_mode <= FONT_FILE) want_font = font_mode;
	if (want_font == FONT_FILE && !ff_loaded) want_font = -1;
	/* the Amiga personality starts in the Amiga font, if one is set */
	if (amiga && ff_loaded && font_mode < 0) want_font = FONT_FILE;
	if (want_font == FONT_GDOS && !gdos_ok) want_font = -1;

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
			strncpy(prog, argv[++i], sizeof prog - 1);
			prog_from_cmdline = 1;
			prog_args[0] = 0;
			for (i++; i < argc; i++) {
				if (strlen(prog_args) + strlen(argv[i]) + 2 > sizeof prog_args) break;
				if (prog_args[0]) strcat(prog_args, " ");
				strcat(prog_args, argv[i]);
			}
		}
	}
	apply_settings();
	if (Kbshift(-1) & 3) use_pty = 0;     /* Shift held at start: safe mode */

	width = desk_w / 6;
	if (width > MAXWIDTH) width = MAXWIDTH;
	max_rows = desk_h / 8 + 1;
	if (sb_lines < max_rows + 10) sb_lines = max_rows + 10;
	rowbm_words = (width * 16 + 15) / 16 + 1;           /* cells up to 16 pixels */
	rowbm = malloc((long)rowbm_words * 2 * RB_ROWS);
	if (!rowbm) {
		form_alert(1, "[3][ MSTerm: not enough memory ][ Quit ]");
		v_clsvwk(vdih); appl_exit(); return 1;
	}

	/* fonts: system font sizes and the tab bar's small font */
	{
		short d, cw, ch;
		sys_h_big = char_h_aes >= 16 ? 13 : 6;
		vst_font(vdih, 1);
		vst_height(vdih, 6, &d, &d, &cw, &ch);
		tab_cw = cw; tab_ch = ch;
		tab_h = ch + 6;
	}

	build_menu();
	build_dialog();
	build_font_dialog();
	if (!gdos_ok) menu_ienable(menu, I_FGDOS, 0);
	menu_bar(menu, 1);
	menu_register(ap_id, "  MSTerm ");

	if (want_font < 0) want_font = (desk_h < 300) ? FONT_SYS8 : FONT_SYS;
	set_font(want_font);
	if (want_inverse == 1) set_inverse(1);
	amiga_base = n_colours >= 16 ? 12 : 0;
	build_colour_dialog();
	if (n_colours < 4) { menu_ienable(menu, I_AMIGACOL, 0); menu_ienable(menu, I_AMIGAEDIT, 0); }
	else if (want_amiga == 1) amiga_cols = 1;      /* windows opened from now on */

	/* A stopped GEM program would freeze MultiTOS, so MSTerm ignores the
	 * job-control signals (the shell resets them for the programs it runs)
	 * and SIGPIPE (writing to a shell that has just ended). */
	signal(SIGINT, on_signal);
	signal(SIGQUIT, on_signal);
	signal(SIGHUP, on_signal);
	signal(SIGTSTP, SIG_IGN);
	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);

	if (new_window() < 0) quit();

	for (;;) {
		short msg[8], mx, my, mb, ks, key, nc;
		short ev = evnt_multi(MU_MESAG | MU_KEYBD | MU_TIMER | MU_BUTTON,
		                      2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		                      msg, 20L, &mx, &my, &mb, &ks, &key, &nc);
		if (ev & MU_MESAG) do_message(msg);
		if (ev & MU_KEYBD) do_key(key, ks);
		if (ev & MU_BUTTON) do_button(mx, my, nc, ks);
		poll_all();
		/* the Amiga colours follow the active window: the AES 4.0 messages
		 * WM_UNTOPPED / WM_ONTOP do it at once (see do_message); this also
		 * catches older AESes and windows closed by other programs */
		{
			static int tick;
			if (++tick >= 25) { tick = 0; update_palette(); }
		}
		if (pending_newtab) {
			win *w = pending_newtab;
			pending_newtab = 0;
			if (w->used) add_tab(w);
		}
	}
	return 0;
}
