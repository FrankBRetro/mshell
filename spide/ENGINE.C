/* The MShell of the folder above: its terminal, tabs, shells, clipboard, sessions and script commands are taken in as they are. What it asks of windows,
 * menus and dialogs goes to MAIN.C. Copyright (c) 2026 Francis C Bullen. SPDX-License-Identifier: MIT (see ../LICENSE) */
#include <port.h>
#include <portform.h>
#include <gemx.h>
#include <sprthrd.h>
#include <work.h>
#include "ENGINE.H"
extern short _mouse_b;                          /* formlow.h: the mouse buttons as the last event had them */
#define OWN_GLASS                               /* see-through: pane_of() below, for each tab */
#define LIBCMINI                                /* its small library's names for signals and the like */

typedef struct { OBJECT *mn_tree; short mn_menu, mn_item, mn_scroll, mn_keystate; } MENU;
static short sh_get(int win, int what, short *a, short *b, short *c, short *d);
static short sh_set(int win, int what, int a, int b, int c, int d);
static short sh_open(int win, int x, int y, int w, int h);
static short sh_popup(void *menu, int x, int y, void *out);
static short sh_find(const char *name);
static short sh_info(int what, short *a, short *b, short *c, short *d);
static int sh_setenv(const char *name, const char *value, int over);
static int sh_unsetenv(const char *name);
static char *sh_getenv(const char *name);
static short sh_form_do(OBJECT *tree, int first);
static void sh_exit(void);
static int sh_load(const char *path);
static short sh_dclick(void);
static int sh_folder(const char *path);
static short sh_dragbox(int w, int h, int x, int y, int bx, int by, int bw, int bh, short *ex, short *ey);
static int sh_part(int type, int n, void *where);

#undef wind_get
#define wind_get(win, what, a, b, c, d) sh_get(win, what, a, b, c, d)
#undef wind_set
#define wind_set(win, what, a, b, c, d) sh_set(win, what, a, b, c, d)
#undef wind_set_str
#define wind_set_str(win, what, s) ui_title(win, s)
#undef wind_calc
#define wind_calc(what, kind, x, y, w, h, ox, oy, ow, oh) ui_borders((what) == WC_WORK, x, y, w, h, ox, oy, ow, oh)
#undef wind_create
#define wind_create(kind, x, y, w, h) ui_create()
#undef wind_open
#define wind_open(win, x, y, w, h) sh_open(win, x, y, w, h)
#undef wind_close
#define wind_close(win) ui_close(win)
#undef wind_delete
#define wind_delete(win) ((void)0)
#undef menu_icheck
#define menu_icheck(tree, item, on) ui_menu(item, -1, on)
#undef menu_ienable
#define menu_ienable(tree, item, on) ui_menu(item, on, -1)
#undef menu_tnormal
#define menu_tnormal(tree, title, on) ((void)0)
#undef menu_bar
#define menu_bar(tree, on) ((void)0)
#undef menu_register
#define menu_register(id, name) ((void)0)
#undef menu_popup
#define menu_popup(menu, x, y, out) sh_popup(menu, x, y, out)
#undef appl_find
#define appl_find(name) sh_find(name)
#undef appl_getinfo
#define appl_getinfo(what, a, b, c, d) sh_info(what, a, b, c, d)
#undef form_center
#define form_center(tree, x, y, w, h) (*(x) = *(y) = *(w) = *(h) = 0)
#undef form_dial
#define form_dial(a, b, c, d, e, f, g, h, i) ((void)0)
#undef form_do
#define form_do(tree, first) sh_form_do(tree, first)
#undef objc_draw
#define objc_draw(tree, from, depth, x, y, w, h) ((void)0)
#undef appl_exit
#define appl_exit() ((void)0)
#ifndef Pwait3
#define Pwait3(how, usage) gemdos_call(284, "wl", how, (long)(usage))
#endif
#define evnt_dclick(rate, set) sh_dclick()
#define SCROLL_NO 0
#define R_TREE 0
#define R_FRSTR 15
#define rsrc_load(path) sh_load(path)
#define rsrc_gaddr(type, n, where) sh_part(type, n, where)
#undef rsrc_free
#define rsrc_free() ((void)0)
#define graf_slidebox(tree, parent, object, upright) 0       /* in a dialog that is not used */
#undef graf_dragbox
#define graf_dragbox(w, h, x, y, bx, by, bw, bh, ex, ey) sh_dragbox(w, h, x, y, bx, by, bw, bh, ex, ey)
#define chdir(path) sh_folder(path)
#undef v_clsvwk
#define v_clsvwk(h) ((void)0)
#undef vst_unload_fonts
#define vst_unload_fonts(h, a) ((void)0)
#define setenv sh_setenv
#define unsetenv sh_unsetenv
#define getenv sh_getenv
#define environ sh_environ
#define exit(code) sh_exit()
#define main old_main
/* asked after every row that is drawn: the VDI is much quicker with this than MultiTOS's AES */
static int sh_mkstate(short *x, short *y, short *b, short *k);
#define graf_mkstate(x, y, b, k) sh_mkstate(x, y, b, k)
/* output waits for the user: a redraw ends when a key, a message (from a script, too) or a click is there */
#define DRAW_STOPS() (pend_n > 0 || _app_waiting(MU_MESAG | MU_KEYBD))
int _app_waiting(int events);
#include "../src/term/mshell.c"
#undef main
#undef exit
#undef getenv
#undef v_clsvwk
#undef vst_unload_fonts
#undef appl_find
#undef appl_getinfo

