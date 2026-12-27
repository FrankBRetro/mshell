/* MShell for SpriNTtoMac: its windows. Copyright (c) 2026 Francis C Bullen. SPDX-License-Identifier: MIT (see ../LICENSE) */
#include "FORMS.H"
#include <easy.h>
#include <formlow.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <theme.h>
#include <toolbar.h>
#include "../src/term/mshell_r.h"
#include "ENGINE.H"
#include "MENU.H"

enum { WINDOWS = 8, NOT_OPEN = 1000 };
extern char *_argv[];                           /* from the start-up code */
extern int _form_shift, _popup_ends;

typedef struct
{
    TABBAR bar;                                 /* as it was drawn */
    GRECT outside;                              /* the window, when it is not an icon */
} VIEW;

static FORM *waiting[WINDOWS];                  /* made, but not open yet */
static int last_window;                         /* the terminal that was in front before a dialog */
static GRECT given;                             /* the part that a Draw routine has to draw */
static int drawing, placing;
static int (*first_before)(short *msg);

/* ---- the terminals' windows ---- */

static FORM *terminal(int window)
{
    FORM *f = window >= NOT_OPEN && window < NOT_OPEN + WINDOWS ? waiting[window - NOT_OPEN] : window > 0 ? _form_window(window) : NULL;
    return f && f->data ? f : NULL;
}

static int room_for_one(void)                   /* has the AES another window? */
{
    GRECT r = { 0, 0, 100, 100 };
    int h = wind_create(NAME, &r);
    if (h > 0)
    {
        wind_delete(h);
    }
    return h > 0;
}

int ui_create(void)
{
    int i;
    for (i = 0; i < WINDOWS; i++)
    {
        if (!waiting[i])
        {
            FORM *f = room_for_one() ? form_new(&frm_shell) : NULL;
            if (!f || !(f->data = calloc(1, sizeof(VIEW))))
            {
                return -1;
            }
            waiting[i] = f;
            return NOT_OPEN + i;
        }
    }
    return -1;
}

int ui_open(int number, int x, int y, int w, int h)
{
    FORM *f = terminal(number);
    form_place(f, x, y, w, h);
    waiting[number - NOT_OPEN] = NULL;
    form_show(f);
    form_where(f, &((VIEW *)f->data)->outside);
    return last_window = f->win;
}

void ui_close(int window)
{
    FORM *f = terminal(window);
    if (f)
    {
        free(f->data);
        f->data = NULL;
        form_close(f);
    }
}

void ui_front(int window)
{
    FORM *f = terminal(window);
    if (f)
    {
        form_front(f);
    }
}

void ui_place(int window, int x, int y, int w, int h)
{
    FORM *f = terminal(window);
    if (f && !f->iconified)
    {
        placing++;                              /* the text is drawn when it knows its new size */
        form_place(f, x, y, w, h);
        placing--;
        form_where(f, &((VIEW *)f->data)->outside);
    }
}

void ui_title(int window, const char *s)
{
    FORM *f = terminal(window);
    char b[84], *e;
    if (!f)
    {
        return;
    }
    sprintf(b, "%.80s", s + (*s == ' '));
    e = b + strlen(b);
    while (e > b && e[-1] == ' ')
    {
        *--e = 0;
    }
    if (!f->title || strcmp(f->title, b))
    {
        form_title(f, b);
    }
}

/* while one of this program's dialogs is in front, commands are for the terminal behind it */
int ui_top(void)
{
    short w, d;
    wind_get(0, WF_TOP, &w, &d, &d, &d);
    if (terminal(w))
    {
        return last_window = w;
    }
    return w > 0 && _form_window(w) && terminal(last_window) ? last_window : w;
}

static void inside(FORM *f, GRECT *r)
{
    ctl_rect(form_control(f, "view"), r);
    r->x++;
    r->y++;
    r->w -= 2;
    r->h -= 2;
}

