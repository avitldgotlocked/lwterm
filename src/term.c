#include "term.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAB_WIDTH 8

static const uint32_t default_16[16] = {
    0x1d1f21, 0xcc6666, 0xb5bd68, 0xf0c674, 0x81a2be, 0xb294bb, 0x8abeb7, 0xc5c8c6,
    0x666666, 0xd54e53, 0xb9ca4a, 0xe7c547, 0x7aa6da, 0xc397d8, 0x70c0b1, 0xeaeaea,
};

static const uint16_t dec_special[32] = {
    0x00A0, 0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B,
    0x2518, 0x2510, 0x250C, 0x2514, 0x253C, 0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C,
    0x2524, 0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7,
};

static void line_clear(Line *l, int from, int to, const Cell *fill);

static Line *line_new(int cols, const Cell *fill)
{
    Line *l = xmalloc(sizeof(Line) + (size_t)cols * sizeof(Cell));
    l->len = (uint16_t)cols;
    l->flags = 0;
    line_clear(l, 0, cols, fill);
    return l;
}

static Line *line_fit(Line *l, int cols, const Cell *fill)
{
    if (l->len != cols) {
        int old = l->len;
        l = xrealloc(l, sizeof(Line) + (size_t)cols * sizeof(Cell));
        for (int i = old; i < cols; i++) l->c[i] = *fill;
        l->len = (uint16_t)cols;
    }
    return l;
}

static void line_clear(Line *l, int from, int to, const Cell *fill)
{
    if (from < 0) from = 0;
    if (to > l->len) to = l->len;
    if (to <= from) return;
    if (!fill->ch && !fill->fg && !fill->bg && !fill->ulc && !fill->attr && !fill->link) {
        memset(&l->c[from], 0, sizeof(Cell) * (size_t)(to - from));
        return;
    }
    for (int i = from; i < to; i++) l->c[i] = *fill;
}

static int line_used(const Line *l)
{
    int n = l->len;
    while (n > 0 && cell_is_blank(&l->c[n - 1])) n--;
    return n;
}

static const Cell empty_cell = {0};

static Cell blank_cell(Term *t)
{
    Cell c = {0};
    c.bg = t->cur.tmpl.bg;
    return c;
}

static Line *sb_push(Term *t, Line *l)
{
    t->sb_pushed++;
    if (t->sb_cap == 0) return l;
    if (!(l->flags & LINE_WRAPPED)) {
        int used = line_used(l);
        if (used < l->len / 2) {
            l = xrealloc(l, sizeof(Line) + (size_t)used * sizeof(Cell));
            l->len = (uint16_t)used;
        }
    }
    if (t->sb_count < t->sb_cap) {
        t->sb[(t->sb_head + t->sb_count) % t->sb_cap] = l;
        t->sb_count++;
        return NULL;
    }
    Line *old = t->sb[t->sb_head];
    t->sb[t->sb_head] = l;
    t->sb_head = (t->sb_head + 1) % t->sb_cap;
    return old;
}

static Line *sb_get(Term *t, int i)
{
    return t->sb[(t->sb_head + i) % t->sb_cap];
}

static Line *sb_pop_newest(Term *t)
{
    if (t->sb_count == 0) return NULL;
    Line *l = t->sb[(t->sb_head + t->sb_count - 1) % t->sb_cap];
    t->sb_count--;
    t->sb_pushed--;
    return l;
}

void term_clear_history(Term *t)
{
    for (int i = 0; i < t->sb_count; i++) free(sb_get(t, i));
    t->sb_count = 0;
    t->sb_head = 0;
    t->scroll_off = 0;
    t->dirty = 1;
    t->cleared = 1;
}

void term_set_scrollback(Term *t, int lines)
{
    if (lines < 0) lines = 0;
    if (lines == t->sb_cap) return;
    Line **nsb = lines ? xcalloc((size_t)lines, sizeof(Line *)) : NULL;
    int keep = MIN(t->sb_count, lines);
    int drop = t->sb_count - keep;
    for (int i = 0; i < drop; i++) free(sb_get(t, i));
    for (int i = 0; i < keep; i++) nsb[i] = sb_get(t, drop + i);
    free(t->sb);
    t->sb = nsb;
    t->sb_cap = lines;
    t->sb_count = keep;
    t->sb_head = 0;
    t->scroll_off = MIN(t->scroll_off, keep);
    t->dirty = 1;
}

static void scroll_up(Term *t, int top, int bot, int n, int keep_history)
{
    int h = bot - top + 1;
    if (n <= 0) return;
    if (n > h) n = h;
    Cell fill = blank_cell(t);
    Line **s = t->screen;

    if (keep_history && !t->alt_active && top == 0 && bot == t->rows - 1) {
        for (int i = 0; i < n; i++) {
            Line *rec = sb_push(t, s[i]);
            s[i] = rec ? line_fit(rec, t->cols, &fill) : line_new(t->cols, &fill);
            if (rec) { line_clear(s[i], 0, t->cols, &fill); s[i]->flags = 0; }
        }
        if (t->scroll_off) t->scroll_off = MIN(t->scroll_off + n, t->sb_count);
    } else {
        for (int i = 0; i < n; i++) {
            line_clear(s[top + i], 0, s[top + i]->len, &fill);
            s[top + i]->flags = 0;
        }
    }
    Line *tmp[n > 64 ? 1 : 64];
    Line **save = n > 64 ? xmalloc(sizeof(Line *) * (size_t)n) : tmp;
    memcpy(save, s + top, sizeof(Line *) * (size_t)n);
    memmove(s + top, s + top + n, sizeof(Line *) * (size_t)(h - n));
    memcpy(s + bot - n + 1, save, sizeof(Line *) * (size_t)n);
    if (save != tmp) free(save);
    t->dirty = 1;
}

static void scroll_down(Term *t, int top, int bot, int n)
{
    int h = bot - top + 1;
    if (n <= 0) return;
    if (n > h) n = h;
    Cell fill = blank_cell(t);
    Line **s = t->screen;
    for (int i = 0; i < n; i++) {
        line_clear(s[bot - i], 0, s[bot - i]->len, &fill);
        s[bot - i]->flags = 0;
    }
    Line *tmp[n > 64 ? 1 : 64];
    Line **save = n > 64 ? xmalloc(sizeof(Line *) * (size_t)n) : tmp;
    memcpy(save, s + bot - n + 1, sizeof(Line *) * (size_t)n);
    memmove(s + top + n, s + top, sizeof(Line *) * (size_t)(h - n));
    memcpy(s + top, save, sizeof(Line *) * (size_t)n);
    if (save != tmp) free(save);
    t->dirty = 1;
}

static void set_cursor(Term *t, int x, int y)
{
    int miny = 0, maxy = t->rows - 1;
    if (t->cur.origin) { miny = t->top; maxy = t->bot; }
    t->cur.x = CLAMP(x, 0, t->cols - 1);
    t->cur.y = CLAMP(y, miny, maxy);
    t->cur.wrapnext = 0;
}

static void linefeed(Term *t)
{
    if (t->cur.y == t->bot) scroll_up(t, t->top, t->bot, 1, 1);
    else if (t->cur.y < t->rows - 1) t->cur.y++;
    t->cur.wrapnext = 0;
}

static void reverse_index(Term *t)
{
    if (t->cur.y == t->top) scroll_down(t, t->top, t->bot, 1);
    else if (t->cur.y > 0) t->cur.y--;
    t->cur.wrapnext = 0;
}

static void save_cursor(Term *t)
{
    if (t->alt_active) t->saved_alt = t->cur;
    else t->saved_pri = t->cur;
}

static void restore_cursor(Term *t)
{
    Cursor *s = t->alt_active ? &t->saved_alt : &t->saved_pri;
    int wrap = s->wrapnext;
    t->cur = *s;
    t->cur.x = CLAMP(t->cur.x, 0, t->cols - 1);
    t->cur.y = CLAMP(t->cur.y, 0, t->rows - 1);
    t->cur.wrapnext = wrap;
}