static int sh_folder(const char *path)
{
    if (path[0] && path[1] == ':')
    {
        Dsetdrv(toupper(path[0]) - 'A');
        path += 2;
    }
    return *path ? (int)Dsetpath(path) : 0;
}

static short sh_dclick(void)                    /* how fast a double click has to be */
{
    short in[2] = { 0, 0 };
    return (short)aes_call(26, in, 2, NULL, 0, NULL, 1);
}

static short sh_dragbox(int w, int h, int x, int y, int bx, int by, int bw, int bh, short *ex, short *ey)
{
    GRECT r;
    r.g_x = bx;
    r.g_y = by;
    r.g_w = bw;
    r.g_h = bh;
    return (graf_dragbox)(w, h, x, y, &r, ex, ey);
}

static int ended;                               /* the old program has closed everything */

/* ---- windows ---- */

static short sh_get(int win, int what, short *a, short *b, short *c, short *d)
{
    if (!win && what == WF_TOP)
    {
        *a = (short)ui_top();
    }
    else if (!win)
    {
        (wind_get)(win, what, a, b, c, d);
    }
    else
    {
        ui_room(win, what == WF_WORKXYWH ? ROOM_ALL : what == WF_FIRSTXYWH ? ROOM_FIRST : what == WF_NEXTXYWH ? ROOM_NEXT : ROOM_WINDOW, a, b, c, d);
    }
    return 1;
}

static short sh_set(int win, int what, int a, int b, int c, int d)
{
    if (what == WF_TOP)
    {
        ui_front(win);
    }
    else if (what == WF_CURRXYWH)
    {
        ui_place(win, a, b, c, d);
    }
    else if (win < 1000)
    {
        (wind_set)(win, what, a, b, c, d);
    }
    return 1;
}

static short sh_open(int win, int x, int y, int w, int h)
{
    int i;
    for (i = 0; i < MAXWIN; i++)
    {
        if (wins[i].used && wins[i].wh == win)
        {
            wins[i].wh = (short)ui_open(win, x, y, w, h);
        }
    }
    return 1;
}

void engine_tabs(int window, TABBAR *t)
{
    win *w = find_win(window);
    GRECT r;
    int i;
    memset(t, 0, sizeof *t);
    if (!w || w->ntabs < 2)
    {
        return;
    }
    get_work(w, &r);
    t->n = w->ntabs;
    t->front = w->cur;
    t->high = tab_h;
    t->wide = r.g_w / w->ntabs > TAB_MAXC * tab_cw ? TAB_MAXC * tab_cw : r.g_w / w->ntabs;
    for (i = 0; i < w->ntabs; i++)
    {
        session *s = w->tab[i];
        sprintf(t->label[i], "%s%d %s", s->activity ? "*" : "", i + 1, s->kind[0] ? s->kind : APPNAME);
    }
}

int engine_tab_height(void)
{
    return tab_h;
}

void engine_draw(int window, int x, int y, int w, int h)
{
    win *v = find_win(window);
    GRECT r;
    r.g_x = x;
    r.g_y = y;
    r.g_w = w;
    r.g_h = h;
    if (v && v->ntabs && !ended)
    {
        redraw_asked(v, &r);
    }
}

/* ---- popup menus, and what the system has for them ---- */

static short sh_find(const char *name)
{
    return strcmp(name, "?AGI") ? appl_find(name) : 0;
}

static short sh_info(int what, short *a, short *b, short *c, short *d)
{
    if (what == 9)                              /* are there popup menus? */
    {
        *a = *b = *c = *d = 1;
        return 1;
    }
    return appl_getinfo(what, a, b, c, d);
}

static short sh_popup(void *menu, int x, int y, void *out)
{
    MENU *m = menu, *o = out;
    OBJECT *t = m->mn_tree;
    char b[900], *q = b;
    int i;
    for (i = t[0].ob_head; i > 0 && q < b + 800; i = t[i].ob_next)
    {
        q += sprintf(q, "%s%s%.60s", q > b ? "\n" : "", t[i].ob_state & OS_DISABLED ? "\1" : "", t[i].ob_spec.free_string);
    }
    *o = *m;
    o->mn_item = (short)ui_popup(x, y, b, m->mn_item);
    return o->mn_item > 0;
}

/* ---- the environment for the shells ---- */

enum { NAMES = 120 };
static char *names[NAMES + 1];
char **sh_environ = names;

static int name_at(const char *name)
{
    int i, n = strlen(name);
    for (i = 0; names[i]; i++)
    {
        if (!strncmp(names[i], name, n) && names[i][n] == '=')
        {
            break;
        }
    }
    return i;
}