static int overlap(const GRECT *a, GRECT *b)
{
    int x = a->x > b->x ? a->x : b->x, y = a->y > b->y ? a->y : b->y;
    int x2 = a->x + a->w < b->x + b->w ? a->x + a->w : b->x + b->w, y2 = a->y + a->h < b->y + b->h ? a->y + a->h : b->y + b->h;
    b->x = x;
    b->y = y;
    b->w = x2 - x;
    b->h = y2 - y;
    return x2 > x && y2 > y;
}

/* the inside of a terminal: its tabs, which are drawn here, and its text, which the old program draws */
void ui_room(int window, int what, short *x, short *y, short *w, short *h)
{
    FORM *f = terminal(window);
    GRECT r, in;
    TABBAR bar;
    memset(&r, 0, sizeof r);
    if (f && what == ROOM_WINDOW)
    {
        r = ((VIEW *)f->data)->outside;
    }
    else if (f)
    {
        inside(f, &in);
        if (what == ROOM_ALL)
        {
            r = in;
        }
        else if (!f->iconified && window < NOT_OPEN && !(what == ROOM_NEXT && drawing))
        {
            engine_tabs(window, &bar);
            in.y += bar.high;
            in.h -= bar.high;
            if (drawing)
            {
                r = given;
                if (!overlap(&in, &r))
                {
                    r.w = r.h = 0;
                }
            }
            else
            {
                what = what == ROOM_FIRST ? WF_FIRSTXYWH : WF_NEXTXYWH;
                do
                {
                    wind_rect(window, what, &r);
                    what = WF_NEXTXYWH;
                    if (r.w <= 0 || r.h <= 0)
                    {
                        r.w = r.h = 0;
                        break;
                    }
                }
                while (!overlap(&in, &r));
            }
        }
    }
    *x = r.x;
    *y = r.y;
    *w = r.w;
    *h = r.h;
}

/* from a window to its inside, or the other way round: the tool bar belongs to the border */
void ui_borders(int to_inside, int x, int y, int w, int h, short *ox, short *oy, short *ow, short *oh)
{
    const int kind = NAME | CLOSER | FULLER | MOVER | SIZER | UPARROW | DNARROW | VSLIDE;
    int bar = shell_view.y * app_ch / 16;
    GRECT in, out;
    in.x = x;
    in.y = y;
    in.w = w;
    in.h = h;
    if (!to_inside)
    {
        in.x--;
        in.w += 2;
        in.y -= bar + 1;
        in.h += bar + 2;
    }
    wind_calc(to_inside ? WC_WORK : WC_BORDER, kind, &in, &out);
    if (to_inside)
    {
        out.x++;
        out.w -= 2;
        out.y += bar + 1;
        out.h -= bar + 2;
    }
    *ox = out.x;
    *oy = out.y;
    *ow = out.w;
    *oh = out.h;
}

/* ---- the tabs ---- in the look of the theme */

static void fill(int x, int y, int w, int h, int pen)
{
    GRECT r;
    r.x = x;
    r.y = y;
    r.w = w;
    r.h = h;
    vswr_mode(app_vdi, 1);
    vsf_interior(app_vdi, 1);
    vsf_color(app_vdi, pen);
    vr_recfl(app_vdi, &r);
}

static void draw_tabs(FORM *f, const TABBAR *t, const GRECT *clip)
{
    GRECT in, r;
    int i, x, w = t->wide - 2, h = t->high - 1;
    inside(f, &in);
    r = in;
    r.h = t->high;
    if (!t->n || !overlap(clip, &r))
    {
        return;
    }
    vs_clip(app_vdi, 1, &r);
    fill(in.x, in.y, in.w, t->high, app_face);
    fill(in.x, in.y + h, in.w, 1, BLACK);
    for (i = 0; i < t->n; i++)
    {
        int on = i == t->front, top = in.y + (on ? 0 : 2);
        x = in.x + i * t->wide;
        if (!PART(PT_TAB, x, in.y, w + 1, h + 1, (on ? PS_ON : 0) | (i ? 0 : PS_FIRST)))
        {
            fill(x, top, w, h - (top - in.y), BLACK);
            fill(x + 1, top + 1, w - 2, h - (top - in.y) - (on ? 0 : 1), on ? WHITE : app_face);
        }
        vst_color(app_vdi, app_ink);
        vswr_mode(app_vdi, 2);
        app_text(x + app_cw / 2, in.y + (h - app_ch) / 2 + !on, t->label[i], w - app_cw / 2);
    }
    vst_color(app_vdi, BLACK);
    vswr_mode(app_vdi, 1);
}

