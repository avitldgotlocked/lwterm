#include "selection.h"
#include "util.h"

#include <stdlib.h>
#include <string.h>

static int pos_cmp(Pos a, Pos b)
{
    if (a.line != b.line) return a.line < b.line ? -1 : 1;
    return a.x < b.x ? -1 : a.x > b.x;
}

static uint32_t cell_ch(Term *t, int64_t line, int x)
{
    const Cell *c = line_cell(term_abs_line(t, line), x);
    return c->ch ? term_base_char(t, c->ch) : ' ';
}

static int is_sep(uint32_t ch, const char *sep)
{
    if (ch == ' ' || ch == 0) return 1;
    if (!sep) return 0;
    char enc[4];
    int n = utf8_encode(ch, enc);
    for (const char *p = sep; *p;) {
        int k = 1;
        unsigned char c = (unsigned char)*p;
        if (c >= 0xF0) k = 4; else if (c >= 0xE0) k = 3; else if (c >= 0xC0) k = 2;
        if (k == n && !memcmp(p, enc, (size_t)n)) return 1;
        p += k;
    }
    return 0;
}

static int line_wrapped(Term *t, int64_t line)
{
    Line *l = term_abs_line(t, line);
    return l && (l->flags & LINE_WRAPPED);
}

void word_bounds(Term *t, Pos p, const char *sep, Pos *a, Pos *b)
{
    int cols = t->cols;
    uint32_t ch = cell_ch(t, p.line, p.x);
    int sepcls = is_sep(ch, sep);
    *a = *b = p;
    for (;;) {
        Pos q = *a;
        if (q.x > 0) q.x--;
        else if (line_wrapped(t, q.line - 1) && q.line - 1 >= term_abs_first(t)) { q.line--; q.x = cols - 1; }
        else break;
        uint32_t c = cell_ch(t, q.line, q.x);
        const Cell *cell = line_cell(term_abs_line(t, q.line), q.x);
        if (cell->attr & ATTR_WIDE_SPACER) { *a = q; continue; }
        if (is_sep(c, sep) != sepcls || (sepcls && c != ch)) break;
        *a = q;
    }
    for (;;) {
        Pos q = *b;
        if (q.x < cols - 1) q.x++;
        else if (line_wrapped(t, q.line) && q.line + 1 <= term_abs_last(t)) { q.line++; q.x = 0; }
        else break;
        const Cell *cell = line_cell(term_abs_line(t, q.line), q.x);
        if (cell->attr & ATTR_WIDE_SPACER) { *b = q; continue; }
        uint32_t c = cell_ch(t, q.line, q.x);
        if (is_sep(c, sep) != sepcls || (sepcls && c != ch)) break;
        *b = q;
    }
}

static void normalise(Selection *s, Term *t)
{
    Pos a = s->anchor, b = s->head;
    if (pos_cmp(a, b) > 0) { Pos tmp = a; a = b; b = tmp; }
    if (s->block) {
        int x0 = MIN(s->anchor.x, s->head.x), x1 = MAX(s->anchor.x, s->head.x);
        s->start = (Pos){a.line, x0};
        s->end = (Pos){b.line, x1};
        return;
    }
    if (s->mode == SEL_WORD) {
        Pos w0, w1;
        word_bounds(t, a, s->word_sep, &w0, &w1);
        a = w0;
        word_bounds(t, b, s->word_sep, &w0, &w1);
        b = w1;
    } else if (s->mode == SEL_LINE) {
        while (line_wrapped(t, a.line - 1) && a.line - 1 >= term_abs_first(t)) a.line--;
        while (line_wrapped(t, b.line) && b.line < term_abs_last(t)) b.line++;
        a.x = 0;
        b.x = t->cols - 1;
    }
    const Cell *ca = line_cell(term_abs_line(t, a.line), a.x);
    if ((ca->attr & ATTR_WIDE_SPACER) && a.x > 0) a.x--;
    const Cell *cb = line_cell(term_abs_line(t, b.line), b.x);
    if ((cb->attr & ATTR_WIDE) && b.x < t->cols - 1) b.x++;
    s->start = a;
    s->end = b;
}

void sel_start(Selection *s, Term *t, Pos p, int mode, int block)
{
    s->active = 1;
    s->mode = mode;
    s->block = block;
    s->anchor = s->head = p;
    normalise(s, t);
}

void sel_update(Selection *s, Term *t, Pos p)
{
    if (!s->active) return;
    s->head = p;
    normalise(s, t);
}

void sel_clear(Selection *s) { s->active = 0; }

int sel_empty(const Selection *s)
{
    return !s->active || (s->mode == SEL_CHAR && !s->block && s->anchor.line == s->head.line && s->anchor.x == s->head.x);
}

int sel_contains(const Selection *s, int64_t line, int x)
{
    if (!s->active || sel_empty(s)) return 0;
    if (line < s->start.line || line > s->end.line) return 0;
    if (s->block) return x >= s->start.x && x <= s->end.x;
    if (line == s->start.line && x < s->start.x) return 0;
    if (line == s->end.line && x > s->end.x) return 0;
    return 1;
}

char *text_range(Term *t, Pos a, Pos b, int block)
{
    Buf out = {0};
    int64_t first = term_abs_first(t);
    if (a.line < first) { a.line = first; if (!block) a.x = 0; }
    for (int64_t ln = a.line; ln <= b.line; ln++) {
        Line *l = term_abs_line(t, ln);
        int x0 = (block || ln == a.line) ? a.x : 0;
        int x1 = (block || ln == b.line) ? b.x : t->cols - 1;
        int last = -1;
        for (int x = x0; x <= x1; x++) {
            const Cell *c = line_cell(l, x);
            if (c->ch && c->ch != ' ') last = x;
        }
        for (int x = x0; x <= last; x++) {
            const Cell *c = line_cell(l, x);
            if (c->attr & ATTR_WIDE_SPACER) continue;
            uint32_t sp = ' ';
            const uint32_t *cps = &sp;
            int k = c->ch ? term_cell_cps(t, &c->ch, &cps) : 1;
            for (int j = 0; j < k; j++) {
                char enc[4];
                int n = utf8_encode(cps[j], enc);
                buf_push(&out, enc, (size_t)n);
            }
        }
        int soft = !block && l && (l->flags & LINE_WRAPPED) && x1 >= t->cols - 1;
        if (ln != b.line && !soft) buf_push(&out, "\n", 1);
    }
    buf_push(&out, "", 1);
    return out.data;
}

char *sel_text(const Selection *s, Term *t)
{
    if (!s->active || sel_empty(s)) return NULL;
    return text_range(t, s->start, s->end, s->block);
}