static int sh_unsetenv(const char *name)
{
    int i = name_at(name);
    if (names[i])
    {
        free(names[i]);
        do
        {
            names[i] = names[i + 1];
        }
        while (names[i++]);
    }
    return 0;
}

static int sh_setenv(const char *name, const char *value, int over)
{
    char *s = malloc(strlen(name) + strlen(value) + 2);
    int i;
    (void)over;
    if (!s)
    {
        return -1;
    }
    sprintf(s, "%s=%s", name, value);
    i = name_at(name);
    if (names[i])
    {
        free(names[i]);
    }
    else if (i == NAMES)
    {
        free(s);
        return -1;
    }
    names[i] = s;
    return 0;
}

static char *sh_getenv(const char *name)
{
    int i = name_at(name);
    return names[i] ? names[i] + strlen(name) + 1 : NULL;
}

static void take_environment(void)
{
    const char *s = *(char **)((char *)_base + 0x2c);
    int i;
    for (i = 0; s && *s && i < NAMES; s += strlen(s) + 1)
    {
        if (!strncmp(s, "ARGV=", 5))
        {
            break;
        }
        if (strchr(s, '='))
        {
            names[i] = malloc(strlen(s) + 1);
            if (!names[i])
            {
                break;
            }
            strcpy(names[i++], s);
        }
    }
}

/* ---- dialogs: the old one runs when the new one has been answered, and gets its answers from here ---- */

static const ENVIRONMENT *answer;
static int answer_step, answer_save, answer_from;

static short sh_form_do(OBJECT *tree, int first)
{
    int k;
    (void)first;
    if (tree != dlg || !answer)
    {
        return 0;
    }
    if (!answer_step++)
    {
        answer_from = cur_sess(top_win()) ? cur_sess(top_win())->pk : pk_of_kind(shell_kind);
        for (k = 0; k < NPROF; k++)
        {
            memcpy(env_ed[k].set, answer->set[k], sizeof env_ed[k].set);
            if (answer->font[k] >= 0)
            {
                env_ed[k].font_mode = (short)answer->font[k];
            }
        }
        dlg[DL_ASHUNIX].ob_state = answer->own_commands ? SELECTED : 0;
        env_to_dialog(answer_from);
        if (answer->shell != answer_from)
        {
            return (short)env_radio[answer->shell];
        }
    }
    return answer_save ? DL_SAVE : DL_OK;
}

void engine_env(ENVIRONMENT *e)
{
    int k;
    use_win(top_win());
    store_prof();
    for (k = 0; k < NPROF; k++)
    {
        memcpy(e->set[k], prof[k].set, sizeof e->set[k]);
        e->font[k] = prof[k].font_mode <= FONT_6X8 ? prof[k].font_mode : -1;
    }
    e->shell = cur_sess(top_win()) ? cur_sess(top_win())->pk : pk_of_kind(shell_kind);
    e->own_commands = ash_unix;
}

void engine_env_done(const ENVIRONMENT *e, int save)
{
    if (ended)
    {
        return;
    }
    answer = e;
    answer_step = 0;
    answer_save = save;
    env_dialog();
    look_gen++;
    answer = NULL;
}

/* the colours of a tab: seen at once, and as they were after Cancel */
static session *col_tab;
static unsigned short col_now[4], col_old[4];
static int col_was, col_changed;

static win *col_window(void)
{
    return col_tab && col_tab->win && is_visible(col_tab) ? col_tab->win : 0;
}

int engine_colours_alive(void)
{
    return !ended && col_tab && col_tab->used;
}

static void guns(int gun[9])
{
    int i;
    for (i = 0; i < 9; i++)
    {
        gun[i] = cd_gun(col_now[c_pen[i / 3]], i % 3);
    }
}

int engine_colours(int gun[9])
{
    win *w = top_win();
    if (n_colours < 4)
    {
        alert(1, AL_NEEDCOL);
        return 0;
    }
    col_tab = cur_sess(w);
    if (!col_tab)
    {
        return 0;
    }
    col_was = w->meagre;
    col_changed = 0;
    memcpy(col_old, col_tab->pal, sizeof col_old);
    memcpy(col_now, col_old, sizeof col_now);
    if (!col_was)                               /* it has the desktop's: the sliders begin there */
    {
        short rgb[3];
        int i;
        for (i = 0; i < 2; i++)
        {
            vq_color(vdih, i, 0, rgb);
            col_now[i] = (unsigned short)((rgb[0] * 15L + 500) / 1000 << 8 | (rgb[1] * 15L + 500) / 1000 << 4 | (rgb[2] * 15L + 500) / 1000);
        }
        col_now[2] = col_now[3] = col_now[1];
    }
    guns(gun);
    return 1;
}

const char *engine_colours_of(void)
{
    return col_tab && col_tab->kind[0] ? col_tab->kind : "MSH";
}

static void colours_look(void)
{
    win *w = col_window();
    if (!engine_colours_alive())
    {
        return;
    }
    if (w)
    {
        cd_show(w, col_tab, col_now, &col_changed);
        if (direct_colour)
        {
            pal_applied = 0;                    /* its pens are set again before it draws */
            redraw_all(w);
        }
    }
    else
    {
        memcpy(col_tab->pal, col_now, sizeof col_now);
    }
    col_changed = 1;
}