static Cursor default_cursor(void)
{
    Cursor c;
    memset(&c, 0, sizeof c);
    return c;
}

static void reset_tabs(Term *t)
{
    for (int i = 0; i < t->cols; i++) t->tabs[i] = (i % TAB_WIDTH) == 0 && i;
}

static void free_screen(Line **s, int rows)
{
    if (!s) return;
    for (int i = 0; i < rows; i++) free(s[i]);
    free(s);
}

static Line **alloc_screen(int cols, int rows)
{
    Line **s = xmalloc(sizeof(Line *) * (size_t)rows);
    for (int i = 0; i < rows; i++) s[i] = line_new(cols, &empty_cell);
    return s;
}

static void clear_links(Term *t)
{
    for (int i = 0; i < t->nlinks; i++) free(t->links[i]);
    free(t->links);
    t->links = NULL;
    t->nlinks = 0;
    t->cur_link = 0;
}

void term_set_default_colors(Term *t, const uint32_t *colors)
{
    memcpy(t->def_colors, colors, sizeof t->def_colors);
    memcpy(t->colors, colors, sizeof t->colors);
    t->dirty = 1;
}

static void default_colors(uint32_t *c)
{
    for (int i = 0; i < 16; i++) c[i] = default_16[i];
    static const int lv[6] = {0, 95, 135, 175, 215, 255};
    for (int i = 0; i < 216; i++)
        c[16 + i] = (uint32_t)(lv[i / 36] << 16 | lv[(i / 6) % 6] << 8 | lv[i % 6]);
    for (int i = 0; i < 24; i++) {
        uint32_t g = (uint32_t)(8 + 10 * i);
        c[232 + i] = g << 16 | g << 8 | g;
    }
    c[COL_FG] = 0xc5c8c6;
    c[COL_BG] = 0x1d1f21;
    c[COL_CURSOR] = COLOR_UNSET;
}

static void soft_reset(Term *t)
{
    t->modes = MODE_AUTOWRAP | MODE_CURSOR_VISIBLE | MODE_ALT_SCROLL;
    t->top = 0;
    t->bot = t->rows - 1;
    t->cur.tmpl = empty_cell;
    t->cur.origin = 0;
    t->cur.gl = 0;
    memset(t->cur.charset, CS_ASCII, sizeof t->cur.charset);
    t->cur.wrapnext = 0;
    t->saved_pri = t->saved_alt = default_cursor();
    t->cursor_style = 0;
}

void term_reset(Term *t)
{
    image_clear(t, IMG_CLEAR_ALL);
    if (t->alt_active) { t->screen = t->pri; t->alt_active = 0; }
    t->cur = default_cursor();
    soft_reset(t);
    t->mouse_mode = MOUSE_NONE;
    t->mouse_enc = MOUSE_ENC_DEFAULT;
    t->kkbd_sp[0] = t->kkbd_sp[1] = 0;
    reset_tabs(t);
    memcpy(t->colors, t->def_colors, sizeof t->colors);
    for (int y = 0; y < t->rows; y++) {
        line_clear(t->pri[y], 0, t->pri[y]->len, &empty_cell);
        t->pri[y]->flags = 0;
        line_clear(t->alt[y], 0, t->alt[y]->len, &empty_cell);
        t->alt[y]->flags = 0;
    }
    clear_links(t);
    t->scroll_off = 0;
    t->dirty = 1;
    t->cleared = 1;
}

Term *term_new(int cols, int rows, int scrollback)
{
    Term *t = xcalloc(1, sizeof *t);
    t->cols = MAX(cols, 2);
    t->rows = MAX(rows, 1);
    t->pri = alloc_screen(t->cols, t->rows);
    t->alt = alloc_screen(t->cols, t->rows);
    t->screen = t->pri;
    t->tabs = xcalloc((size_t)t->cols, 1);
    t->osc52 = 1;
    default_colors(t->def_colors);
    vt_init(&t->vt);
    term_set_scrollback(t, scrollback);
    term_reset(t);
    t->cleared = 0;
    return t;
}

void term_free(Term *t)
{
    if (!t) return;
    free_screen(t->pri, t->rows);
    free_screen(t->alt, t->rows);
    term_clear_history(t);
    free(t->sb);
    free(t->tabs);
    free(t->title);
    free(t->cwd);
    clear_links(t);
    free(t->cpool);
    free(t->chash);
    image_store_free(&t->img);
    vt_free(&t->vt);
    free(t);
}

void term_feed(Term *t, const void *buf, size_t len)
{
    vt_feed(t, buf, len);
}

Line *term_view_line(Term *t, int row)
{
    if (row < 0 || row >= t->rows) return NULL;
    if (t->alt_active) return t->screen[row];
    if (row < t->scroll_off) return sb_get(t, t->sb_count - t->scroll_off + row);
    return t->screen[row - t->scroll_off];
}

int64_t term_abs_first(Term *t)
{
    return t->alt_active ? (int64_t)t->sb_pushed : (int64_t)t->sb_pushed - t->sb_count;
}

int64_t term_abs_last(Term *t) { return (int64_t)t->sb_pushed + t->rows - 1; }

Line *term_abs_line(Term *t, int64_t abs)
{
    int64_t base = (int64_t)t->sb_pushed;
    if (abs >= base) {
        int64_t r = abs - base;
        return r < t->rows ? t->screen[r] : NULL;
    }
    if (t->alt_active) return NULL;
    int64_t i = t->sb_count - (base - abs);
    return i >= 0 ? sb_get(t, (int)i) : NULL;
}

int64_t term_view_to_abs(Term *t, int row)
{
    int off = t->alt_active ? 0 : t->scroll_off;
    return (int64_t)t->sb_pushed + row - off;
}

int term_abs_to_view(Term *t, int64_t abs)
{
    int off = t->alt_active ? 0 : t->scroll_off;
    int64_t v = abs - (int64_t)t->sb_pushed + off;
    if (v < -1000000) v = -1000000;
    if (v > 1000000) v = 1000000;
    return (int)v;
}

void term_scroll_view_to(Term *t, int off)
{
    if (t->alt_active) off = 0;
    off = CLAMP(off, 0, t->sb_count);
    if (off != t->scroll_off) {
        t->scroll_off = off;
        t->dirty = 1;
    }
}

void term_scroll_view(Term *t, int delta) { term_scroll_view_to(t, t->scroll_off + delta); }

const char *term_link(Term *t, uint16_t id)
{
    return (id > 0 && id <= t->nlinks) ? t->links[id - 1] : NULL;
}

uint32_t term_resolve_color(Term *t, uint32_t c, int is_fg, uint16_t attr, int bold_bright)
{
    switch (COLOR_KIND(c)) {
    case CK_PALETTE: {
        unsigned i = c & 0xFF;
        if (is_fg && bold_bright && (attr & ATTR_BOLD) && i < 8) i += 8;
        return t->colors[i];
    }
    case CK_RGB:
        return c & 0xFFFFFF;
    default:
        return t->colors[is_fg ? COL_FG : COL_BG];
    }
}

