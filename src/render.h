#ifndef LW_RENDER_H
#define LW_RENDER_H

#include "config.h"
#include "font.h"
#include "search.h"
#include "selection.h"
#include "term.h"

typedef struct Renderer Renderer;

typedef struct {
    Term            *t;
    const Config    *cfg;
    const Selection *sel;
    const Search    *search;
    int              focused;
    int              cursor_shape;
    int              cursor_on;
    float            bell;
    const char      *preedit;
    const char      *bar;
    int64_t          link_line;
    int              link_x0, link_x1;
    int              pad_x, pad_y;
} Frame;

Renderer *render_new(Font *font, int gles);
void      render_free(Renderer *r);
void      render_set_font(Renderer *r, Font *font);
void      render_resize(Renderer *r, int w, int h);
void      render_frame(Renderer *r, const Frame *f);

#endif