void engine_colour(int which, int value)
{
    unsigned short *p = &col_now[c_pen[which / 3]];
    int shift = 8 - 4 * (which % 3);
    *p = (unsigned short)((*p & ~(15 << shift)) | value << shift);
    colours_look();
}

void engine_preset(int n, int gun[9])
{
    if (engine_colours_alive())
    {
        memcpy(col_now, cd_sets[n].pal ? cd_sets[n].pal : prof[col_tab->pk].pal, sizeof col_now);
        guns(gun);
        colours_look();
    }
}

void engine_colours_done(int ok)
{
    win *w = col_window();
    if (engine_colours_alive() && col_changed)
    {
        if (ok)
        {
            set_tab_colours(w, col_tab, col_now);
            if (!w)
            {
                col_tab->all_dirty = 1;
            }
        }
        else
        {
            cd_preview(col_tab, col_old);
            if (w)
            {
                w->meagre = col_was;
                if (w == pal_win && !col_was)
                {
                    pal_win = 0;
                    meagre_palette(0);
                }
                if (direct_colour)
                {
                    pal_applied = 0;
                }
                update_palette();
                redraw_all(w);
            }
        }
        look_gen++;
    }
    col_tab = NULL;
}

/* ---- see-through ---- each tab has its own. The sessions of the old program have no room for it, so it is kept here; a session's buffers tell if it is still the
 * same one */
static struct
{
    const void *whose;
    long pid;                                   /* the buffers of a closed tab are often given to the next one */
    GLASS g;
} pane[MAXSESS];
static session *glass_tab;
static const void *glass_whose;

static GLASS *pane_of(const session *s)
{
    int i = s - sess;
    if (pane[i].whose != s->b || pane[i].pid != s->child_pid)
    {
        pane[i].whose = s->b;
        pane[i].pid = s->child_pid;
        ui_glass_first(&pane[i].g);
    }
    return &pane[i].g;
}

int engine_paper(int window, int *x, int *y, int *w, int *h, short *rgb, GLASS *g)
{
    win *v = find_win(window);
    session *s = ended ? NULL : cur_sess(v);
    GRECT t;
    int i;
    if (!s)
    {
        return 0;
    }
    for (i = 0; i < MAXSESS; i++)               /* a slot that is free now may get the same memory again */
    {
        if (!sess[i].used)
        {
            pane[i].whose = NULL;
        }
    }
    get_work(v, &t);
    *x = t.g_x;
    *y = t.g_y + win_tabh(v);
    *w = t.g_w;
    *h = t.g_h - win_tabh(v);
    if (v->meagre)
    {
        unsigned short p = s->pal[s->inverse ? 1 : 0];
        rgb[0] = (p >> 8 & 15) * 17;
        rgb[1] = (p >> 4 & 15) * 17;
        rgb[2] = (p & 15) * 17;
    }
    else
    {
        vq_color(vdih, s->inverse ? 1 : 0, 0, rgb);
        for (i = 0; i < 3; i++)
        {
            rgb[i] = (short)((rgb[i] * 255L + 500) / 1000);
        }
    }
    *g = *pane_of(s);
    return 1;
}

const char *engine_glass_open(GLASS *g)
{
    static char b[40];
    win *w = top_win();
    glass_tab = cur_sess(w);
    if (!glass_tab)
    {
        return NULL;
    }
    glass_whose = glass_tab->b;
    *g = *pane_of(glass_tab);
    sprintf(b, "%d %.20s", w->cur + 1, glass_tab->kind[0] ? glass_tab->kind : "MSH");
    return b;
}

int engine_glass_alive(void)
{
    return !ended && glass_tab && glass_tab->used && glass_tab->b == glass_whose;
}

void engine_glass_set(const GLASS *g, int all)
{
    int i;
    for (i = 0; i < MAXSESS; i++)
    {
        if (sess[i].used && (all || &sess[i] == glass_tab))
        {
            *pane_of(&sess[i]) = *g;
        }
    }
}

/* the GDOS's fonts */
int engine_fonts(int *at, int *size)
{
    short d;
    use_win(top_win());
    if (!gdos_ok)
    {
        alert(1, AL_NOGDOS);
        return 0;
    }
    graf_mouse(BUSYBEE, 0);
    load_gdos_fonts();
    graf_mouse(ARROW, 0);
    if (!nfonts)
    {
        alert(1, AL_NOFONTS);
        return 0;
    }
    *at = font_index(gdos_id);
    *at = *at < 0 ? 0 : *at;
    vst_font(vdih, font_ids[*at]);
    *size = vst_point(vdih, gdos_pt, &d, &d, &d, &d);
    text_font();
    return nfonts;
}

const char *engine_font_name(int n)
{
    return font_names[n];
}

/* step 0: the size that the font has instead */
int engine_font_size(int n, int size, int step)
{
    short d;
    int got;
    vst_font(vdih, font_ids[n]);
    got = step ? step_size(font_ids[n], (short)size, step) : vst_point(vdih, size, &d, &d, &d, &d);
    text_font();
    return got;
}