/* what has changed in the tabs is shown. The old program tells nobody when one is new, has a new name or has something to read */
static void look_at_tabs(void)
{
    FORM *f;
    for (f = form_next(NULL); f; f = form_next(f))
    {
        VIEW *v = f->win > 0 && terminal(f->win) ? f->data : NULL;
        TABBAR now;
        GRECT r;
        if (!v || f->iconified)
        {
            continue;
        }
        engine_tabs(f->win, &now);
        if (!memcmp(&now, &v->bar, sizeof now))
        {
            continue;
        }
        v->bar = now;
        wind_update(BEG_UPDATE);
        graf_mouse(M_OFF, NULL);
        for (wind_rect(f->win, WF_FIRSTXYWH, &r); r.w > 0 && r.h > 0; wind_rect(f->win, WF_NEXTXYWH, &r))
        {
            draw_tabs(f, &now, &r);
        }
        vs_clip(app_vdi, 0, &r);
        graf_mouse(M_ON, NULL);
        wind_update(END_UPDATE);
    }
}

void on_view_draw(FORM *f, CONTROL *c)
{
    TABBAR bar;
    int x, y, w, h, ox, oy;
    (void)c;
    if (!f->data || f->win <= 0)
    {
        return;
    }
    draw_area(&x, &y, &w, &h);
    draw_origin(&ox, &oy);
    given.x = x + ox;
    given.y = y + oy;
    given.w = w;
    given.h = h;
    engine_tabs(f->win, &bar);
    draw_tabs(f, &bar, &given);
    vs_clip(app_vdi, 1, &given);
    if (!placing)
    {
        drawing = 1;
        engine_draw(f->win, given.x, given.y, given.w, given.h);
        drawing = 0;
    }
}

void on_view_click(FORM *f, CONTROL *c)
{
    (void)c;
    if (f->data)
    {
        engine_click(_click_x, _click_y, f->clicks, _form_shift);
        look_at_tabs();
    }
}

/* ---- events ---- */

static int message(short *m)
{
    if (first_before && first_before(m))
    {
        return 1;
    }
    if (form_waiting() && m[0] != WM_ARROWED && m[0] != WM_VSLID)
    {
        return 0;                               /* a question has to be answered first */
    }
    if (m[0] >= WM_REDRAW && m[0] < AC_OPEN)
    {
        FORM *f = terminal(m[3]);
        if (!f || (f->iconified && m[0] != WM_CLOSED && m[0] != WM_UNTOPPED && m[0] != WM_ONTOP))
        {
            return 0;
        }
    }
    if (!engine_message(m))
    {
        return 0;
    }
    look_at_tabs();
    return 1;
}

static int key(int code, int shift)
{
    FORM *f = form_top();
    if (!f || !f->data || f->iconified || !engine_key(code, shift))
    {
        return 0;
    }
    look_at_tabs();
    return 1;
}

static void tick(FORM *f, CONTROL *c)
{
    static long now = 20;
    long next = engine_tick();
    (void)f;
    (void)c;
    look_at_tabs();
    if (next != now)
    {
        now = next;
        app_every(now, tick);
    }
}

/* ---- the menu ---- */

static void command(int entry)
{
    engine_do(entry);
    look_at_tabs();
}

