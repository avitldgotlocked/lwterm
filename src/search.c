#include "search.h"
#include "util.h"

#include <string.h>
#include <wctype.h>

static int smart_case_sensitive(const Search *s)
{
    for (int i = 0; i < s->qlen; i++)
        if (iswupper((wint_t)s->q[i])) return 1;
    return 0;
}

static uint32_t fold(uint32_t c, int cs) { return cs ? c : (uint32_t)towlower((wint_t)c); }

typedef void (*MatchFn)(void *ud, int x0, int x1);

static int line_matches(const Search *s, Term *t, const Line *l, MatchFn fn, void *ud)
{
    if (!l || s->qlen == 0) return 0;
    int cols = MIN(l->len, t->cols);
    uint32_t cps[1024];
    int xs[1024];
    int n = 0;
    for (int x = 0; x < cols && n < 1024; x++) {
        const Cell *c = &l->c[x];
        if (c->attr & ATTR_WIDE_SPACER) continue;
        cps[n] = c->ch ? term_base_char(t, c->ch) : ' ';
        xs[n++] = x;
    }
    int cs = smart_case_sensitive(s);
    int found = 0;
    for (int i = 0; i + s->qlen <= n; i++) {
        int k = 0;
        while (k < s->qlen && fold(cps[i + k], cs) == fold(s->q[k], cs)) k++;
        if (k == s->qlen) {
            int last = xs[i + k - 1];
            if (l->c[last].attr & ATTR_WIDE) last++;
            fn(ud, xs[i], last);
            found++;
        }
    }
    return found;
}

void search_open(Search *s, Term *t, int dir)
{
    memset(s, 0, sizeof *s);
    s->active = 1;
    s->dir = dir;
    s->origin_line = term_view_to_abs(t, dir < 0 ? t->rows - 1 : 0);
    s->origin_x = dir < 0 ? t->cols : -1;
}

void search_close(Search *s) { s->active = 0; s->has_match = 0; }

typedef struct {
    int     dir;
    int64_t line;
    int     after_x;
    int     on_start;
    int     best_x0, best_x1, found;
} FindCtx;

static void collect(void *ud, int x0, int x1)
{
    FindCtx *f = ud;
    if (f->on_start) {
        if (f->dir > 0 && x0 <= f->after_x) return;
        if (f->dir < 0 && x0 >= f->after_x) return;
    }
    if (!f->found || (f->dir < 0 && x0 > f->best_x0)) {
        f->best_x0 = x0;
        f->best_x1 = x1;
        f->found = 1;
    }
}

static int find_from(Search *s, Term *t, int64_t line, int x, int dir)
{
    int64_t first = term_abs_first(t), last = term_abs_last(t);
    int64_t total = last - first + 1;
    if (line < first) line = first;
    if (line > last) line = last;
    for (int64_t i = 0; i <= total; i++) {
        int64_t ln = line + dir * i;
        if (ln < first) ln += total;
        if (ln > last) ln -= total;
        FindCtx f = {.dir = dir, .line = ln, .after_x = x, .on_start = i == 0};
        line_matches(s, t, term_abs_line(t, ln), collect, &f);
        if (f.found) {
            s->has_match = 1;
            s->match_line = ln;
            s->match_x = f.best_x0;
            s->match_end_x = f.best_x1;
            return 1;
        }
    }
    s->has_match = 0;
    return 0;
}

static void research(Search *s, Term *t)
{
    if (s->qlen == 0) { s->has_match = 0; return; }
    find_from(s, t, s->origin_line, s->origin_x, s->dir);
}

void search_input(Search *s, Term *t, const char *u)
{
    const unsigned char *p = (const unsigned char *)u;
    while (*p && s->qlen < SEARCH_MAX) {
        uint32_t cp;
        int n;
        if (*p < 0x80) { cp = *p; n = 1; }
        else if ((*p & 0xE0) == 0xC0) { cp = *p & 0x1F; n = 2; }
        else if ((*p & 0xF0) == 0xE0) { cp = *p & 0x0F; n = 3; }
        else { cp = *p & 0x07; n = 4; }
        for (int i = 1; i < n && p[i]; i++) cp = (cp << 6) | (p[i] & 0x3F);
        p += n;
        if (cp >= 0x20) s->q[s->qlen++] = cp;
    }
    research(s, t);
}

void search_backspace(Search *s, Term *t)
{
    if (s->qlen > 0) s->qlen--;
    research(s, t);
}

int search_next(Search *s, Term *t, int dir)
{
    if (s->qlen == 0) return 0;
    if (!s->has_match) return find_from(s, t, s->origin_line, s->origin_x, dir);
    return find_from(s, t, s->match_line, s->match_x, dir);
}

typedef struct {
    uint8_t *flags;
    int      focus_x;
    int      cols;
} MarkCtx;

static void mark(void *ud, int x0, int x1)
{
    MarkCtx *m = ud;
    uint8_t v = x0 == m->focus_x ? 2 : 1;
    for (int x = x0; x <= x1 && x < m->cols; x++) m->flags[x] = v;
}

void search_mark_line(const Search *s, Term *t, int64_t abs, uint8_t *flags)
{
    if (!s->active || s->qlen == 0) return;
    MarkCtx m = {flags, (s->has_match && s->match_line == abs) ? s->match_x : -1, t->cols};
    line_matches(s, t, term_abs_line(t, abs), mark, &m);
}

void search_text(const Search *s, char *out, size_t cap)
{
    size_t o = 0;
    for (int i = 0; i < s->qlen && o + 5 < cap; i++) o += (size_t)utf8_encode(s->q[i], out + o);
    out[o] = 0;
}
