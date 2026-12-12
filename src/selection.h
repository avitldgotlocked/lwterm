#ifndef LW_SELECTION_H
#define LW_SELECTION_H

#include <stdint.h>
#include "term.h"

enum { SEL_CHAR, SEL_WORD, SEL_LINE };

typedef struct {
    int64_t line;
    int     x;
} Pos;

typedef struct {
    int  active;
    int  mode;
    int  block;
    Pos  anchor, head;
    Pos  start, end;
    const char *word_sep;
} Selection;

void  sel_start(Selection *s, Term *t, Pos p, int mode, int block);
void  sel_update(Selection *s, Term *t, Pos p);
void  sel_clear(Selection *s);
int   sel_contains(const Selection *s, int64_t line, int x);
int   sel_empty(const Selection *s);
char *sel_text(const Selection *s, Term *t);
char *text_range(Term *t, Pos a, Pos b, int block);
void  word_bounds(Term *t, Pos p, const char *sep, Pos *a, Pos *b);

#endif