#define X(name, entry) void m_##name(FORM *f, CONTROL *c) { (void)f; (void)c; command(entry); }
COMMANDS(X)
#undef X

static MENUITEM *item_of(int entry)
{
    switch (entry)
    {
#define X(name, number) case number: return &menu_m_##name;
        COMMANDS(X)
#undef X
    }
    return NULL;
}

void ui_menu(int entry, int on, int tick)
{
    MENUITEM *m = item_of(entry);
    if (m && on >= 0)
    {
        menu_enable(m, on);
    }
    if (m && tick >= 0)
    {
        menu_check(m, tick);
    }
}

/* the texts of the resource file, in the user's language. "  Copy    @C " is "Copy\t@C" here */
static void menu_texts(void)
{
    static const short entries[] = {
#define X(name, number) number,
        COMMANDS(X)
#undef X
        0
    };
    static const short titles[] = { T_FILE, T_EDIT, T_VIEW };
    MENUITEM *m;
    int i, k;
    for (i = 0; entries[i]; i++)
    {
        const char *s = engine_word(0, entries[i]), *gap;
        char b[90];
        while (*s == ' ')
        {
            s++;
        }
        gap = strstr(s, "  ");
        k = gap ? gap - s : strlen(s);
        sprintf(b, "%.*s", k > 60 ? 60 : k, s);
        while (gap && *gap == ' ')
        {
            gap++;
        }
        if (gap && *gap)
        {
            sprintf(b + strlen(b), "\t%.*s", (int)strcspn(gap, " "), gap);
        }
        if (*b)
        {
            menu_label(item_of(entries[i]), b);
        }
    }
    for (m = app_menu, i = 0; m->kind != MK_END && i < 3; m++)
    {
        if (m->kind == MK_TITLE)
        {
            const char *s = engine_word(0, titles[i++]);
            char b[24];
            s += *s == ' ';
            sprintf(b, "%.20s", s);
            b[strcspn(b, " ")] = 0;
            menu_label(m, b);
        }
    }
}

static void button(CONTROL *c, const short *what, int most)
{
    int n = (int)ctl_value(c);
    if (n >= 0 && n < most && what[n])
    {
        command(what[n]);
    }
}

void on_bar(FORM *f, CONTROL *c)
{
    static const short what[] = { I_NEWWIN, I_NEWTAB, I_NEWPICK, I_CLOSETAB };
    (void)f;
    button(c, what, 4);
}

void on_more(FORM *f, CONTROL *c)
{
    static const short what[] = { I_COPY, I_PASTE, 0, I_FGDOS, I_MEAGREEDIT, I_ENV };
    (void)f;
    button(c, what, 6);
}

int ui_popup(int x, int y, char *lines, int first)
{
    GRECT at;
    int n;
    (void)first;
    at.x = x;
    at.y = y;
    at.w = at.h = 1;
    _popup_ends = 1;                            /* a long menu, not a list */
    n = _popup(&at, lines, -1);
    _popup_ends = 0;
    return n < 0 ? 0 : n + 1;
}

/* ---- environment ---- */

static ENVIRONMENT env;

static void env_show(int shell)
{
    static CONTROL *const field[] = { &setup_e0, &setup_e1, &setup_e2, &setup_e3, &setup_e4, &setup_e5, &setup_e6 };
    static CONTROL *const button[] = { &setup_s0, &setup_s1, &setup_s2, &setup_s3, &setup_s4, &setup_s5 };
    int i;
    for (i = 0; i < SETTINGS; i++)
    {
        ctl_set_text(field[i], env.set[shell][i]);
    }
    for (i = 0; i < SHELLS; i++)
    {
        if (i == shell)
        {
            ctl_set(button[i], 1);
        }
    }
    ctl_set(&setup_font, env.font[shell]);
    ctl_set(&setup_unix, env.own_commands);
}