static void reflow(Term *t, int ncols, int nrows)
{
    int ocols = t->cols;
    int last = t->cur.y;
    for (int y = t->rows - 1; y > last; y--)
        if (line_used(t->pri[y]) > 0) { last = y; break; }

    int nold = t->sb_count + last + 1;
    Line **old = xmalloc(sizeof(Line *) * (size_t)nold);
    for (int i = 0; i < t->sb_count; i++) old[i] = sb_get(t, i);
    for (int y = 0; y <= last; y++) old[t->sb_count + y] = t->pri[y];
    int cur_line = t->sb_count + t->cur.y;
    int cur_x = t->cur.x;
    int cur_wrapnext = t->cur.wrapnext;

    Line **out = NULL;
    int nout = 0, out_cap = 0;
    int new_cur_line = -1, new_cur_x = 0;
    int new_top = 0;
    int64_t old_base = (int64_t)t->sb_pushed - t->sb_count;
    int *lmap = t->img.npl ? xmalloc(sizeof(int) * (size_t)nold) : NULL;
    Cell *lbuf = NULL;
    int lcap = 0;

    for (int i = 0; i < nold;) {
        int len = 0, cur_off = -1;
        uint16_t flags0 = old[i]->flags & LINE_PROMPT;
        int j = i;
        for (;; j++) {
            Line *l = old[j];
            int wrapped = (l->flags & LINE_WRAPPED) && j + 1 < nold;
            int take = wrapped ? MAX(l->len, ocols) : line_used(l);
            if (lmap) lmap[j] = len;
            if (j == cur_line) {
                cur_off = len + cur_x;
                if (cur_wrapnext) cur_off++;
                if (take < cur_x) take = MIN(cur_x, l->len);
            }
            if (len + take > lcap) {
                lcap = (len + take) * 2 + 64;
                lbuf = xrealloc(lbuf, sizeof(Cell) * (size_t)lcap);
            }
            for (int k = 0; k < take; k++) lbuf[len + k] = k < l->len ? l->c[k] : empty_cell;
            len += take;
            if (!wrapped) break;
        }
        if (i <= t->sb_count && t->sb_count <= j) new_top = nout;
        if (lmap)
            for (int q = i; q <= j; q++) lmap[q] = nout + lmap[q] / MAX(ncols, 1);
        if (cur_off >= len) {
            if (cur_off + 1 > lcap) {
                lcap = cur_off + 65;
                lbuf = xrealloc(lbuf, sizeof(Cell) * (size_t)lcap);
            }
            for (int k = len; k <= cur_off; k++) lbuf[k] = empty_cell;
            len = cur_off + 1;
        }
        int pos = 0;
        int first = 1;
        do {
            if (nout == out_cap) {
                out_cap = out_cap ? out_cap * 2 : 256;
                out = xrealloc(out, sizeof(Line *) * (size_t)out_cap);
            }
            Line *nl = line_new(ncols, &empty_cell);
            if (first) nl->flags |= flags0;
            first = 0;
            int x = 0;
            while (pos < len && x < ncols) {
                Cell c = lbuf[pos];
                if ((c.attr & ATTR_WIDE) && x == ncols - 1) break;
                if (pos == cur_off) { new_cur_line = nout; new_cur_x = x; }
                nl->c[x++] = c;
                pos++;
                if ((c.attr & ATTR_WIDE) && pos < len && x < ncols) nl->c[x++] = lbuf[pos++];
            }
            if (pos < len) nl->flags |= LINE_WRAPPED;
            out[nout++] = nl;
        } while (pos < len);

        i = j + 1;
    }
    free(lbuf);

    if (new_cur_line < 0) { new_cur_line = nout > 0 ? nout - 1 : 0; new_cur_x = 0; }
    if (nout == 0) {
        out = xrealloc(out, sizeof(Line *));
        out[nout++] = line_new(ncols, &empty_cell);
    }

    int start = new_top;
    if (new_cur_line >= start + nrows) start = new_cur_line - nrows + 1;
    if (new_cur_line < start) start = new_cur_line;
    if (new_cur_line >= start + nrows) start = new_cur_line - nrows + 1;

    for (int i = 0; i < nold; i++) free(old[i]);
    free(old);
    for (int y = last + 1; y < t->rows; y++) free(t->pri[y]);
    free(t->pri);

    t->sb_count = 0;
    t->sb_head = 0;
    for (int i = 0; i < start; i++) {
        Line *l = out[i];
        if (t->sb_cap == 0) { free(l); continue; }
        if (t->sb_count == t->sb_cap) {
            free(t->sb[t->sb_head]);
            t->sb[t->sb_head] = l;
            t->sb_head = (t->sb_head + 1) % t->sb_cap;
        } else {
            t->sb[(t->sb_head + t->sb_count) % t->sb_cap] = l;
            t->sb_count++;
        }
    }
    t->pri = xmalloc(sizeof(Line *) * (size_t)nrows);
    int y = 0;
    for (int i = start; i < nout && y < nrows; i++) t->pri[y++] = out[i];
    for (int i = start + nrows; i < nout; i++) free(out[i]);
    for (; y < nrows; y++) t->pri[y] = line_new(ncols, &empty_cell);
    free(out);

    t->cur.y = new_cur_line - start;
    t->cur.x = MIN(new_cur_x, ncols - 1);
    t->cur.wrapnext = 0;

    if (lmap) {
        for (int i = 0; i < t->img.npl; i++) {
            Placement *pl = &t->img.pl[i];
            if (pl->alt) continue;
            int64_t oi = pl->line - old_base;
            int64_t ni;
            if (oi < 0) ni = oi;
            else if (oi < nold) ni = lmap[oi];
            else ni = new_cur_line + (oi - cur_line);
            pl->line = (int64_t)t->sb_pushed + (ni - start);
        }
        free(lmap);
    }
}

void term_resize(Term *t, int cols, int rows)
{
    cols = CLAMP(cols, 2, 65535);
    rows = MAX(rows, 1);
    if (cols == t->cols && rows == t->rows) return;

    Cursor tmp_cur = t->cur;

    if (t->alt_active) t->cur = t->saved_pri;
    if (cols != t->cols) {
        reflow(t, cols, rows);
    } else {
        Line **np = xmalloc(sizeof(Line *) * (size_t)rows);
        if (rows < t->rows) {
            int excess = t->rows - rows;
            int empty_below = 0;
            for (int y = t->rows - 1; y > t->cur.y && empty_below < excess; y--) {
                if (line_used(t->pri[y]) > 0) break;
                empty_below++;
            }
            int push = MIN(excess - empty_below, t->cur.y);
            for (int i = 0; i < push; i++) {
                Line *rec = sb_push(t, t->pri[i]);
                free(rec);
            }
            int k = 0;
            for (int i = push; i < t->rows; i++) {
                if (k < rows) np[k++] = t->pri[i];
                else free(t->pri[i]);
            }
            t->cur.y -= push;
        } else {
            int extra = rows - t->rows;
            int pull = MIN(extra, t->sb_count);
            for (int i = pull - 1; i >= 0; i--) {
                Line *l = sb_pop_newest(t);
                np[i] = line_fit(l, cols, &empty_cell);
            }
            for (int i = 0; i < t->rows; i++) np[pull + i] = t->pri[i];
            for (int i = pull + t->rows; i < rows; i++) np[i] = line_new(cols, &empty_cell);
            t->cur.y += pull;
        }
        free(t->pri);
        t->pri = np;
    }
    if (t->alt_active) { t->saved_pri = t->cur; t->cur = tmp_cur; }

    Line **na = xmalloc(sizeof(Line *) * (size_t)rows);
    int shift = 0;
    if (t->alt_active && t->cur.y >= rows) shift = t->cur.y - rows + 1;
    for (int i = 0; i < rows; i++) {
        int src = i + shift;
        if (src < t->rows) na[i] = line_fit(t->alt[src], cols, &empty_cell);
        else na[i] = line_new(cols, &empty_cell);
    }
    for (int i = 0; i < shift && i < t->rows; i++) free(t->alt[i]);
    for (int i = rows + shift; i < t->rows; i++) free(t->alt[i]);
    free(t->alt);
    t->alt = na;
    if (t->alt_active) t->cur.y -= shift;

    t->screen = t->alt_active ? t->alt : t->pri;
    t->tabs = xrealloc(t->tabs, (size_t)cols);
    for (int i = t->cols; i < cols; i++) t->tabs[i] = (i % TAB_WIDTH) == 0;
    t->cols = cols;
    t->rows = rows;
    t->top = 0;
    t->bot = rows - 1;
    t->cur.x = CLAMP(t->cur.x, 0, cols - 1);
    t->cur.y = CLAMP(t->cur.y, 0, rows - 1);
    Cursor *sv[2] = {&t->saved_pri, &t->saved_alt};
    for (int i = 0; i < 2; i++) {
        sv[i]->x = CLAMP(sv[i]->x, 0, cols - 1);
        sv[i]->y = CLAMP(sv[i]->y, 0, rows - 1);
    }
    t->scroll_off = MIN(t->scroll_off, t->sb_count);
    t->dirty = 1;
    t->cleared = 1;
}