void engine_font_kind(int n, int size, char *said, char *points)
{
    fd_update(n, (short)size);
    strcpy(said, fd_kind_txt);
    strcpy(points, fd_size_txt);
    text_font();
}

void engine_font_use(int n, int size)
{
    if (ended || !cur_sess(top_win()))
    {
        return;
    }
    use_win(top_win());
    gdos_id = font_ids[n];
    gdos_pt = (short)size;
    set_font(FONT_GDOS);
    look_gen++;
}

/* ---- the resource file ---- only its texts are used, so it is read here, without the AES */

#ifdef __LP64__                                 /* in the Mac's own code: addresses have 64 bits, and the file has the highest byte first */
#include <sprint64.h>

static OBJECT **its_trees;
static char **its_strings;

static int sh_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *r;
    OBJECT *objects;
    TEDINFO *teds;
    long n;
    int i, h[18];
    if (!f)
    {
        return 0;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    r = malloc(n + 1);
    if (!r || n < 36 || fread(r, 1, n, f) != n)
    {
        fclose(f);
        free(r);
        return 0;
    }
    fclose(f);
    for (i = 0; i < 18; i++)
    {
        h[i] = nv_word(r + 2 * i) & 0xffff;
    }
    if (h[17] > n || h[1] + h[10] * 24L > n || h[2] + h[12] * 28L > n || h[5] + h[15] * 4L > n || h[9] + h[11] * 4L > n)
    {
        free(r);
        return 0;
    }
    objects = calloc(h[10] + 1, sizeof *objects);
    teds = calloc(h[12] + 1, sizeof *teds);
    its_trees = calloc(h[11] + 1, sizeof *its_trees);
    its_strings = calloc(h[15] + 1, sizeof *its_strings);
    if (!objects || !teds || !its_trees || !its_strings)
    {
        return 0;
    }
    for (i = 0; i < h[12]; i++)
    {
        const char *t = r + h[2] + 28 * i;
        teds[i].te_ptext = r + nv_long(t);
        teds[i].te_ptmplt = r + nv_long(t + 4);
        teds[i].te_pvalid = r + nv_long(t + 8);
        teds[i].te_font = nv_word(t + 12);
        teds[i].te_fontid = nv_word(t + 14);
        teds[i].te_just = nv_word(t + 16);
        teds[i].te_color = nv_word(t + 18);
        teds[i].te_fontsize = nv_word(t + 20);
        teds[i].te_thickness = nv_word(t + 22);
        teds[i].te_txtlen = nv_word(t + 24);
        teds[i].te_tmplen = nv_word(t + 26);
    }
    for (i = 0; i < h[10]; i++)
    {
        const char *t = r + h[1] + 24 * i;
        OBJECT *o = &objects[i];
        long spec = (unsigned int)nv_long(t + 12);
        o->ob_next = nv_word(t);
        o->ob_head = nv_word(t + 2);
        o->ob_tail = nv_word(t + 4);
        o->ob_type = nv_word(t + 6);
        o->ob_flags = nv_word(t + 8);
        o->ob_state = nv_word(t + 10);
        o->ob_x = nv_word(t + 16);
        o->ob_y = nv_word(t + 18);
        o->ob_width = nv_word(t + 20);
        o->ob_height = nv_word(t + 22);
        switch (o->ob_type & 255)
        {
            case G_TEXT:
            case G_BOXTEXT:
            case G_FTEXT:
            case G_FBOXTEXT:
                o->ob_spec.tedinfo = &teds[(spec - h[2]) / 28];
                break;
            case G_STRING:
            case G_TITLE:
            case G_BUTTON:
                o->ob_spec.free_string = r + spec;
                break;
            default:
                o->ob_spec.index = spec;
        }
    }
    for (i = 0; i < h[11]; i++)
    {
        its_trees[i] = objects + (nv_long(r + h[9] + 4 * i) - h[1]) / 24;
    }
    for (i = 0; i < h[15]; i++)
    {
        its_strings[i] = r + nv_long(r + h[5] + 4 * i);
    }
    return 1;
}

static int sh_part(int type, int n, void *where)
{
    *(void **)where = type == R_TREE ? (void *)its_trees[n] : (void *)&its_strings[n];
    return 1;
}
#else
static char *resource;

static int sh_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    unsigned short *head;
    long n, *trees;
    int i;
    if (!f)
    {
        return 0;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    free(resource);
    resource = malloc(n);
    if (!resource || n < 36 || fread(resource, 1, n, f) != n || ((unsigned short *)resource)[17] > n)
    {
        fclose(f);
        free(resource);
        resource = NULL;
        return 0;
    }
    fclose(f);
    head = (unsigned short *)resource;
    trees = (long *)(resource + head[9]);
    for (i = 0; i < head[11]; i++)              /* objects at 1, trees at 9, free strings at 5; how many: 10, 11 and 15 */
    {
        trees[i] += (long)resource;
    }
    for (i = 0; i < head[12]; i++)
    {
        TEDINFO *t = (TEDINFO *)(resource + head[2]) + i;
        t->te_ptext += (long)resource;
        t->te_ptmplt += (long)resource;
        t->te_pvalid += (long)resource;
    }
    for (i = 0; i < head[10]; i++)
    {
        OBJECT *o = (OBJECT *)(resource + head[1]) + i;
        switch (o->ob_type & 255)
        {
            case G_TEXT:
            case G_BOXTEXT:
            case G_FTEXT:
            case G_FBOXTEXT:
            case G_STRING:
            case G_TITLE:
            case G_BUTTON:
                o->ob_spec.index += (long)resource;
        }
    }
    trees = (long *)(resource + head[5]);
    for (i = 0; i < head[15]; i++)
    {
        trees[i] += (long)resource;
    }
    return 1;
}

