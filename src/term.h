#ifndef LW_TERM_H
#define LW_TERM_H

#include <stddef.h>
#include <stdint.h>
#include "cell.h"
#include "image.h"
#include "vt.h"

enum {
    MODE_INSERT         = 1u << 0,
    MODE_LNM            = 1u << 1,
    MODE_APPCURSOR      = 1u << 2,
    MODE_REVERSE        = 1u << 3,
    MODE_ORIGIN         = 1u << 4,
    MODE_AUTOWRAP       = 1u << 5,
    MODE_CURSOR_BLINK   = 1u << 6,
    MODE_CURSOR_VISIBLE = 1u << 7,
    MODE_APPKEYPAD      = 1u << 8,
    MODE_FOCUS          = 1u << 9,
    MODE_ALT_SCROLL     = 1u << 10,
    MODE_BRACKETED      = 1u << 11,
    MODE_SYNC           = 1u << 12,
    MODE_URGENT_BELL    = 1u << 13,
};

enum { MOUSE_NONE = 0, MOUSE_X10 = 9, MOUSE_NORMAL = 1000, MOUSE_BUTTON = 1002, MOUSE_ANY = 1003 };
enum { MOUSE_ENC_DEFAULT = 0, MOUSE_ENC_UTF8 = 1005, MOUSE_ENC_SGR = 1006, MOUSE_ENC_URXVT = 1015 };

enum { CS_ASCII, CS_DEC };

enum { COL_FG = 256, COL_BG, COL_CURSOR, COL_NCOLORS };
#define COLOR_UNSET 0xFF000000u

typedef struct {
    int      x, y;
    Cell     tmpl;
    int      wrapnext;
    int      origin;
    uint8_t  charset[4];
    int      gl;
} Cursor;

typedef struct Term Term;
typedef void (*TermWriteFn)(void *ud, const char *buf, size_t len);

struct Term {
    int       cols, rows;
    Line    **screen;
    Line    **pri, **alt;
    int       alt_active;

    Line    **sb;
    int       sb_cap, sb_count, sb_head;
    uint64_t  sb_pushed;
    int       scroll_off;

    Cursor    cur, saved_pri, saved_alt;
    int       top, bot;
    uint32_t  modes;
    int       mouse_mode, mouse_enc;
    uint8_t   kkbd[2][16];
    int       kkbd_sp[2];
    uint8_t  *tabs;
    int       cursor_style;
    uint32_t  last_char;

    uint32_t  colors[COL_NCOLORS];
    uint32_t  def_colors[COL_NCOLORS];

    char     *title;
    int       title_dirty;
    char     *cwd;
    int       dirty;
    int       bell;
    int       cleared;
    uint64_t  sync_start;

    uint32_t *cpool;
    size_t    cpool_len, cpool_cap;
    uint32_t *chash;
    size_t    chash_cap, chash_count;

    char    **links;
    int       nlinks;
    uint16_t  cur_link;

    int       cell_w, cell_h;

    int       osc52;
    ImageStore img;

    VtParser  vt;

    void     *ud;
    TermWriteFn write;
    void    (*clipboard_set)(void *ud, int primary, const char *text);
    char   *(*clipboard_get)(void *ud, int primary);
    uint64_t (*now)(void);
};

enum { KKBD_DISAMBIGUATE = 1, KKBD_EVENTS = 2, KKBD_ALTKEYS = 4, KKBD_ALL_ESC = 8, KKBD_TEXT = 16 };
static inline int term_kkbd_flags(const Term *t)
{
    int s = t->alt_active;
    return t->kkbd_sp[s] > 0 ? t->kkbd[s][t->kkbd_sp[s] - 1] : 0;
}

Term *term_new(int cols, int rows, int scrollback);
void  term_free(Term *t);
void  term_feed(Term *t, const void *buf, size_t len);
void  term_resize(Term *t, int cols, int rows);
void  term_set_scrollback(Term *t, int lines);
void  term_reset(Term *t);
void  term_clear_history(Term *t);
void  term_scroll_view(Term *t, int delta);
void  term_scroll_view_to(Term *t, int off);
void  term_set_default_colors(Term *t, const uint32_t *colors);

Line   *term_view_line(Term *t, int row);
Line   *term_abs_line(Term *t, int64_t abs);
int64_t term_abs_first(Term *t);
int64_t term_abs_last(Term *t);
int64_t term_view_to_abs(Term *t, int row);
int     term_abs_to_view(Term *t, int64_t abs);
static inline const Cell *line_cell(const Line *l, int x)
{
    static const Cell blank = {0};
    return (l && x >= 0 && x < l->len) ? &l->c[x] : &blank;
}
const char *term_link(Term *t, uint16_t id);
int         term_cell_cps(Term *t, const uint32_t *ch, const uint32_t **out);
static inline uint32_t term_base_char(Term *t, uint32_t ch)
{
    const uint32_t *cps;
    if (!(ch & CH_CLUSTER)) return ch;
    return term_cell_cps(t, &ch, &cps) > 0 ? cps[0] : ' ';
}
uint32_t    term_resolve_color(Term *t, uint32_t c, int is_fg, uint16_t attr, int bold_bright);

void term_vt_print(Term *t, uint32_t cp);
void term_vt_print_ascii(Term *t, const uint8_t *s, size_t n);
void term_vt_execute(Term *t, uint8_t c);
void term_vt_esc(Term *t, const char *inter, int ninter, char final);
void term_vt_csi(Term *t, char priv, const int *params, int n, uint32_t submask,
                 const char *inter, int ninter, char final);
void term_vt_osc(Term *t, char *s, size_t len, int bel);
void term_vt_apc(Term *t, const char *data, size_t len);
void term_linefeed(Term *t);
void term_respond(Term *t, const char *s, size_t n);
void term_vt_dcs(Term *t, char priv, const int *params, int n, const char *inter, int ninter,
                 char final, const char *data, size_t len);

#endif