static void respond(Term *t, const char *s, size_t n)
{
    if (t->write) t->write(t->ud, s, n);
}

#define RESPOND_LIT(t, lit) respond((t), lit, sizeof(lit) - 1)
static void respondf(Term *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void respondf(Term *t, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) respond(t, buf, (size_t)MIN(n, (int)sizeof buf - 1));
}

void term_linefeed(Term *t) { linefeed(t); }
void term_respond(Term *t, const char *s, size_t n) { respond(t, s, n); }

void term_vt_apc(Term *t, const char *data, size_t len) { image_kitty(t, data, len); }

static void fix_wide(Line *l, int x)
{
    if (x < 0 || x >= l->len) return;
    Cell *c = &l->c[x];
    if ((c->attr & ATTR_WIDE_SPACER) && x > 0) {
        l->c[x - 1].ch = ' ';
        l->c[x - 1].attr &= (uint16_t)~ATTR_WIDE;
    }
    if ((c->attr & ATTR_WIDE) && x + 1 < l->len) {
        l->c[x + 1].ch = ' ';
        l->c[x + 1].attr &= (uint16_t)~ATTR_WIDE_SPACER;
    }
}

static inline void put_char(Term *t, uint32_t cp, int w)
{
    Cursor *cur = &t->cur;
    Line *l;

    if (cur->wrapnext && (t->modes & MODE_AUTOWRAP)) {
        t->screen[cur->y]->flags |= LINE_WRAPPED;
        cur->x = 0;
        linefeed(t);
    }
    if (w == 2 && cur->x == t->cols - 1) {
        if (t->modes & MODE_AUTOWRAP) {
            l = t->screen[cur->y];
            fix_wide(l, cur->x);
            l->c[cur->x] = blank_cell(t);
            l->flags |= LINE_WRAPPED;
            cur->x = 0;
            linefeed(t);
        } else {
            w = 1;
        }
    }
    l = t->screen[cur->y];
    int x = cur->x;
    if (x < 0 || x + w > l->len) return;

    if (t->modes & MODE_INSERT) {
        int n = t->cols - x - w;
        if (n > 0) memmove(&l->c[x + w], &l->c[x], sizeof(Cell) * (size_t)n);
    }
    fix_wide(l, x);
    if (w == 2) fix_wide(l, x + 1);

    Cell *c = &l->c[x];
    *c = cur->tmpl;
    c->ch = cp;
    c->link = t->cur_link;
    if (w == 2) {
        c->attr |= ATTR_WIDE;
        c[1] = cur->tmpl;
        c[1].ch = 0;
        c[1].link = t->cur_link;
        c[1].attr |= ATTR_WIDE_SPACER;
    }
    t->last_char = cp;
    if (x + w >= t->cols) {
        cur->x = t->cols - 1;
        cur->wrapnext = 1;
    } else {
        cur->x = x + w;
    }
}

#define CPOOL_MAX (4u << 20)

static uint32_t hash_cps(const uint32_t *cps, int n)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) { h ^= cps[i]; h *= 16777619u; }
    return h;
}

int term_cell_cps(Term *t, const uint32_t *ch, const uint32_t **out)
{
    if (!(*ch & CH_CLUSTER)) { *out = ch; return 1; }
    size_t off = *ch & ~CH_CLUSTER;
    if (off >= t->cpool_len) { *out = ch; return 0; }
    *out = &t->cpool[off + 1];
    return (int)t->cpool[off];
}

static void chash_insert(Term *t, size_t off)
{
    const uint32_t *rec = &t->cpool[off];
    size_t mask = t->chash_cap - 1, h = hash_cps(rec + 1, (int)rec[0]) & mask;
    while (t->chash[h]) h = (h + 1) & mask;
    t->chash[h] = (uint32_t)off + 1;
    t->chash_count++;
}

static uint32_t intern_cluster(Term *t, const uint32_t *cps, int n)
{
    if (t->chash_count * 2 >= t->chash_cap) {
        size_t ncap = t->chash_cap ? t->chash_cap * 2 : 1024;
        free(t->chash);
        t->chash = xcalloc(ncap, sizeof(uint32_t));
        t->chash_cap = ncap;
        t->chash_count = 0;
        for (size_t off = 0; off < t->cpool_len; off += t->cpool[off] + 1) chash_insert(t, off);
    }
    size_t mask = t->chash_cap - 1, h = hash_cps(cps, n) & mask;
    while (t->chash[h]) {
        size_t off = t->chash[h] - 1;
        if ((int)t->cpool[off] == n && !memcmp(&t->cpool[off + 1], cps, sizeof(uint32_t) * (size_t)n))
            return CH_CLUSTER | (uint32_t)off;
        h = (h + 1) & mask;
    }
    if (t->cpool_len + (size_t)n + 1 > CPOOL_MAX) return 0;
    if (t->cpool_len + (size_t)n + 1 > t->cpool_cap) {
        t->cpool_cap = MAX(t->cpool_cap * 2, 4096);
        t->cpool = xrealloc(t->cpool, sizeof(uint32_t) * t->cpool_cap);
    }
    size_t off = t->cpool_len;
    t->cpool[off] = (uint32_t)n;
    memcpy(&t->cpool[off + 1], cps, sizeof(uint32_t) * (size_t)n);
    t->cpool_len += (size_t)n + 1;
    chash_insert(t, off);
    return CH_CLUSTER | (uint32_t)off;
}

static Cell *prev_cell(Term *t)
{
    Line *l = t->screen[t->cur.y];
    int x = t->cur.wrapnext ? t->cur.x : t->cur.x - 1;
    if (x < 0) return NULL;
    if ((l->c[x].attr & ATTR_WIDE_SPACER) && x > 0) x--;
    return l->c[x].ch ? &l->c[x] : NULL;
}

static void append_to_cell(Term *t, Cell *c, uint32_t cp)
{
    uint32_t buf[32];
    const uint32_t *cur;
    int n = term_cell_cps(t, &c->ch, &cur);
    if (n <= 0 || n >= (int)ARRAY_LEN(buf)) return;
    memcpy(buf, cur, sizeof(uint32_t) * (size_t)n);
    buf[n++] = cp;
    uint32_t v = intern_cluster(t, buf, n);
    if (v) c->ch = v;
}

static int cell_ends_with_zwj(Term *t, const Cell *c)
{
    const uint32_t *cps;
    int n = term_cell_cps(t, &c->ch, &cps);
    return n > 1 && cps[n - 1] == 0x200D;
}

void term_vt_print(Term *t, uint32_t cp)
{
    if (cp >= 0x5F && cp <= 0x7E && t->cur.charset[t->cur.gl] == CS_DEC)
        cp = dec_special[cp - 0x5F];
    int w = cp < 0x7F ? 1 : lw_wcwidth(cp);
    if (w < 0) return;
    if (w == 0) {
        Cell *c = prev_cell(t);
        if (c) { append_to_cell(t, c, cp); t->dirty = 1; }
        return;
    }
    if (cp >= 0x1F000) {
        Cell *c = prev_cell(t);
        if (c && cell_ends_with_zwj(t, c)) { append_to_cell(t, c, cp); t->dirty = 1; return; }
    }
    put_char(t, cp, w);
    t->dirty = 1;
}