static int sh_part(int type, int n, void *where)
{
    unsigned short *head = (unsigned short *)resource;
    *(void **)where = type == R_TREE ? *(void **)(resource + head[9] + n * 4L) : (void *)(resource + head[5] + n * 4L);
    return 1;
}
#endif

/* ---- texts ---- */

const char *engine_word(int tree, int object)
{
    static OBJECT *const *const all[] = { &menu, &dlg, &cdlg, &fdlg };
    OBJECT *o;
    if (tree < 0)
    {
        return fstr(object);
    }
    o = &(*all[tree])[object];
    return o->ob_type == G_TITLE || o->ob_type == G_STRING || o->ob_type == G_BUTTON ? o->ob_spec.free_string : "";
}

/* ---- what the main loop does ---- */

static void sh_exit(void)
{
    ended = 1;
    ui_end();
}

void engine_do(int entry)
{
    if (ended)
    {
        return;
    }
    switch (entry)
    {
        case I_ABOUT:
            ui_about();
            break;
        case I_ENV:
            ui_env();
            break;
        case I_MEAGREEDIT:
            ui_colours();
            break;
        case I_FGDOS:
            ui_fonts();
            break;
        default:
            do_menu(0, (short)entry);
    }
}

/* the keys that the old program knows with Alternate, and what they are in its menu */
static int one_key(int key, int shift)
{
    static const char known[] = "\x10\x31\x14\x32\x11\x20\x18\x1f\x25\x12\x13\x2e\x2f\x1e\x17\x19\x78\x79\x7a\x7b\x22";
    int scan = key >> 8 & 255;
    if ((scan >= 0x3b && scan <= 0x44) || (scan >= 0x54 && scan <= 0x5d) || scan == 0x62)
    {
        return 0;                               /* function keys and Help are not for the shells */
    }
    if (shift & 8 && !(key & 255))
    {
        if (!memchr(known, scan, sizeof known - 1))
        {
            return 0;
        }
        if (scan == 0x12 || scan == 0x22)
        {
            engine_do(scan == 0x12 ? I_ENV : I_FGDOS);
            return 1;
        }
    }
    do_key((short)key, (short)shift);
    return 1;
}

static int quiet;

int engine_key(int key, int shift)
{
    int n = 0;
    if (ended || !top_win() || !one_key(key, shift))
    {
        return 0;
    }
    while (++n < 32 && !ended && top_win())     /* all that has been typed, and then one wait for the echo */
    {
        short m[8], x, y, b, k, code, c;
        if (!(evnt_multi(MU_KEYBD | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, m, 0L, &x, &y, &b, &k, &code, &c) & MU_KEYBD) || !one_key(code, k))
        {
            break;
        }
    }
    if (!ended)
    {
        wait_echo(cur_sess(top_win()));
    }
    quiet = 0;
    return 1;
}

static int sh_mkstate(short *x, short *y, short *b, short *k)
{
    vq_mouse(vdih, b, x, y);
    *k = (short)(Kbshift(-1) & 15);
    return 1;
}

static void clicked(int x, int y, int clicks, int shift)
{
    static long last = -1000;
    static short lx, ly, n;
    long t = hz200();
    n = t - last < dclick_ticks && x - lx < 4 && lx - x < 4 && y - ly < 4 && ly - y < 4 ? n + 1 : 1;
    last = t;
    lx = (short)x;
    ly = (short)y;
    do_button((short)x, (short)y, (short)(clicks > n ? clicks : n), (short)shift);
}

/* those that came while it was drawing, in their order */
static void waiting_clicks(int shift)
{
    short x[PEND_MAX], y[PEND_MAX];
    int n = 0, i;
    for (i = 0; i < pend_n; i++)                /* the window may have moved */
    {
        if (pend_moved(i))
        {
            pend_x[n] = pend_x[i];
            pend_y[n++] = pend_y[i];
        }
    }
    memcpy(x, pend_x, sizeof x);
    memcpy(y, pend_y, sizeof y);
    pend_n = 0;
    for (i = 0; i < n && !ended; i++)
    {
        replaying = 1;
        clicked(x[i], y[i], 1, shift);
        replaying = 0;
    }
}

void engine_output(void)                        /* a message of watcher() */
{
    quiet = quiet == 50 ? 40 : quiet;
    watch_vain = 1;                             /* until something could be read: engine_tick() */
}