static void env_take(void)
{
    static CONTROL *const field[] = { &setup_e0, &setup_e1, &setup_e2, &setup_e3, &setup_e4, &setup_e5, &setup_e6 };
    int i;
    for (i = 0; i < SETTINGS; i++)
    {
        sprintf(env.set[env.shell][i], "%.*s", SETTING, ctl_text(field[i]));
    }
    env.font[env.shell] = (int)ctl_value(&setup_font);
    env.own_commands = (int)ctl_value(&setup_unix);
}

void ui_env(void)
{
    if (frm_setup.win <= 0)
    {
        engine_env(&env);
        env_show(env.shell);
    }
    form_show(&frm_setup);
}

/* the settings of another shell */
void on_env_shell(FORM *f, CONTROL *c)
{
    (void)f;
    if ((int)c->tag != env.shell)
    {
        env_take();
        env.shell = (int)c->tag;
        env_show(env.shell);
    }
}

void on_env_ok(FORM *f, CONTROL *c)
{
    int save = c->tag == 2;
    env_take();
    form_close(f);
    engine_env_done(&env, save);
    look_at_tabs();
}

/* ---- colours ---- */

static int col_open;

static void col_numbers(const int gun[9])
{
    static CONTROL *const slider[] = { &colours_s00, &colours_s01, &colours_s02, &colours_s10, &colours_s11, &colours_s12, &colours_s20, &colours_s21, &colours_s22 };
    static CONTROL *const number[] = { &colours_v00, &colours_v01, &colours_v02, &colours_v10, &colours_v11, &colours_v12, &colours_v20, &colours_v21, &colours_v22 };
    char b[8];
    int i;
    for (i = 0; i < 9; i++)
    {
        if (gun)
        {
            ctl_set(slider[i], gun[i]);
        }
        sprintf(b, "%d", (int)ctl_value(slider[i]));
        if (strcmp(ctl_text(number[i]), b))
        {
            ctl_set_text(number[i], b);
        }
    }
}

void ui_colours(void)
{
    int gun[9];
    if (frm_colours.win <= 0)
    {
        if (!engine_colours(gun))
        {
            return;
        }
        ctl_set_text(&colours_shell, engine_colours_of());
        col_numbers(gun);
        col_open = 1;
    }
    form_show(&frm_colours);
}

static void col_end(int ok)
{
    if (col_open)
    {
        col_open = 0;
        engine_colours_done(ok);
    }
}

void on_col_slide(FORM *f, CONTROL *c)
{
    (void)f;
    if (!engine_colours_alive())
    {
        form_close(&frm_colours);
        col_end(0);
        return;
    }
    engine_colour((int)c->tag, (int)ctl_value(c));
    col_numbers(NULL);
}

void on_col_set(FORM *f, CONTROL *c)
{
    int gun[9];
    (void)f;
    if (engine_colours_alive())
    {
        engine_preset((int)c->tag, gun);
        col_numbers(gun);
    }
}

void on_col_ok(FORM *f, CONTROL *c)
{
    (void)c;
    form_close(f);
    col_end(1);
}

void on_col_done(FORM *f, CONTROL *c)            /* Cancel, or its box */
{
    (void)f;
    (void)c;
    col_end(0);
}

/* ---- GDOS fonts ---- */

static int font_size;

static void font_kind(void)
{
    char said[60], points[20];
    engine_font_kind((int)ctl_value(&fonts_name), font_size, said, points);
    ctl_set_text(&fonts_kind, said);
    ctl_set_text(&fonts_size, points);
}

void ui_fonts(void)
{
    int n, i, at;
    char *b;
    if (frm_fonts.win <= 0)
    {
        n = engine_fonts(&at, &font_size);
        if (!n || !(b = malloc(n * 36L + 1)))
        {
            return;
        }
        *b = 0;
        for (i = 0; i < n; i++)
        {
            sprintf(b + strlen(b), "%s%.32s", i ? "\n" : "", engine_font_name(i));
        }
        ctl_set_text(&fonts_name, b);
        free(b);
        ctl_set(&fonts_name, at);
        font_kind();
    }
    form_show(&frm_fonts);
}