void term_vt_print_ascii(Term *t, const uint8_t *s, size_t n)
{
    if (t->cur.charset[t->cur.gl] == CS_DEC || (t->modes & MODE_INSERT)) {
        for (size_t i = 0; i < n; i++) term_vt_print(t, s[i]);
        return;
    }
    Cursor *cur = &t->cur;
    for (size_t i = 0; i < n;) {
        if (cur->wrapnext) {
            if (!(t->modes & MODE_AUTOWRAP)) {
                Line *l = t->screen[cur->y];
                fix_wide(l, cur->x);
                l->c[cur->x] = cur->tmpl;
                l->c[cur->x].ch = s[n - 1];
                l->c[cur->x].link = t->cur_link;
                t->last_char = s[n - 1];
                break;
            }
            t->screen[cur->y]->flags |= LINE_WRAPPED;
            cur->x = 0;
            cur->wrapnext = 0;
            linefeed(t);
        }
        Line *l = t->screen[cur->y];
        int x = cur->x;
        int room = t->cols - x;
        int k = (int)MIN((size_t)room, n - i);
        fix_wide(l, x);
        fix_wide(l, x + k - 1);
        Cell tmpl = cur->tmpl;
        tmpl.link = t->cur_link;
        Cell *c = &l->c[x];
        for (int j = 0; j < k; j++) {
            c[j] = tmpl;
            c[j].ch = s[i + j];
        }
        i += (size_t)k;
        t->last_char = s[i - 1];
        if (x + k >= t->cols) {
            cur->x = t->cols - 1;
            cur->wrapnext = 1;
        } else {
            cur->x = x + k;
        }
    }
    t->dirty = 1;
}

static void tab_forward(Term *t, int n)
{
    int x = t->cur.x;
    while (n-- > 0) {
        x++;
        while (x < t->cols - 1 && !t->tabs[x]) x++;
        if (x >= t->cols - 1) { x = t->cols - 1; break; }
    }
    t->cur.x = x;
    t->cur.wrapnext = 0;
}

static void tab_backward(Term *t, int n)
{
    int x = t->cur.x;
    while (n-- > 0 && x > 0) {
        x--;
        while (x > 0 && !t->tabs[x]) x--;
    }
    t->cur.x = x;
    t->cur.wrapnext = 0;
}

void term_vt_execute(Term *t, uint8_t c)
{
    switch (c) {
    case 0x07: t->bell = 1; break;
    case 0x08:
        if (t->cur.x > 0) t->cur.x--;
        t->cur.wrapnext = 0;
        break;
    case 0x09: tab_forward(t, 1); break;
    case 0x0A: case 0x0B: case 0x0C:
        linefeed(t);
        if (t->modes & MODE_LNM) t->cur.x = 0;
        break;
    case 0x0D: t->cur.x = 0; t->cur.wrapnext = 0; break;
    case 0x0E: t->cur.gl = 1; break;
    case 0x0F: t->cur.gl = 0; break;
    default: break;
    }
    t->dirty = 1;
}

void term_vt_esc(Term *t, const char *inter, int ninter, char final)
{
    if (ninter == 0) {
        switch (final) {
        case '7': save_cursor(t); break;
        case '8': restore_cursor(t); break;
        case 'D': linefeed(t); break;
        case 'E': linefeed(t); t->cur.x = 0; break;
        case 'H': t->tabs[t->cur.x] = 1; break;
        case 'M': reverse_index(t); break;
        case 'c': term_reset(t); break;
        case '=': t->modes |= MODE_APPKEYPAD; break;
        case '>': t->modes &= ~MODE_APPKEYPAD; break;
        case 'Z': RESPOND_LIT(t, "\033[?62;4;22c"); break;
        default: break;
        }
    } else if (ninter == 1) {
        char i = inter[0];
        if (i == '(' || i == ')' || i == '*' || i == '+') {
            int g = i == '(' ? 0 : i == ')' ? 1 : i == '*' ? 2 : 3;
            t->cur.charset[g] = final == '0' ? CS_DEC : CS_ASCII;
        } else if (i == '#' && final == '8') {
            for (int y = 0; y < t->rows; y++) {
                for (int x = 0; x < t->cols; x++) {
                    t->screen[y]->c[x] = empty_cell;
                    t->screen[y]->c[x].ch = 'E';
                }
                t->screen[y]->flags = 0;
            }
            t->top = 0; t->bot = t->rows - 1;
            set_cursor(t, 0, 0);
        }
    }
    t->dirty = 1;
}

static void erase_display(Term *t, int mode)
{
    Cell fill = blank_cell(t);
    Line **s = t->screen;
    int cx = t->cur.x, cy = t->cur.y;
    switch (mode) {
    case 0:
        fix_wide(s[cy], cx);
        line_clear(s[cy], cx, t->cols, &fill);
        s[cy]->flags &= ~LINE_WRAPPED;
        for (int y = cy + 1; y < t->rows; y++) { line_clear(s[y], 0, t->cols, &fill); s[y]->flags = 0; }
        break;
    case 1:
        for (int y = 0; y < cy; y++) { line_clear(s[y], 0, t->cols, &fill); s[y]->flags = 0; }
        fix_wide(s[cy], cx);
        line_clear(s[cy], 0, cx + 1, &fill);
        break;
    case 2: {
        if (!t->alt_active && t->sb_cap > 0) {
            int last = -1;
            for (int y = t->rows - 1; y >= 0; y--)
                if (line_used(s[y]) > 0) { last = y; break; }
            if (last >= 0) {
                int keep = t->scroll_off;
                scroll_up(t, 0, t->rows - 1, last + 1, 1);
                t->scroll_off = keep ? MIN(keep + last + 1, t->sb_count) : 0;
            }
        }
        for (int y = 0; y < t->rows; y++) { line_clear(s[y], 0, t->cols, &fill); s[y]->flags = 0; }
        t->cleared = 1;
        break;
    }
    case 3:
        term_clear_history(t);
        image_clear(t, IMG_CLEAR_HISTORY);
        break;
    }
    if (mode == 2 && t->alt_active) image_clear(t, IMG_CLEAR_SCREEN);
    t->dirty = 1;
}

static void erase_line(Term *t, int mode)
{
    Cell fill = blank_cell(t);
    Line *l = t->screen[t->cur.y];
    int cx = t->cur.x;
    fix_wide(l, cx);
    switch (mode) {
    case 0: line_clear(l, cx, t->cols, &fill); l->flags &= ~LINE_WRAPPED; break;
    case 1: line_clear(l, 0, cx + 1, &fill); break;
    case 2: line_clear(l, 0, t->cols, &fill); l->flags &= ~LINE_WRAPPED; break;
    }
    t->dirty = 1;
}

static void insert_chars(Term *t, int n)
{
    Line *l = t->screen[t->cur.y];
    int x = t->cur.x;
    n = MIN(n, t->cols - x);
    fix_wide(l, x);
    memmove(&l->c[x + n], &l->c[x], sizeof(Cell) * (size_t)(t->cols - x - n));
    Cell fill = blank_cell(t);
    line_clear(l, x, x + n, &fill);
    t->cur.wrapnext = 0;
    t->dirty = 1;
}

static void delete_chars(Term *t, int n)
{
    Line *l = t->screen[t->cur.y];
    int x = t->cur.x;
    n = MIN(n, t->cols - x);
    fix_wide(l, x);
    fix_wide(l, x + n - 1);
    memmove(&l->c[x], &l->c[x + n], sizeof(Cell) * (size_t)(t->cols - x - n));
    Cell fill = blank_cell(t);
    line_clear(l, t->cols - n, t->cols, &fill);
    t->cur.wrapnext = 0;
    t->dirty = 1;
}

static void erase_chars(Term *t, int n)
{
    Line *l = t->screen[t->cur.y];
    int x = t->cur.x;
    n = MIN(n, t->cols - x);
    fix_wide(l, x);
    fix_wide(l, x + n - 1);
    Cell fill = blank_cell(t);
    line_clear(l, x, x + n, &fill);
    t->cur.wrapnext = 0;
    t->dirty = 1;
}