void engine_click(int x, int y, int clicks, int shift)
{
    if (ended)
    {
        return;
    }
    if (pend_n && !seen_up && pend_held)
    {
        pend_n--;                               /* the one that is held now */
    }
    waiting_clicks(shift);
    seen_up = 0;                                /* it is held: what is drawn while it selects must not take it for a new one */
    clicked(x, y, clicks, shift);
    quiet = 0;
}

int engine_message(short *msg)
{
    win *w;
    if (ended)
    {
        return 0;
    }
    if (msg[0] == AP_TERM)
    {
        quit();
        return 1;
    }
    w = find_win(msg[3]);
    if (msg[0] == AP_DRAGDROP)
    {
        dd_receive(w, msg);
        return 1;
    }
    if (!w)
    {
        return 0;
    }
    quiet = 0;
    switch (msg[0])
    {
        case WM_UNTOPPED:
        case WM_ONTOP:
            do_message(msg);
            return 0;                           /* the forms want to know it, too */
        case VA_DRAGACCWIND:
        case WM_TOPPED:
        case WM_CLOSED:
        case WM_MOVED:
        case WM_SIZED:
        case WM_FULLED:
        case WM_ARROWED:
        case WM_VSLID:
            do_message(msg);
            return 1;
    }
    return 0;
}

long engine_tick(void)
{
    static int inside, right_was, palette, light;
    short x, y, b, k;
    int right;
    if (ended || inside)                        /* a message box waits, which began in here */
    {
        return 100;
    }
    if (watch_on && quiet == 50 && !right_was && !(_mouse_b & 3) && light < 9 && !rx_nwait && !rx_quit && !pend_n && !pending_newtab && !pending_newwin && !inv_sess)
    {
        light++;                                /* the button was all there was to look at */
        seen_up = 1;
        return 100;
    }
    inside = 1;
    rxs_idle(rx_port);
    if (rx_quit)
    {
        quit();
        return 100;
    }
    graf_mkstate(&x, &y, &b, &k);
    if (!(b & 1))
    {
        seen_up = 1;
        waiting_clicks(k);
    }
    right = (b & 2) != 0;
    if (right && !right_was && !ended)
    {
        right_click(x, y);
    }
    right_was = right;
    if (!ended)
    {
        long t0 = hz200(), t;
        int busy;
        light = 0;
        busy = poll_all();
        watch_vain = !busy && watch_vain;
        t = hz200() - t0;
        st_pass_sum += t;
        st_pass_n++;
        st_pass_max = t > st_pass_max ? t : st_pass_max;
        quiet = busy ? 0 : quiet < 50 ? quiet + (watch_there > 0 ? 10 : 1) : 50;
        if (direct_colour && pal_applied)
        {
            meagre_palette(0);
        }
        if (++palette >= 25)
        {
            palette = 0;
            update_palette();
        }
    }
    if (inv_sess && !ended)
    {
        session *s = inv_sess;
        inv_sess = 0;
        if (s->used)
        {
            set_tab_inverse(s, inv_val == 2 ? !s->inverse : inv_val);
        }
    }
    if (pending_newtab && !ended)
    {
        win *w = pending_newtab;
        pending_newtab = 0;
        if (w->used)
        {
            add_tab(w);
        }
        else
        {
            newtab_dir[0] = 0;
        }
    }
    if (pending_newwin && !ended)
    {
        session *from = pending_newwin;
        pending_newwin = 0;
        if (from->used)
        {
            newshell_window(from, newwin_spec);
        }
    }
    inside = 0;
    if (rxs_pending(rx_port) || rx_nwait || quiet < 50)
    {
        return 20;
    }
    if (ended || !watch())
    {
        return 100;
    }
    light = ui_top() > 0 && find_win(ui_top()) ? light : 10;
    return light == 10 ? 1000 : 100;
}

/* ---- the start, from main() ---- */

/* The shells are beside the other MShell, one folder up. This program's own settings are beside it, and begin with the other one's */
static void find_folders(void)
{
    char cmd[256], tail[256], up[300], p[320], *q;
    cmd[0] = 0;
    if (!shel_read(cmd, tail) || (cmd[1] != ':' && cmd[0] != '\\') || Fattrib(cmd, 0, 0) < 0)
    {
        cmd[0] = 'A' + Dgetdrv();
        cmd[1] = ':';
        Dgetpath(cmd + 2, 0);
        strcat(cmd, "\\");
    }
    q = strrchr(cmd, '\\');
    if (q)
    {
        q[1] = 0;
    }
    strcpy(app_dir, cmd);
    sprintf(inf_path, "%sSETTINGS.INF", cmd);
    sprintf(p, "%sMSH.TTP", cmd);
    if (Fattrib(p, 0, 0) < 0 && q)
    {
        strcpy(up, cmd);
        up[strlen(up) - 1] = 0;
        q = strrchr(up, '\\');
        if (q)
        {
            q[1] = 0;
            sprintf(p, "%sMSH.TTP", up);
            if (Fattrib(p, 0, 0) >= 0)
            {
                strcpy(app_dir, up);
            }
        }
    }
}

