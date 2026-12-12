#ifndef LW_FONT_H
#define LW_FONT_H

#include <stdint.h>

enum { STYLE_REGULAR = 0, STYLE_BOLD = 1, STYLE_ITALIC = 2, STYLE_BOLD_ITALIC = 3 };

typedef struct {
    const char *family;
    const char *style_family[4];
    const char *style_name[4];
    float       size;
    float       dpi;
    int         offset_x, offset_y;
    int         glyph_offset_x, glyph_offset_y;
    int         hinting;
} FontSpec;

typedef struct {
    int      w, h;
    int      left, top;
    int      colored;
    uint8_t *rgba;
} FontBitmap;

typedef struct Font Font;

Font *font_new(const FontSpec *spec);
void  font_free(Font *f);
int   font_cell_w(const Font *f);
int   font_cell_h(const Font *f);
int   font_baseline(const Font *f);
int   font_ul_pos(const Font *f);
int   font_ul_thickness(const Font *f);
int   font_strike_pos(const Font *f);
typedef struct {
    uint32_t gid;
    int      face;
    int      cluster;
    int      x, y;
} ShapedGlyph;

int   font_shape(Font *f, int style, int face, const uint32_t *cps, const int *clusters, int n, int liga,
                 ShapedGlyph *out, int max);
int   font_fallback_face(Font *f, uint32_t cp, int cells);
int   font_render_glyph(Font *f, int face, uint32_t gid, int style, int cells, FontBitmap *out);

int   font_render(Font *f, uint32_t cp, int style, int cells, FontBitmap *out);

#endif