static int parse_ext_color(const int *p, int n, uint32_t sub, int i, uint32_t *out)
{
    if (i + 1 < n && (sub & (1u << (i + 1)))) {
        int k = 0;
        while (i + 1 + k < n && (sub & (1u << (i + 1 + k)))) k++;
        int type = p[i + 1];
        if (type == 5 && k >= 2) *out = COLOR_PALETTE(p[i + 2] & 0xFF);
        else if (type == 2 && k >= 5) *out = COLOR_RGB(p[i + 3] & 0xFF, p[i + 4] & 0xFF, p[i + 5] & 0xFF);
        else if (type == 2 && k == 4) *out = COLOR_RGB(p[i + 2] & 0xFF, p[i + 3] & 0xFF, p[i + 4] & 0xFF);
        return k;
    }
    if (i + 2 < n && p[i + 1] == 5) {
        *out = COLOR_PALETTE(p[i + 2] & 0xFF);
        return 2;
    }
    if (i + 4 < n && p[i + 1] == 2) {
        *out = COLOR_RGB(p[i + 2] & 0xFF, p[i + 3] & 0xFF, p[i + 4] & 0xFF);
        return 4;
    }
    return n - i - 1;
}

static void set_ul(Cell *c, int style)
{
    c->attr = (uint16_t)((c->attr & ~ATTR_UL_MASK) | ((style & 7) << ATTR_UL_SHIFT));
}

static void sgr(Term *t, const int *p, int n, uint32_t sub)
{
    Cell *c = &t->cur.tmpl;
    if (n == 0) { *c = empty_cell; return; }
    for (int i = 0; i < n; i++) {
        int v = p[i];
        switch (v) {
        case 0: *c = empty_cell; break;
        case 1: c->attr |= ATTR_BOLD; break;
        case 2: c->attr |= ATTR_DIM; break;
        case 3: c->attr |= ATTR_ITALIC; break;
        case 4:
            if (i + 1 < n && (sub & (1u << (i + 1)))) {
                int st = p[i + 1];
                set_ul(c, st <= 5 ? st : UL_SINGLE);
                while (i + 1 < n && (sub & (1u << (i + 1)))) i++;
            } else {
                set_ul(c, UL_SINGLE);
            }
            break;
        case 5: case 6: c->attr |= ATTR_BLINK; break;
        case 7: c->attr |= ATTR_INVERSE; break;
        case 8: c->attr |= ATTR_HIDDEN; break;
        case 9: c->attr |= ATTR_STRIKE; break;
        case 21: set_ul(c, UL_DOUBLE); break;
        case 22: c->attr &= (uint16_t)~(ATTR_BOLD | ATTR_DIM); break;
        case 23: c->attr &= (uint16_t)~ATTR_ITALIC; break;
        case 24: set_ul(c, UL_NONE); break;
        case 25: c->attr &= (uint16_t)~ATTR_BLINK; break;
        case 27: c->attr &= (uint16_t)~ATTR_INVERSE; break;
        case 28: c->attr &= (uint16_t)~ATTR_HIDDEN; break;
        case 29: c->attr &= (uint16_t)~ATTR_STRIKE; break;
        case 38: i += parse_ext_color(p, n, sub, i, &c->fg); break;
        case 39: c->fg = COLOR_DEFAULT; break;
        case 48: i += parse_ext_color(p, n, sub, i, &c->bg); break;
        case 49: c->bg = COLOR_DEFAULT; break;
        case 53: c->attr |= ATTR_OVERLINE; break;
        case 55: c->attr &= (uint16_t)~ATTR_OVERLINE; break;
        case 58: i += parse_ext_color(p, n, sub, i, &c->ulc); break;
        case 59: c->ulc = COLOR_DEFAULT; break;
        default:
            if (v >= 30 && v <= 37) c->fg = COLOR_PALETTE(v - 30);
            else if (v >= 40 && v <= 47) c->bg = COLOR_PALETTE(v - 40);
            else if (v >= 90 && v <= 97) c->fg = COLOR_PALETTE(v - 90 + 8);
            else if (v >= 100 && v <= 107) c->bg = COLOR_PALETTE(v - 100 + 8);
            break;
        }
    }
}

static void switch_alt(Term *t, int on, int clear)
{
    if (on == t->alt_active) return;
    if (on) {
        t->screen = t->alt;
        t->alt_active = 1;
        if (clear) {
            Cell fill = blank_cell(t);
            for (int y = 0; y < t->rows; y++) { line_clear(t->alt[y], 0, t->cols, &fill); t->alt[y]->flags = 0; }
        }
    } else {
        if (clear) {
            for (int y = 0; y < t->rows; y++) { line_clear(t->alt[y], 0, t->cols, &empty_cell); t->alt[y]->flags = 0; }
        }
        t->screen = t->pri;
        t->alt_active = 0;
        image_clear(t, IMG_CLEAR_ALT);
    }
    t->scroll_off = 0;
    t->cleared = 1;
    t->dirty = 1;
}

static int dec_mode_bit(int m)
{
    switch (m) {
    case 1: return MODE_APPCURSOR;
    case 5: return MODE_REVERSE;
    case 7: return MODE_AUTOWRAP;
    case 12: return MODE_CURSOR_BLINK;
    case 25: return MODE_CURSOR_VISIBLE;
    case 66: return MODE_APPKEYPAD;
    case 1004: return MODE_FOCUS;
    case 1007: return MODE_ALT_SCROLL;
    case 1042: return MODE_URGENT_BELL;
    case 2004: return MODE_BRACKETED;
    case 2026: return MODE_SYNC;
    default: return 0;
    }
}

static void set_dec_mode(Term *t, int m, int on)
{
    int bit = dec_mode_bit(m);
    if (bit) {
        if (on) t->modes |= (uint32_t)bit;
        else t->modes &= ~(uint32_t)bit;
        if (bit == MODE_SYNC && on) t->sync_start = t->now ? t->now() : now_ms();
        t->dirty = 1;
        return;
    }
    switch (m) {
    case 3: break;
    case 6:
        t->cur.origin = on;
        set_cursor(t, 0, on ? t->top : 0);
        break;
    case 9: case 1000: case 1002: case 1003:
        t->mouse_mode = on ? m : MOUSE_NONE;
        break;
    case 1005: case 1006: case 1015:
        t->mouse_enc = on ? m : MOUSE_ENC_DEFAULT;
        break;
    case 47: switch_alt(t, on, 0); break;
    case 1047: switch_alt(t, on, !on); break;
    case 1048: if (on) save_cursor(t); else restore_cursor(t); break;
    case 1049:
        if (on) {
            save_cursor(t);
            switch_alt(t, 1, 1);
        } else {
            switch_alt(t, 0, 0);
            restore_cursor(t);
        }
        break;
    default: break;
    }
}

static int query_dec_mode(Term *t, int m)
{
    int bit = dec_mode_bit(m);
    if (bit) return (t->modes & (uint32_t)bit) ? 1 : 2;
    switch (m) {
    case 6: return t->cur.origin ? 1 : 2;
    case 9: case 1000: case 1002: case 1003: return t->mouse_mode == m ? 1 : 2;
    case 1005: case 1006: case 1015: return t->mouse_enc == m ? 1 : 2;
    case 47: case 1047: case 1049: return t->alt_active ? 1 : 2;
    case 1048: return 2;
    case 3: return 4;
    default: return 0;
    }
}

static void report_window(Term *t, int op)
{
    switch (op) {
    case 14: respondf(t, "\033[4;%d;%dt", t->rows * t->cell_h, t->cols * t->cell_w); break;
    case 16: respondf(t, "\033[6;%d;%dt", t->cell_h, t->cell_w); break;
    case 18: respondf(t, "\033[8;%d;%dt", t->rows, t->cols); break;
    default: break;
    }
}