int engine_start(int count, char **word)
{
    int i, font = -1;
    char mine[300], def[300];
    short d, cw, ch, r;
    static const short ms[5] = { 450, 330, 275, 220, 165 };
    ap_id = _aes_array()[2];
    take_environment();
    nice_first = nice_now(0);
    if (!open_vdi())
    {
        return 0;
    }
    (wind_get)(0, WF_WORKXYWH, &desk_x, &desk_y, &desk_w, &desk_h);
    find_folders();
    settings_from_env();
    font_mode = -1;
    strcpy(mine, inf_path);
    if (Fattrib(inf_path, 0, 0) < 0)
    {
        sprintf(inf_path, "%sMSHELL.INF", app_dir);
    }
    load_inf();
    strcpy(inf_path, mine);
    if (load_rsc() < 0)
    {
        return 0;
    }
    if (desk_x + desk_w < 320)
    {
        alert(1, AL_LOWRES);
        return 0;
    }
    if (ff_path[0] && load_font_file(ff_path, 0) < 0)
    {
        ff_path[0] = 0;
    }
    prog[0] = 0;
    strcpy(prog_args, "-i");
    for (i = 1; i < count; i++)
    {
        if (!strcmp(word[i], "-f") && i + 1 < count)
        {
            i++;
            font = word[i][0] == '6' ? FONT_6X8 : word[i][0] == '8' ? FONT_SYS8 : FONT_SYS;
        }
        else if (!strcmp(word[i], "-s") && i + 1 < count)
        {
            sb_lines = atoi(word[++i]);
        }
        else if (!strcmp(word[i], "-p"))
        {
            use_pty = 0;
        }
        else if (!strcmp(word[i], "-e") && i + 1 < count)
        {
            sprintf(prog, "%.255s", word[++i]);
            prog_from_cmdline = 1;
            prog_args[0] = 0;
            for (i++; i < count && strlen(prog_args) + strlen(word[i]) + 2 <= sizeof prog_args; i++)
            {
                if (prog_args[0])
                {
                    strcat(prog_args, " ");
                }
                strcat(prog_args, word[i]);
            }
        }
    }
    if (Kbshift(-1) & 3)
    {
        use_pty = 0;
    }
    on_magic = detect_magic();
    if (on_magic)
    {
        use_pty = 0;
        start_mcpu();
    }
    width = desk_w / 6 > MAXWIDTH ? MAXWIDTH : desk_w / 6;
    max_rows = desk_h / 8 + 1;
    sb_lines = sb_lines < max_rows + 10 ? max_rows + 10 : sb_lines;
    rowbm_words = (width * 16 + 15) / 16 + 1;
    rowbm = malloc((long)rowbm_words * 2 * RB_ROWS);
    if (!rowbm)
    {
        alert(1, AL_NOMEM);
        return 0;
    }
    sys_h_big = char_h_aes >= 16 ? 13 : 6;
    vst_font(vdih, 1);
    vst_height(vdih, sys_h_big, &d, &d, &cw, &ch);
    tab_cw = cw;
    tab_ch = ch;
    tab_h = ch + 6;
    setup_env_dialog();
    if (!gdos_ok)
    {
        ui_menu(I_FGDOS, 0, -1);
    }
    set_boost(pri_boost);
    for (i = 0; i < NPROF; i++)
    {
        profile *p = &prof[i];
        if (font >= 0)
        {
            p->font_mode = (short)font;
        }
        if ((p->font_mode == FONT_FILE && !ff_loaded) || (p->font_mode == FONT_GDOS && !gdos_ok))
        {
            p->font_mode = -1;
        }
        if (p->font_mode < FONT_SYS || p->font_mode > FONT_FILE)
        {
            p->font_mode = i == P_ASH && ff_loaded ? FONT_FILE : narrow ? FONT_6X8 : desk_h < 300 ? FONT_SYS8 : FONT_SYS;
        }
    }
    cur_pk = -1;
    load_prof(pk_of_kind(shell_kind));
    update_menu_checks();
    meagre_base = n_colours >= 16 ? 12 : 0;
    if (n_colours < 4)
    {
        ui_menu(I_MEAGRECOL, 0, -1);
        ui_menu(I_MEAGREEDIT, 0, -1);
    }
    signal(SIGINT, on_signal);                  /* a GEM program that is stopped would hold up all others */
    signal(SIGQUIT, on_signal);
    signal(SIGHUP, on_signal);
    signal(SIGTSTP, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    r = evnt_dclick(0, 0);
    if (r >= 0 && r <= 4)
    {
        dclick_ticks = ms[r] / 5;
    }
    rx_port = rxs_open("MSHELL", ap_id, rx_command, NULL);
    sprintf(def, "%sDEFAULT.MSS", app_dir);
    if (prog_from_cmdline || open_session_file(def) <= 0)
    {
        if (new_window() < 0)
        {
            return 0;
        }
    }
    av_register();
    return 1;
}

void engine_end(void)
{
    if (!ended && vdih > 0 && menu)
    {
        quit();
    }
    if (vdih > 0)
    {
        if (fonts_loaded)
        {
            port_vst_unload_fonts(vdih, 0);
        }
        v_clsvwk(vdih);
        vdih = 0;
    }
}
