/* Between the MShell of the folder above and this program's windows. No GEM in here.
 * Copyright (c) 2026 Francis C Bullen. SPDX-License-Identifier: MIT (see ../LICENSE) */
#ifndef ENGINE_H
#define ENGINE_H

enum { SHELLS = 6, SETTINGS = 7, SETTING = 64, TABS = 8 };
typedef struct
{
    char set[SHELLS][SETTINGS][SETTING + 1];
    int font[SHELLS];                           /* 0 to 2, or another that is not in the list: -1 */
    int shell, own_commands;
} ENVIRONMENT;
typedef struct
{
    int n, front, wide, high;                   /* wide, high: pixels, of one tab */
    char label[TABS][24];
} TABBAR;
typedef struct
{
    short solid, blur;                          /* 10 to 100 per cent; 0: as the theme says, then blur says nothing */
} GLASS;
enum { ROOM_ALL, ROOM_FIRST, ROOM_NEXT, ROOM_WINDOW };

/* ENGINE.C */
int  engine_start(int count, char **word);       /* 0: it cannot run */
void engine_end(void);
long engine_tick(void);                         /* how long until the next one, in ms */
enum { ENGINE_OUTPUT = 0x4d53 };                /* to ourselves: a shell has written something */
void engine_output(void);
int  engine_message(short *msg);                /* 1: it was for the terminal */
int  engine_key(int key, int shift);
void engine_click(int x, int y, int clicks, int shift);
void engine_draw(int window, int x, int y, int w, int h);
void engine_do(int entry);
void engine_tabs(int window, TABBAR *t);
int  engine_tab_height(void);
const char *engine_word(int tree, int object);   /* a text of the resource file; tree -1: one of the free ones */
void engine_env(ENVIRONMENT *e);
void engine_env_done(const ENVIRONMENT *e, int save);
int  engine_colours(int gun[9]);                /* the tab in front; 0: it has no colours */
const char *engine_colours_of(void);
void engine_colour(int which, int value);
void engine_preset(int n, int gun[9]);
void engine_colours_done(int ok);
int  engine_colours_alive(void);
int  engine_paper(int window, int *x, int *y, int *w, int *h, short *rgb, GLASS *g);     /* the text of the tab in front: where it is, its background, and how solid that is. 0: there is none */
const char *engine_glass_open(GLASS *g);        /* the tab in front, for the dialog: its name; NULL: there is none */
int  engine_glass_alive(void);
void engine_glass_set(const GLASS *g, int all); /* all: every tab */
int  engine_glass_shell(void);                  /* the number of its shell */
int  engine_fonts(int *at, int *size);           /* how many; 0: there are none, and that has been told */
const char *engine_font_name(int n);
int  engine_font_size(int n, int size, int step);
void engine_font_kind(int n, int size, char *said, char *points);
void engine_font_use(int n, int size);

/* MAIN.C */
int  ui_create(void);                           /* a number for a window that is not open yet, or -1 */
int  ui_open(int number, int x, int y, int w, int h);          /* now it has the AES's */
void ui_close(int window);
void ui_front(int window);
void ui_place(int window, int x, int y, int w, int h);
void ui_title(int window, const char *s);
int  ui_top(void);                              /* the window in front, or the terminal behind one of the dialogs */
void ui_room(int window, int what, short *x, short *y, short *w, short *h);
void ui_borders(int inside, int x, int y, int w, int h, short *ox, short *oy, short *ow, short *oh);
void ui_menu(int entry, int on, int tick);       /* -1: as it was */
int  ui_popup(int x, int y, char *lines, int first);
void ui_env(void);
void ui_colours(void);
void ui_fonts(void);
void ui_glass_first(int shell, GLASS *g);        /* what a new tab begins with */
void ui_about(void);
void ui_end(void);
#endif