void term_vt_csi(Term *t, char priv, const int *p, int n, uint32_t sub, const char *inter,
                 int ninter, char final)
{
#define P(i, d) vt_param(p, n, i, d)
    char im = ninter ? inter[0] : 0;
    Cursor *cur = &t->cur;

    if (priv == '?') {
        if (im == '$' && final == 'p') {
            int m = P(0, 0);
            respondf(t, "\033[?%d;%d$y", m, query_dec_mode(t, m));
            return;
        }
        if (final == 'h' || final == 'l') {
            for (int i = 0; i < MAX(n, 1); i++) set_dec_mode(t, i < n ? p[i] : 0, final == 'h');
            return;
        }
        if (final == 'J') { erase_display(t, P(0, 0) == 3 ? 3 : (n ? p[0] : 0)); return; }
        if (final == 'K') { erase_line(t, n ? p[0] : 0); return; }
        if (final == 'n' && P(0, 0) == 6) {
            respondf(t, "\033[?%d;%dR", cur->y + 1 - (cur->origin ? t->top : 0), cur->x + 1);
            return;
        }
        if (final == 'u') { respondf(t, "\033[?%du", term_kkbd_flags(t)); return; }
        if (final == 'S') {
            int item = P(0, 0);
            if (item == 1) respondf(t, "\033[?1;0;256S");
            else if (item == 2) respondf(t, "\033[?2;0;%d;%dS", MIN(IMAGE_MAXDIM, t->cols * MAX(t->cell_w, 1)), MIN(IMAGE_MAXDIM, t->rows * MAX(t->cell_h, 1)));
            else respondf(t, "\033[?%d;1;0S", item);
            return;
        }
        return;
    }
    if (priv == '>' && final == 'u') {
        int sc = t->alt_active;
        if (t->kkbd_sp[sc] == 16) {
            memmove(t->kkbd[sc], t->kkbd[sc] + 1, 15);
            t->kkbd_sp[sc]--;
        }
        t->kkbd[sc][t->kkbd_sp[sc]++] = (uint8_t)(P(0, 0) & 31);
        return;
    }
    if (priv == '<' && final == 'u') {
        int sc = t->alt_active;
        t->kkbd_sp[sc] = MAX(0, t->kkbd_sp[sc] - P(0, 1));
        return;
    }
    if (priv == '=' && final == 'u') {
        int sc = t->alt_active;
        int fl = (n ? p[0] : 0) & 31, mode = P(1, 1);
        if (t->kkbd_sp[sc] == 0) t->kkbd[sc][t->kkbd_sp[sc]++] = 0;
        uint8_t *top = &t->kkbd[sc][t->kkbd_sp[sc] - 1];
        if (mode == 1) *top = (uint8_t)fl;
        else if (mode == 2) *top |= (uint8_t)fl;
        else if (mode == 3) *top &= (uint8_t)~fl;
        return;
    }
    if (priv == '>') {
        if (final == 'c') { RESPOND_LIT(t, "\033[>1;10;0c"); return; }
        if (final == 'q') { RESPOND_LIT(t, "\033P>|lwterm 0.1.0\033\\"); return; }
        return;
    }
    if (priv) return;

    if (im == ' ' && final == 'q') { t->cursor_style = P(0, 0) <= 6 ? (n ? p[0] : 0) : 0; t->dirty = 1; return; }
    if (im == '!' && final == 'p') { soft_reset(t); t->dirty = 1; return; }
    if (im == '$' && final == 'p') {
        int m = P(0, 0), st = 0;
        if (m == 4) st = (t->modes & MODE_INSERT) ? 1 : 2;
        else if (m == 20) st = (t->modes & MODE_LNM) ? 1 : 2;
        respondf(t, "\033[%d;%d$y", m, st);
        return;
    }
    if (im) return;

    switch (final) {
    case '@': insert_chars(t, P(0, 1)); break;
    case 'A': set_cursor(t, cur->x, MAX(cur->y - P(0, 1), cur->y >= t->top ? t->top : 0)); break;
    case 'B': case 'e': set_cursor(t, cur->x, MIN(cur->y + P(0, 1), cur->y <= t->bot ? t->bot : t->rows - 1)); break;
    case 'C': case 'a': set_cursor(t, cur->x + P(0, 1), cur->y); break;
    case 'D': set_cursor(t, cur->x - P(0, 1), cur->y); break;
    case 'E': set_cursor(t, 0, MIN(cur->y + P(0, 1), cur->y <= t->bot ? t->bot : t->rows - 1)); break;
    case 'F': set_cursor(t, 0, MAX(cur->y - P(0, 1), cur->y >= t->top ? t->top : 0)); break;
    case 'G': case '`': set_cursor(t, P(0, 1) - 1, cur->y); break;
    case 'H': case 'f':
        set_cursor(t, P(1, 1) - 1, P(0, 1) - 1 + (cur->origin ? t->top : 0));
        break;
    case 'I': tab_forward(t, P(0, 1)); break;
    case 'J': erase_display(t, n ? p[0] : 0); break;
    case 'K': erase_line(t, n ? p[0] : 0); break;
    case 'L':
        if (cur->y >= t->top && cur->y <= t->bot) { scroll_down(t, cur->y, t->bot, P(0, 1)); cur->x = 0; cur->wrapnext = 0; }
        break;
    case 'M':
        if (cur->y >= t->top && cur->y <= t->bot) { scroll_up(t, cur->y, t->bot, P(0, 1), 0); cur->x = 0; cur->wrapnext = 0; }
        break;
    case 'P': delete_chars(t, P(0, 1)); break;
    case 'S': scroll_up(t, t->top, t->bot, P(0, 1), 0); break;
    case 'T': scroll_down(t, t->top, t->bot, P(0, 1)); break;
    case 'X': erase_chars(t, P(0, 1)); break;
    case 'Z': tab_backward(t, P(0, 1)); break;
    case 'b': {
        int k = MIN(P(0, 1), 65535);
        if (t->last_char) for (int i = 0; i < k; i++) term_vt_print(t, t->last_char);
        break;
    }
    case 'c': if (P(0, 0) == 0) RESPOND_LIT(t, "\033[?62;4;22c"); break;
    case 'd': set_cursor(t, cur->x, P(0, 1) - 1 + (cur->origin ? t->top : 0)); break;
    case 'g':
        if (P(0, 0) == 0) t->tabs[cur->x] = 0;
        else if (P(0, 0) == 3) memset(t->tabs, 0, (size_t)t->cols);
        break;
    case 'h': case 'l':
        for (int i = 0; i < n; i++) {
            uint32_t bit = p[i] == 4 ? MODE_INSERT : p[i] == 20 ? MODE_LNM : 0;
            if (final == 'h') t->modes |= bit; else t->modes &= ~bit;
        }
        break;
    case 'm': sgr(t, p, n, sub); break;
    case 'n':
        if (P(0, 0) == 5) RESPOND_LIT(t, "\033[0n");
        else if (P(0, 0) == 6)
            respondf(t, "\033[%d;%dR", cur->y + 1 - (cur->origin ? t->top : 0), cur->x + 1);
        break;
    case 'r': {
        int top = P(0, 1) - 1, bot = P(1, t->rows) - 1;
        bot = MIN(bot, t->rows - 1);
        if (top < bot) {
            t->top = top;
            t->bot = bot;
            set_cursor(t, 0, cur->origin ? top : 0);
        }
        break;
    }
    case 's': save_cursor(t); break;
    case 't': report_window(t, P(0, 0)); break;
    case 'u': restore_cursor(t); break;
    default: break;
    }
    t->dirty = 1;
#undef P
}

static const char b64chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static char *b64_decode(const char *s, size_t *outlen)
{
    size_t n = strlen(s);
    char *out = xmalloc(n * 3 / 4 + 4);
    size_t o = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        const char *q = strchr(b64chars, s[i]);
        if (!q || !s[i]) {
            if (s[i] == '=') break;
            continue;
        }
        acc = (acc << 6) | (uint32_t)(q - b64chars);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (char)((acc >> bits) & 0xFF);
        }
    }
    out[o] = 0;
    *outlen = o;
    return out;
}

