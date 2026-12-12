#ifndef LW_SEARCH_H
#define LW_SEARCH_H

#include <stdint.h>
#include "term.h"

#define SEARCH_MAX 256

typedef struct {
    int      active;
    int      dir;
    uint32_t q[SEARCH_MAX];
    int      qlen;
    int      has_match;
    int64_t  match_line;
    int      match_x, match_end_x;
    int64_t  origin_line;
    int      origin_x;
} Search;

void search_open(Search *s, Term *t, int dir);
void search_close(Search *s);
void search_input(Search *s, Term *t, const char *utf8);
void search_backspace(Search *s, Term *t);
int  search_next(Search *s, Term *t, int dir);
void search_mark_line(const Search *s, Term *t, int64_t abs, uint8_t *flags);
void search_text(const Search *s, char *out, size_t cap);

#endif