void on_font_name(FORM *f, CONTROL *c)
{
    (void)f;
    font_size = engine_font_size((int)ctl_value(c), font_size, 0);
    font_kind();
}

void on_font_size(FORM *f, CONTROL *c)
{
    (void)f;
    font_size = engine_font_size((int)ctl_value(&fonts_name), font_size, (int)c->tag);
    font_kind();
}

void on_font_ok(FORM *f, CONTROL *c)
{
    int n = (int)ctl_value(&fonts_name);
    (void)c;
    form_close(f);
    engine_font_use(n, font_size);
    look_at_tabs();
}

/* ---- */

void ui_about(void)
{
    form_show(&frm_about);
}

/* the dialogs' texts, in the user's language */
static void dialog_texts(void)
{
    static const struct { CONTROL *c; short tree, object; } word[] = {
        { &setup_lshell, 1, DL_PLABEL }, { &setup_s0, 1, DL_PMINT }, { &setup_s1, 1, DL_PMEAGRE }, { &setup_s2, 1, DL_PVMS }, { &setup_s3, 1, DL_PCPM },
        { &setup_s4, 1, DL_PDOS }, { &setup_s5, 1, DL_POWN }, { &setup_l4, 1, DL_L4 }, { &setup_l5, 1, DL_L5 }, { &setup_l6, 1, DL_L6 }, { &setup_lfont, 1, DL_FLABEL },
        { &setup_unix, 1, DL_ASHUNIX }, { &setup_note, 1, DL_NOTE }, { &setup_ok, 1, DL_OK }, { &setup_save, 1, DL_SAVE }, { &setup_cancel, 1, DL_CANCEL },
        { &colours_lshell, 2, CD_LSHELL }, { &colours_h0, 2, CD_H0 }, { &colours_h1, 2, CD_H1 }, { &colours_h2, 2, CD_H2 }, { &colours_l0, 2, CD_L0 },
        { &colours_l1, 2, CD_L1 }, { &colours_l2, 2, CD_L2 }, { &colours_p0, 2, CD_STD }, { &colours_p4, 2, CD_AMBER }, { &colours_p5, 2, CD_PAPER },
        { &colours_p7, 2, CD_MIDNIGHT }, { &colours_p8, 2, CD_PHOSPHOR }, { &colours_p9, 2, CD_OCEAN }, { &colours_ok, 2, CD_OK },
        { &colours_cancel, 2, CD_CANCEL }, { &fonts_lfont, 3, FD_FLABEL }, { &fonts_lsize, 3, FD_SLABEL }, { &fonts_note, 3, FD_NOTE },
        { &fonts_ok, 3, FD_OK }, { &fonts_cancel, 3, FD_CANCEL }
    };
    static const struct { FORM *f; short tree, object; } head[] = { { &frm_setup, 1, DL_TITLE }, { &frm_colours, 2, CD_TITLE }, { &frm_fonts, 3, FD_TITLE } };
    unsigned i;
    for (i = 0; i < sizeof word / sizeof *word; i++)
    {
        const char *s = engine_word(word[i].tree, word[i].object);
        if (*s)
        {
            ctl_set_text(word[i].c, s);
        }
    }
    for (i = 0; i < sizeof head / sizeof *head; i++)
    {
        const char *s = engine_word(head[i].tree, head[i].object);
        if (*s)
        {
            form_title(head[i].f, s);
        }
    }
}

static void at_end(void)
{
    engine_end();
}

void ui_end(void)
{
    app_quit();
}

void app_start(void)
{
    int n = 0;
    n = 1;                                      /* the first is not always there */
    while (_argv[n])
    {
        n++;
    }
    first_before = hook_first;
    hook_first = message;
    hook_keys = key;
    hook_end = at_end;
    if (!engine_start(n, _argv))
    {
        app_quit();
        return;
    }
    menu_texts();
    dialog_texts();
    app_every(20, tick);
}