static void b64_encode(Buf *b, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)(uint8_t)s[i] << 16;
        if (i + 1 < n) v |= (uint32_t)(uint8_t)s[i + 1] << 8;
        if (i + 2 < n) v |= (uint8_t)s[i + 2];
        char q[4] = {b64chars[(v >> 18) & 63], b64chars[(v >> 12) & 63],
                     i + 1 < n ? b64chars[(v >> 6) & 63] : '=', i + 2 < n ? b64chars[v & 63] : '='};
        buf_push(b, q, 4);
    }
}

static void color_reply(Term *t, const char *prefix, uint32_t c, int bel)
{
    unsigned r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
    respondf(t, "\033]%srgb:%02x%02x/%02x%02x/%02x%02x%s", prefix, r, r, g, g, b, b, bel ? "\a" : "\033\\");
}

static uint16_t intern_link(Term *t, const char *uri)
{
    if (!uri || !*uri) return 0;
    for (int i = t->nlinks - 1; i >= 0 && i >= t->nlinks - 32; i--)
        if (!strcmp(t->links[i], uri)) return (uint16_t)(i + 1);
    if (t->nlinks >= 65535) return 0;
    t->links = xrealloc(t->links, sizeof(char *) * (size_t)(t->nlinks + 1));
    t->links[t->nlinks++] = xstrdup(uri);
    return (uint16_t)t->nlinks;
}

void term_vt_osc(Term *t, char *s, size_t len, int bel)
{
    (void)len;
    char *semi = strchr(s, ';');
    int cmd = atoi(s);
    char *arg = semi ? semi + 1 : s + strlen(s);

    switch (cmd) {
    case 0: case 2:
        free(t->title);
        t->title = xstrdup(arg);
        t->title_dirty = 1;
        break;
    case 4: {
        char *save = NULL;
        char *tok = strtok_r(arg, ";", &save);
        while (tok) {
            int idx = atoi(tok);
            char *spec = strtok_r(NULL, ";", &save);
            if (!spec) break;
            if (idx >= 0 && idx < 256) {
                if (!strcmp(spec, "?")) {
                    char pre[16];
                    snprintf(pre, sizeof pre, "4;%d;", idx);
                    color_reply(t, pre, t->colors[idx], bel);
                } else {
                    uint32_t c;
                    if (parse_color(spec, &c)) t->colors[idx] = c;
                }
            }
            tok = strtok_r(NULL, ";", &save);
        }
        t->dirty = 1;
        break;
    }
    case 10: case 11: case 12: {
        int which = cmd - 10;
        char *save = NULL;
        for (char *tok = strtok_r(arg, ";", &save); tok && which < 3; tok = strtok_r(NULL, ";", &save), which++) {
            int slot = COL_FG + which;
            if (!strcmp(tok, "?")) {
                char pre[16];
                snprintf(pre, sizeof pre, "%d;", 10 + which);
                uint32_t c = t->colors[slot];
                if (c == COLOR_UNSET) c = t->colors[COL_FG];
                color_reply(t, pre, c, bel);
            } else {
                uint32_t c;
                if (parse_color(tok, &c)) t->colors[slot] = c;
            }
        }
        t->dirty = 1;
        break;
    }
    case 104:
        if (!*arg) memcpy(t->colors, t->def_colors, sizeof(uint32_t) * 256);
        else {
            char *save = NULL;
            for (char *tok = strtok_r(arg, ";", &save); tok; tok = strtok_r(NULL, ";", &save)) {
                int i = atoi(tok);
                if (i >= 0 && i < 256) t->colors[i] = t->def_colors[i];
            }
        }
        t->dirty = 1;
        break;
    case 110: t->colors[COL_FG] = t->def_colors[COL_FG]; t->dirty = 1; break;
    case 111: t->colors[COL_BG] = t->def_colors[COL_BG]; t->dirty = 1; break;
    case 112: t->colors[COL_CURSOR] = t->def_colors[COL_CURSOR]; t->dirty = 1; break;
    case 7:
        free(t->cwd);
        t->cwd = xstrdup(arg);
        break;
    case 8: {
        char *uri = strchr(arg, ';');
        t->cur_link = uri ? intern_link(t, uri + 1) : 0;
        break;
    }
    case 52: {
        char *data = strchr(arg, ';');
        if (!data || t->osc52 == 0) break;
        *data++ = 0;
        int primary = strchr(arg, 'p') || strchr(arg, 's');
        if (!strcmp(data, "?")) {
            if (t->osc52 < 2 || !t->clipboard_get) break;
            char *txt = t->clipboard_get(t->ud, primary);
            Buf b = {0};
            buf_pushs(&b, "\033]52;");
            buf_pushs(&b, primary ? "p" : "c");
            buf_pushs(&b, ";");
            if (txt) b64_encode(&b, txt, strlen(txt));
            buf_pushs(&b, bel ? "\a" : "\033\\");
            respond(t, b.data, b.len);
            buf_free(&b);
            free(txt);
        } else if (t->clipboard_set) {
            size_t n;
            char *txt = b64_decode(data, &n);
            t->clipboard_set(t->ud, primary, txt);
            free(txt);
        }
        break;
    }
    case 133:
        if (arg[0] == 'A') t->screen[t->cur.y]->flags |= LINE_PROMPT;
        break;
    default:
        break;
    }
}

static int hexnib(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void xtgettcap(Term *t, const char *data)
{
    const char *s = data;
    while (*s) {
        const char *e = strchr(s, ';');
        if (!e) e = s + strlen(s);
        char name[64];
        size_t k = 0;
        for (const char *q = s; q + 1 < e && k + 1 < sizeof name; q += 2) {
            int hi = hexnib(q[0]), lo = hexnib(q[1]);
            if (hi < 0 || lo < 0) break;
            name[k++] = (char)(hi * 16 + lo);
        }
        name[k] = 0;
        const char *val = NULL;
        if (!strcmp(name, "TN") || !strcmp(name, "name")) val = "xterm-256color";
        else if (!strcmp(name, "Co") || !strcmp(name, "colors")) val = "256";
        else if (!strcmp(name, "RGB")) val = "8/8/8";
        if (val) {
            Buf b = {0};
            buf_pushs(&b, "\033P1+r");
            buf_push(&b, s, (size_t)(e - s));
            buf_pushs(&b, "=");
            for (const char *v = val; *v; v++) {
                char hx[3];
                snprintf(hx, sizeof hx, "%02X", (unsigned char)*v);
                buf_push(&b, hx, 2);
            }
            buf_pushs(&b, "\033\\");
            respond(t, b.data, b.len);
            buf_free(&b);
        } else {
            RESPOND_LIT(t, "\033P0+r\033\\");
        }
        s = *e ? e + 1 : e;
    }
}

void term_vt_dcs(Term *t, char priv, const int *params, int n, const char *inter, int ninter,
                 char final, const char *data, size_t len)
{
    (void)priv;
    if (ninter == 0 && final == 'q') {
        image_sixel(t, params, n, data, len);
        t->dirty = 1;
        return;
    }
    if (ninter == 1 && inter[0] == '$' && final == 'q') {
        if (!strcmp(data, "r")) respondf(t, "\033P1$r%d;%dr\033\\", t->top + 1, t->bot + 1);
        else if (!strcmp(data, " q")) respondf(t, "\033P1$r%d q\033\\", t->cursor_style);
        else if (!strcmp(data, "m")) RESPOND_LIT(t, "\033P1$r0m\033\\");
        else RESPOND_LIT(t, "\033P0$r\033\\");
    } else if (ninter == 1 && inter[0] == '+' && final == 'q') {
        xtgettcap(t, data);
    }
}
