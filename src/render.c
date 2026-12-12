#include "render.h"
#include "boxdraw.h"
#include "gl.h"
#include "util.h"

#include <stdlib.h>
#include <string.h>

#define ATLAS_MAX   4096
#define CACHE_SIZE  8192
#define KEY_SPRITE  0x110000u

typedef struct {
    float    rect[4];
    float    uv[4];
    uint32_t color;
    float    kind;
} Inst;

typedef struct {
    uint64_t key;
    uint8_t  used, colored;
    int16_t  x, y, w, h;
    int16_t  left, top;
} GlyphEntry;

typedef struct {
    Inst  *v;
    size_t n, cap;
} InstBuf;

#define SHAPE_CACHE 2048
#define MAX_RUN     512

typedef struct {
    uint64_t     hash;
    int          n, ng, style, face, liga;
    uint32_t    *cps;
    int         *cl;
    ShapedGlyph *g;
} ShapeEntry;

struct Renderer {
    Font      *font;
    int        cw, ch, baseline;
    int        width, height;

    GLuint     prog, vao, vbo, tex;
    GLint      u_viewport, u_atlas, u_tex;
    size_t     vbo_cap;

    int        atlas_size;
    int        ax, ay, arow;
    GlyphEntry cache[CACHE_SIZE];
    int        cache_count;
    int        atlas_reset;

    InstBuf    bg, fg, ov, im;
    ShapeEntry shape[SHAPE_CACHE];
    struct ImgTex { uint32_t serial; GLuint tex; int w, h; } *tex_cache;
    int        ntex;
    uint8_t   *tmp;
    size_t     tmp_cap;
};

static const char *vs_src =
    "layout(location=0) in vec4 a_rect;\n"
    "layout(location=1) in vec4 a_uv;\n"
    "layout(location=2) in vec4 a_color;\n"
    "layout(location=3) in float a_kind;\n"
    "uniform vec2 u_viewport;\n"
    "uniform vec2 u_atlas;\n"
    "out vec2 v_uv;\n"
    "out vec4 v_color;\n"
    "flat out int v_kind;\n"
    "void main() {\n"
    "    vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
    "    vec2 p = a_rect.xy + corner * a_rect.zw;\n"
    "    gl_Position = vec4(p.x / u_viewport.x * 2.0 - 1.0, 1.0 - p.y / u_viewport.y * 2.0, 0.0, 1.0);\n"
    "    v_uv = (a_uv.xy + corner * a_uv.zw) / u_atlas;\n"
    "    v_color = a_color;\n"
    "    v_kind = int(a_kind + 0.5);\n"
    "}\n";

static const char *fs_src =
    "in vec2 v_uv;\n"
    "in vec4 v_color;\n"
    "flat in int v_kind;\n"
    "uniform sampler2D u_tex;\n"
    "out vec4 o_color;\n"
    "void main() {\n"
    "    if (v_kind == 0) {\n"
    "        o_color = vec4(v_color.rgb * v_color.a, v_color.a);\n"
    "    } else if (v_kind == 1) {\n"
    "        float a = texture(u_tex, v_uv).a * v_color.a;\n"
    "        o_color = vec4(v_color.rgb * a, a);\n"
    "    } else {\n"
    "        o_color = texture(u_tex, v_uv) * v_color.a;\n"
    "    }\n"
    "}\n";

static GLuint compile(GLenum type, const char *src, int gles)
{
    GLuint s = glCreateShader(type);
    const char *hdr = gles ? "#version 300 es\nprecision highp float;\nprecision highp int;\n" : "#version 330 core\n";
    const char *srcs[2] = {hdr, src};
    glShaderSource(s, 2, srcs, NULL);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        lw_die("shader compile failed: %s", log);
    }
    return s;
}

static void atlas_clear(Renderer *r)
{
    memset(r->cache, 0, sizeof r->cache);
    r->cache_count = 0;
    r->ax = r->ay = 1;
    r->arow = 0;
    size_t n = (size_t)r->atlas_size * (size_t)r->atlas_size * 4;
    uint8_t *z = xcalloc(n, 1);
    glBindTexture(GL_TEXTURE_2D, r->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, r->atlas_size, r->atlas_size, 0, GL_RGBA, GL_UNSIGNED_BYTE, z);
    free(z);
}

static int atlas_alloc(Renderer *r, int w, int h, int *x, int *y)
{
    if (w + 2 > r->atlas_size || h + 2 > r->atlas_size) return 0;
    if (r->ax + w + 1 > r->atlas_size) {
        r->ax = 1;
        r->ay += r->arow + 1;
        r->arow = 0;
    }
    if (r->ay + h + 1 > r->atlas_size) return 0;
    *x = r->ax;
    *y = r->ay;
    r->ax += w + 1;
    r->arow = MAX(r->arow, h);
    return 1;
}

static uint8_t *tmpbuf(Renderer *r, size_t n)
{
    if (n > r->tmp_cap) {
        r->tmp = xrealloc(r->tmp, n);
        r->tmp_cap = n;
    }
    return r->tmp;
}

static GlyphEntry *cache_slot(Renderer *r, uint64_t key)
{
    uint64_t x = key * 0x9E3779B97F4A7C15ull;
    uint32_t h = (uint32_t)(x >> 40) & (CACHE_SIZE - 1);
    for (;;) {
        GlyphEntry *e = &r->cache[h];
        if (!e->used || e->key == key) return e;
        h = (h + 1) & (CACHE_SIZE - 1);
    }
}

static GlyphEntry *store(Renderer *r, uint64_t key, const uint8_t *rgba, int w, int h, int left, int top, int colored)
{
    if (r->cache_count >= CACHE_SIZE * 3 / 4) { atlas_clear(r); r->atlas_reset = 1; }
    int x = 0, y = 0;
    if (w > 0 && h > 0 && !atlas_alloc(r, w, h, &x, &y)) {
        atlas_clear(r);
        r->atlas_reset = 1;
        if (!atlas_alloc(r, w, h, &x, &y)) w = h = 0;
    }
    GlyphEntry *e = cache_slot(r, key);
    e->used = 1;
    e->key = key;
    e->x = (int16_t)x;
    e->y = (int16_t)y;
    e->w = (int16_t)w;
    e->h = (int16_t)h;
    e->left = (int16_t)left;
    e->top = (int16_t)top;
    e->colored = (uint8_t)colored;
    r->cache_count++;
    if (w > 0 && h > 0) {
        glBindTexture(GL_TEXTURE_2D, r->tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    }
    return e;
}

static const uint8_t *alpha_to_rgba(Renderer *r, const uint8_t *a, int w, int h)
{
    uint8_t *o = tmpbuf(r, (size_t)w * (size_t)h * 4);
    for (int i = 0; i < w * h; i++) o[i * 4] = o[i * 4 + 1] = o[i * 4 + 2] = o[i * 4 + 3] = a[i];
    return o;
}

static GlyphEntry *get_glyph(Renderer *r, const Config *cfg, uint32_t cp, int style, int cells)
{
    uint64_t key = (cp & 0x1FFFFF) | ((uint64_t)(style & 3) << 21) | ((uint64_t)(cells == 2) << 23);
    GlyphEntry *e = cache_slot(r, key);
    if (e->used) return e;

    if (cfg->builtin_box_drawing && boxdraw_handles(cp)) {
        uint8_t *a = xmalloc((size_t)r->cw * (size_t)r->ch);
        if (boxdraw_render(cp, r->cw, r->ch, font_ul_thickness(r->font), a)) {
            const uint8_t *rgba = alpha_to_rgba(r, a, r->cw, r->ch);
            free(a);
            return store(r, key, rgba, r->cw, r->ch, 0, r->baseline, 0);
        }
        free(a);
    }
    FontBitmap bm;
    if (!font_render(r->font, cp, style, cells, &bm) || bm.w == 0)
        return store(r, key, NULL, 0, 0, 0, 0, 0);
    return store(r, key, bm.rgba, bm.w, bm.h, bm.left, bm.top, bm.colored);
}

static GlyphEntry *get_gid(Renderer *r, int face, uint32_t gid, int style, int cells)
{
    uint64_t key = (1ull << 62) | ((uint64_t)(face & 0xFF) << 40) | ((uint64_t)(style & 3) << 36) |
                   ((uint64_t)(cells == 2) << 35) | gid;
    GlyphEntry *e = cache_slot(r, key);
    if (e->used) return e;
    FontBitmap bm;
    if (!font_render_glyph(r->font, face, gid, style, cells, &bm) || bm.w == 0)
        return store(r, key, NULL, 0, 0, 0, 0, 0);
    return store(r, key, bm.rgba, bm.w, bm.h, bm.left, bm.top, bm.colored);
}

static void shape_cache_clear(Renderer *r)
{
    for (int i = 0; i < SHAPE_CACHE; i++) {
        free(r->shape[i].cps);
        free(r->shape[i].cl);
        free(r->shape[i].g);
    }
    memset(r->shape, 0, sizeof r->shape);
}

static int shape_cached(Renderer *r, int style, int face, const uint32_t *cps, const int *cl, int n, int liga,
                        const ShapedGlyph **out)
{
    uint64_t h = 1469598103934665603ull ^ (uint64_t)(style * 31 + face * 7 + liga);
    for (int i = 0; i < n; i++) {
        h = (h ^ cps[i]) * 1099511628211ull;
        h = (h ^ (uint64_t)cl[i]) * 1099511628211ull;
    }
    ShapeEntry *e = &r->shape[h & (SHAPE_CACHE - 1)];
    if (e->g && e->hash == h && e->n == n && e->style == style && e->face == face && e->liga == liga &&
        !memcmp(e->cps, cps, sizeof(uint32_t) * (size_t)n) && !memcmp(e->cl, cl, sizeof(int) * (size_t)n)) {
        *out = e->g;
        return e->ng;
    }
    ShapedGlyph tmp[MAX_RUN * 2];
    int ng = font_shape(r->font, style, face, cps, cl, n, liga, tmp, (int)ARRAY_LEN(tmp));
    free(e->cps); free(e->cl); free(e->g);
    e->hash = h; e->n = n; e->ng = ng; e->style = style; e->face = face; e->liga = liga;
    e->cps = xmalloc(sizeof(uint32_t) * (size_t)n);
    e->cl = xmalloc(sizeof(int) * (size_t)n);
    e->g = xmalloc(sizeof(ShapedGlyph) * (size_t)MAX(ng, 1));
    memcpy(e->cps, cps, sizeof(uint32_t) * (size_t)n);
    memcpy(e->cl, cl, sizeof(int) * (size_t)n);
    memcpy(e->g, tmp, sizeof(ShapedGlyph) * (size_t)ng);
    *out = e->g;
    return ng;
}

static GlyphEntry *get_sprite(Renderer *r, int style, int *sh)
{
    int t = font_ul_thickness(r->font);
    int h = MAX(3, t * 3 + 1);
    if (style == UL_SPRITE_DOTTED || style == UL_SPRITE_DASHED) h = t;
    *sh = h;
    uint64_t key = KEY_SPRITE + (uint64_t)style;
    GlyphEntry *e = cache_slot(r, key);
    if (e->used) return e;
    uint8_t *a = xmalloc((size_t)r->cw * (size_t)h);
    sprite_underline(style, r->cw, h, t, a);
    const uint8_t *rgba = alpha_to_rgba(r, a, r->cw, h);
    free(a);
    return store(r, key, rgba, r->cw, h, 0, 0, 0);
}

static void metrics(Renderer *r)
{
    r->cw = font_cell_w(r->font);
    r->ch = font_cell_h(r->font);
    r->baseline = font_baseline(r->font);
}

Renderer *render_new(Font *font, int gles)
{
    Renderer *r = xcalloc(1, sizeof *r);
    r->font = font;
    metrics(r);

    GLuint vs = compile(GL_VERTEX_SHADER, vs_src, gles), fs = compile(GL_FRAGMENT_SHADER, fs_src, gles);
    r->prog = glCreateProgram();
    glAttachShader(r->prog, vs);
    glAttachShader(r->prog, fs);
    glLinkProgram(r->prog);
    GLint ok;
    glGetProgramiv(r->prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(r->prog, sizeof log, NULL, log);
        lw_die("shader link failed: %s", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    r->u_viewport = glGetUniformLocation(r->prog, "u_viewport");
    r->u_atlas = glGetUniformLocation(r->prog, "u_atlas");
    r->u_tex = glGetUniformLocation(r->prog, "u_tex");

    glGenVertexArrays(1, &r->vao);
    glBindVertexArray(r->vao);
    glGenBuffers(1, &r->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
    r->vbo_cap = 4096;
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(r->vbo_cap * sizeof(Inst)), NULL, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), (void *)offsetof(Inst, rect));
    glVertexAttribDivisor(0, 1);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), (void *)offsetof(Inst, uv));
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Inst), (void *)offsetof(Inst, color));
    glVertexAttribDivisor(2, 1);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Inst), (void *)offsetof(Inst, kind));
    glVertexAttribDivisor(3, 1);

    GLint maxtex = 2048;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxtex);
    r->atlas_size = MIN(maxtex, ATLAS_MAX);
    if (r->atlas_size > 2048) r->atlas_size = 2048;
    glGenTextures(1, &r->tex);
    glBindTexture(GL_TEXTURE_2D, r->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    atlas_clear(r);

    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    return r;
}

void render_free(Renderer *r)
{
    if (!r) return;
    glDeleteTextures(1, &r->tex);
    glDeleteBuffers(1, &r->vbo);
    glDeleteVertexArrays(1, &r->vao);
    glDeleteProgram(r->prog);
    free(r->bg.v);
    free(r->fg.v);
    free(r->ov.v);
    free(r->im.v);
    for (int i = 0; i < r->ntex; i++) glDeleteTextures(1, &r->tex_cache[i].tex);
    free(r->tex_cache);
    shape_cache_clear(r);
    free(r->tmp);
    free(r);
}

void render_set_font(Renderer *r, Font *font)
{
    shape_cache_clear(r);
    r->font = font;
    metrics(r);
    atlas_clear(r);
}

void render_resize(Renderer *r, int w, int h)
{
    r->width = w;
    r->height = h;
    glViewport(0, 0, w, h);
}

static Inst *push(InstBuf *b)
{
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 1024;
        b->v = xrealloc(b->v, sizeof(Inst) * b->cap);
    }
    return &b->v[b->n++];
}

static uint32_t rgba(uint32_t rgb, float a)
{
    uint32_t A = (uint32_t)(CLAMP(a, 0.0f, 1.0f) * 255.0f + 0.5f);
    return ((rgb >> 16) & 0xFF) | (rgb & 0xFF00) | ((rgb & 0xFF) << 16) | (A << 24);
}

static void rect(InstBuf *b, float x, float y, float w, float h, uint32_t rgb, float a)
{
    Inst *i = push(b);
    i->rect[0] = x; i->rect[1] = y; i->rect[2] = w; i->rect[3] = h;
    memset(i->uv, 0, sizeof i->uv);
    i->color = rgba(rgb, a);
    i->kind = 0;
}

static void glyph_inst(InstBuf *b, const GlyphEntry *g, float x, float y, uint32_t rgb, float a)
{
    if (!g->w) return;
    Inst *i = push(b);
    i->rect[0] = x + g->left; i->rect[1] = y - g->top; i->rect[2] = g->w; i->rect[3] = g->h;
    i->uv[0] = g->x; i->uv[1] = g->y; i->uv[2] = g->w; i->uv[3] = g->h;
    i->color = rgba(rgb, a);
    i->kind = g->colored ? 2 : 1;
}

static void sprite_inst(InstBuf *b, const GlyphEntry *g, float x, float y, float w, uint32_t rgb)
{
    if (!g->w) return;
    Inst *i = push(b);
    i->rect[0] = x; i->rect[1] = y; i->rect[2] = w; i->rect[3] = g->h;
    i->uv[0] = g->x; i->uv[1] = g->y; i->uv[2] = g->w; i->uv[3] = g->h;
    i->color = rgba(rgb, 1);
    i->kind = 1;
}

static uint32_t mix(uint32_t a, uint32_t b, int pct_a)
{
    uint32_t out = 0;
    for (int s = 0; s < 24; s += 8) {
        int ca = (int)((a >> s) & 0xFF), cb = (int)((b >> s) & 0xFF);
        out |= (uint32_t)((ca * pct_a + cb * (100 - pct_a)) / 100) << s;
    }
    return out;
}

static int style_of(uint16_t attr)
{
    return ((attr & ATTR_BOLD) ? STYLE_BOLD : 0) | ((attr & ATTR_ITALIC) ? STYLE_ITALIC : 0);
}

static int decode_utf8(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t cp;
    int n;
    if (*p < 0x80) { cp = *p; n = 1; }
    else if ((*p & 0xE0) == 0xC0) { cp = *p & 0x1F; n = 2; }
    else if ((*p & 0xF0) == 0xE0) { cp = *p & 0x0F; n = 3; }
    else { cp = *p & 0x07; n = 4; }
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) { n = i; cp = 0xFFFD; break; }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *s += n;
    return (int)cp;
}

static void draw_text(Renderer *r, const Config *cfg, float ox, float oy, const char *s, uint32_t fg,
                      uint32_t bg, int underline, int max_cols)
{
    int col = 0;
    while (*s && col < max_cols) {
        uint32_t cp = (uint32_t)decode_utf8(&s);
        int w = lw_wcwidth(cp);
        if (w <= 0) continue;
        float x = ox + (float)(col * r->cw), y = oy;
        rect(&r->bg, x, y, (float)(w * r->cw), (float)r->ch, bg, 1);
        GlyphEntry *g = get_glyph(r, cfg, cp, 0, w);
        glyph_inst(&r->fg, g, x, y + (float)r->baseline, fg, 1);
        if (underline)
            rect(&r->ov, x, y + (float)(r->baseline + font_ul_pos(r->font)), (float)(w * r->cw),
                 (float)font_ul_thickness(r->font), fg, 1);
        col += w;
    }
}

static void draw_cell_plain(Renderer *r, Term *t, const Config *cfg, const Cell *c, float cx, float by, uint32_t fg)
{
    int cells = (c->attr & ATTR_WIDE) ? 2 : 1;
    int style = style_of(c->attr);
    if (!(c->ch & CH_CLUSTER)) {
        glyph_inst(&r->fg, get_glyph(r, cfg, c->ch, style, cells), cx, by, fg, 1);
        return;
    }
    const uint32_t *cps;
    int n = term_cell_cps(t, &c->ch, &cps);
    if (n <= 0) return;
    int face = font_fallback_face(r->font, cps[0], cells);
    if (face < 0) {
        glyph_inst(&r->fg, get_glyph(r, cfg, cps[0], style, cells), cx, by, fg, 1);
        return;
    }
    int cl[32];
    n = MIN(n, 32);
    for (int i = 0; i < n; i++) cl[i] = 0;
    const ShapedGlyph *g;
    int ng = shape_cached(r, style, face, cps, cl, n, 1, &g);
    for (int i = 0; i < ng; i++) {
        if (!g[i].gid) continue;
        GlyphEntry *e = get_gid(r, g[i].face, g[i].gid, style, cells);
        glyph_inst(&r->fg, e, cx + (float)g[i].x, by - (float)g[i].y, fg, 1);
    }
}

static void draw_row_glyphs(Renderer *r, Term *t, const Config *cfg, Line *l, float ox, float y, const uint32_t *rfg,
                            const uint8_t *rdraw)
{
    int cw = r->cw;
    float by = y + (float)r->baseline;
    int liga = cfg->font_ligatures;
    uint32_t cps[MAX_RUN];
    int cl[MAX_RUN];
    uint8_t missing[MAX_RUN];

    for (int x = 0; x < t->cols;) {
        if (!rdraw[x]) { x++; continue; }
        const Cell *c = line_cell(l, x);
        uint32_t base = term_base_char(t, c->ch);
        int boxy = cfg->builtin_box_drawing && boxdraw_handles(base);
        if (boxy || (!liga && !(c->ch & CH_CLUSTER))) {
            draw_cell_plain(r, t, cfg, c, ox + (float)(x * cw), by, rfg[x]);
            x++;
            continue;
        }
        int style = style_of(c->attr);
        uint32_t fgc = rfg[x];
        int x0 = x, n = 0;
        while (x < t->cols && n < MAX_RUN - 32) {
            const Cell *d = line_cell(l, x);
            if (d->attr & ATTR_WIDE_SPACER) {
                if (x == x0) break;
                x++;
                continue;
            }
            if (!rdraw[x] || rfg[x] != fgc || style_of(d->attr) != style) break;
            if (x > x0 && (!liga || (cfg->builtin_box_drawing && boxdraw_handles(term_base_char(t, d->ch))))) break;
            const uint32_t *dc;
            int k = term_cell_cps(t, &d->ch, &dc);
            for (int i = 0; i < k && n < MAX_RUN; i++) {
                cps[n] = dc[i];
                cl[n++] = x - x0;
            }
            x++;
        }
        if (x == x0) x++;
        if (n == 0) continue;
        int span = x - x0;
        const ShapedGlyph *g;
        int ng = shape_cached(r, style, -1, cps, cl, n, liga, &g);
        memset(missing, 0, (size_t)MIN(span, MAX_RUN));
        for (int i = 0; i < ng; i++)
            if (!g[i].gid && g[i].cluster < span) missing[g[i].cluster] = 1;
        for (int i = 0; i < ng; i++) {
            int col = g[i].cluster;
            if (col >= span || missing[col] || !g[i].gid) continue;
            const Cell *d = line_cell(l, x0 + col);
            int cells = (d->attr & ATTR_WIDE) ? 2 : 1;
            GlyphEntry *e = get_gid(r, g[i].face, g[i].gid, style, cells);
            glyph_inst(&r->fg, e, ox + (float)((x0 + col) * cw + g[i].x), by - (float)g[i].y, fgc, 1);
        }
        for (int col = 0; col < span && col < MAX_RUN; col++)
            if (missing[col]) draw_cell_plain(r, t, cfg, line_cell(l, x0 + col), ox + (float)((x0 + col) * cw), by, fgc);
    }
}

static void build(Renderer *r, const Frame *f)
{
    Term *t = f->t;
    const Config *cfg = f->cfg;
    int rev = (t->modes & MODE_REVERSE) != 0;
    uint32_t dfg = t->colors[COL_FG], dbg = t->colors[COL_BG];
    if (rev) { uint32_t tmp = dfg; dfg = dbg; dbg = tmp; }
    float ox = (float)f->pad_x, oy = (float)f->pad_y;
    int cw = r->cw, chh = r->ch;
    int ul_pos = font_ul_pos(r->font), ul_t = font_ul_thickness(r->font);
    int strike = font_strike_pos(r->font);
    int pct = CLAMP(cfg->dim_factor_pct, 0, 100);

    int view_off = t->alt_active ? 0 : t->scroll_off;
    int cur_row = t->cur.y + view_off;
    int cursor_visible = (t->modes & MODE_CURSOR_VISIBLE) && cur_row < t->rows && f->cursor_on && !f->preedit;
    int hollow = !f->focused && cfg->unfocused_hollow;
    int block_cursor = cursor_visible && !hollow && f->cursor_shape == CURSOR_BLOCK;

    uint8_t *sflags = f->search && f->search->active ? xcalloc((size_t)t->cols, 1) : NULL;
    uint32_t *rfg = xmalloc(sizeof(uint32_t) * (size_t)t->cols);
    uint8_t *rdraw = xmalloc((size_t)t->cols);

    for (int row = 0; row < t->rows; row++) {
        Line *l = term_view_line(t, row);
        int64_t abs = term_view_to_abs(t, row);
        float y = oy + (float)(row * chh);
        if (sflags) {
            memset(sflags, 0, (size_t)t->cols);
            search_mark_line(f->search, t, abs, sflags);
        }
        memset(rdraw, 0, (size_t)t->cols);
        int run_x = -1;
        uint32_t run_col = 0;

        for (int x = 0; x <= t->cols; x++) {
            uint32_t bg = dbg, fg = dfg;
            int draw_bg = 0;
            const Cell *c = NULL;
            if (x < t->cols) {
                c = line_cell(l, x);
                fg = term_resolve_color(t, c->fg, 1, c->attr, cfg->bold_is_bright);
                bg = term_resolve_color(t, c->bg, 0, c->attr, 0);
                if (COLOR_KIND(c->fg) == CK_DEFAULT) fg = dfg;
                if (COLOR_KIND(c->bg) == CK_DEFAULT) bg = dbg;
                int inverse = (c->attr & ATTR_INVERSE) != 0;
                if (inverse) { uint32_t tmp = fg; fg = bg; bg = tmp; }
                if (c->attr & ATTR_DIM) fg = mix(fg, bg, pct);
                draw_bg = inverse || COLOR_KIND(c->bg) != CK_DEFAULT;

                int selected = f->sel && sel_contains(f->sel, abs, x);
                if (selected) {
                    if (cfg->sel_bg != COLOR_UNSET) {
                        bg = cfg->sel_bg;
                        if (cfg->sel_fg != COLOR_UNSET) fg = cfg->sel_fg;
                    } else {
                        uint32_t tmp = fg; fg = bg; bg = tmp;
                    }
                    draw_bg = 1;
                }
                if (sflags && sflags[x]) {
                    bg = sflags[x] == 2 ? cfg->search_cur_bg : cfg->search_bg;
                    fg = cfg->search_fg;
                    draw_bg = 1;
                }
                int is_cursor = block_cursor && row == cur_row &&
                                (x == t->cur.x || (x == t->cur.x + 1 && (line_cell(l, t->cur.x)->attr & ATTR_WIDE)));
                if (is_cursor) {
                    uint32_t cc = t->colors[COL_CURSOR] != COLOR_UNSET ? t->colors[COL_CURSOR] : fg;
                    uint32_t ct = cfg->cursor_text != COLOR_UNSET ? cfg->cursor_text : bg;
                    if (t->colors[COL_CURSOR] == COLOR_UNSET && cfg->cursor_text == COLOR_UNSET && fg == bg) {
                        cc = dfg; ct = dbg;
                    }
                    bg = cc;
                    fg = ct;
                    draw_bg = 1;
                }
                if (c->attr & ATTR_HIDDEN) fg = bg;
            }
            if (run_x >= 0 && (!draw_bg || bg != run_col || x == t->cols)) {
                rect(&r->bg, ox + (float)(run_x * cw), y, (float)((x - run_x) * cw), (float)chh, run_col, 1);
                run_x = -1;
            }
            if (x == t->cols) break;
            if (draw_bg && run_x < 0) { run_x = x; run_col = bg; }

            if (c->attr & ATTR_WIDE_SPACER) continue;
            int cells = (c->attr & ATTR_WIDE) ? 2 : 1;
            float cx = ox + (float)(x * cw);
            rfg[x] = fg;
            rdraw[x] = c->ch > ' ' && !(c->attr & ATTR_HIDDEN);
            int ul = ATTR_UL(c->attr);
            int link_hover = f->link_line == abs && x >= f->link_x0 && x <= f->link_x1;
            if (link_hover && !ul) ul = UL_SINGLE;
            if (ul) {
                uint32_t uc = COLOR_KIND(c->ulc) == CK_DEFAULT ? fg : term_resolve_color(t, c->ulc, 1, 0, 0);
                float w = (float)(cells * cw);
                float uy = y + (float)(r->baseline + ul_pos);
                if (ul == UL_SINGLE) rect(&r->ov, cx, uy, w, (float)ul_t, uc, 1);
                else if (ul == UL_DOUBLE) {
                    rect(&r->ov, cx, uy, w, (float)ul_t, uc, 1);
                    float uy2 = MIN(uy + (float)(ul_t * 2), y + (float)(chh - ul_t));
                    rect(&r->ov, cx, uy2, w, (float)ul_t, uc, 1);
                } else {
                    int sh;
                    GlyphEntry *g = get_sprite(r, ul, &sh);
                    float sy = MIN(uy - (float)(sh - ul_t) / 2, y + (float)(chh - sh));
                    for (int k = 0; k < cells; k++) sprite_inst(&r->ov, g, cx + (float)(k * cw), sy, (float)cw, uc);
                }
            }
            if (c->attr & ATTR_STRIKE)
                rect(&r->ov, cx, y + (float)(r->baseline - strike), (float)(cells * cw), (float)ul_t, fg, 1);
            if (c->attr & ATTR_OVERLINE) rect(&r->ov, cx, y, (float)(cells * cw), (float)ul_t, fg, 1);
        }
        draw_row_glyphs(r, t, cfg, l, ox, y, rfg, rdraw);
    }
    free(sflags);
    free(rfg);
    free(rdraw);

    if (cursor_visible && !block_cursor) {
        Line *l = term_view_line(t, cur_row);
        const Cell *c = line_cell(l, t->cur.x);
        int cells = (c->attr & ATTR_WIDE) ? 2 : 1;
        uint32_t fg = COLOR_KIND(c->fg) == CK_DEFAULT ? dfg : term_resolve_color(t, c->fg, 1, c->attr, cfg->bold_is_bright);
        uint32_t cc = t->colors[COL_CURSOR] != COLOR_UNSET ? t->colors[COL_CURSOR] : fg;
        float x = ox + (float)(t->cur.x * cw), y = oy + (float)(cur_row * chh);
        float w = (float)(cells * cw);
        int th = cfg->beam_thickness > 0 ? cfg->beam_thickness : MAX(1, (cw + 4) / 8);
        if (hollow) {
            rect(&r->ov, x, y, w, 1, cc, 1);
            rect(&r->ov, x, y + (float)chh - 1, w, 1, cc, 1);
            rect(&r->ov, x, y, 1, (float)chh, cc, 1);
            rect(&r->ov, x + w - 1, y, 1, (float)chh, cc, 1);
        } else if (f->cursor_shape == CURSOR_BEAM) {
            rect(&r->ov, x, y, (float)th, (float)chh, cc, 1);
        } else {
            rect(&r->ov, x, y + (float)chh - (float)th, w, (float)th, cc, 1);
        }
    }

    if (f->preedit && *f->preedit && cur_row < t->rows) {
        draw_text(r, cfg, ox + (float)(t->cur.x * cw), oy + (float)(cur_row * chh), f->preedit, dfg, dbg, 1,
                  t->cols - t->cur.x);
    }

    if (f->bar) {
        float y = oy + (float)((t->rows - 1) * chh);
        rect(&r->bg, 0, y, (float)r->width, (float)chh, cfg->bar_bg, 1);
        draw_text(r, cfg, ox, y, f->bar, cfg->bar_fg, cfg->bar_bg, 0, t->cols);
    }

    if (f->bell > 0.0f) rect(&r->ov, 0, 0, (float)r->width, (float)r->height, cfg->bell_color, f->bell * 0.3f);
}

static void set_attribs(size_t base)
{
    size_t o = base * sizeof(Inst);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), (void *)(o + offsetof(Inst, rect)));
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), (void *)(o + offsetof(Inst, uv)));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Inst), (void *)(o + offsetof(Inst, color)));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(Inst), (void *)(o + offsetof(Inst, kind)));
}

static void draw_range(size_t base, size_t count)
{
    if (!count) return;
    set_attribs(base);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)count);
}

static int image_texture(Renderer *r, const ImgData *im)
{
    for (int i = 0; i < r->ntex; i++)
        if (r->tex_cache[i].serial == im->serial) return i;
    GLint maxtex = 4096;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxtex);
    if (im->w > maxtex || im->h > maxtex) return -1;
    r->tex_cache = xrealloc(r->tex_cache, sizeof(*r->tex_cache) * (size_t)(r->ntex + 1));
    struct ImgTex *e = &r->tex_cache[r->ntex++];
    e->serial = im->serial;
    e->w = im->w;
    e->h = im->h;
    glGenTextures(1, &e->tex);
    glBindTexture(GL_TEXTURE_2D, e->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, im->w, im->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, im->rgba);
    return r->ntex - 1;
}

static void prune_textures(Renderer *r, Term *t)
{
    for (int i = r->ntex - 1; i >= 0; i--) {
        int alive = 0;
        for (int k = 0; k < t->img.nimg && !alive; k++) alive = t->img.imgs[k]->serial == r->tex_cache[i].serial;
        if (!alive) {
            glDeleteTextures(1, &r->tex_cache[i].tex);
            r->tex_cache[i] = r->tex_cache[--r->ntex];
        }
    }
}

typedef struct {
    const Placement *p;
    int              tex;
} ImgDraw;

static int collect_images(Renderer *r, const Frame *f, ImgDraw *out, int max)
{
    Term *t = f->t;
    int n = 0;
    r->im.n = 0;
    for (int i = 0; i < t->img.npl && n < max; i++) {
        const Placement *p = &t->img.pl[i];
        if (p->alt != t->alt_active) continue;
        int vrow = term_abs_to_view(t, p->line);
        if (vrow + p->rows <= 0 || vrow >= t->rows) continue;
        float dw = (float)p->dw * (float)r->cw / (float)p->cell_w;
        float dh = (float)p->dh * (float)r->ch / (float)p->cell_h;
        float x = (float)f->pad_x + (float)(p->col * r->cw), y = (float)f->pad_y + (float)(vrow * r->ch);
        int tex = image_texture(r, p->img);
        if (tex < 0) continue;
        Inst *in = push(&r->im);
        in->rect[0] = x; in->rect[1] = y; in->rect[2] = dw; in->rect[3] = dh;
        in->uv[0] = (float)p->sx; in->uv[1] = (float)p->sy; in->uv[2] = (float)p->sw; in->uv[3] = (float)p->sh;
        in->color = rgba(0xFFFFFF, 1);
        in->kind = 2;
        out[n].p = p;
        out[n].tex = tex;
        n++;
    }
    return n;
}

static void draw_images(Renderer *r, const ImgDraw *d, int n, size_t base, int above)
{
    for (int i = 0; i < n; i++) {
        if ((d[i].p->z >= 0) != above) continue;
        const struct ImgTex *tx = &r->tex_cache[d[i].tex];
        glBindTexture(GL_TEXTURE_2D, tx->tex);
        glUniform2f(r->u_atlas, (float)tx->w, (float)tx->h);
        draw_range(base + (size_t)i, 1);
    }
    glBindTexture(GL_TEXTURE_2D, r->tex);
    glUniform2f(r->u_atlas, (float)r->atlas_size, (float)r->atlas_size);
}

void render_frame(Renderer *r, const Frame *f)
{
    const Config *cfg = f->cfg;
    Term *t = f->t;
    for (int attempt = 0; attempt < 2; attempt++) {
        r->bg.n = r->fg.n = r->ov.n = 0;
        r->atlas_reset = 0;
        build(r, f);
        if (!r->atlas_reset) break;
    }
    image_gc(t);
    prune_textures(r, t);
    ImgDraw imgs[256];
    int nimg = collect_images(r, f, imgs, (int)ARRAY_LEN(imgs));

    uint32_t dbg = (t->modes & MODE_REVERSE) ? t->colors[COL_FG] : t->colors[COL_BG];
    float a = CLAMP(cfg->opacity, 0.0f, 1.0f);
    glClearColor(((dbg >> 16) & 0xFF) / 255.0f * a, ((dbg >> 8) & 0xFF) / 255.0f * a, (dbg & 0xFF) / 255.0f * a, a);
    glClear(GL_COLOR_BUFFER_BIT);

    size_t total = r->bg.n + r->fg.n + r->ov.n + r->im.n;
    if (!total) return;
    glUseProgram(r->prog);
    glUniform2f(r->u_viewport, (float)r->width, (float)r->height);
    glUniform2f(r->u_atlas, (float)r->atlas_size, (float)r->atlas_size);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, r->tex);
    glUniform1i(r->u_tex, 0);
    glBindVertexArray(r->vao);
    glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
    while (r->vbo_cap < total) r->vbo_cap *= 2;
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(r->vbo_cap * sizeof(Inst)), NULL, GL_STREAM_DRAW);
    size_t off = 0, base[4];
    InstBuf *layers[4] = {&r->bg, &r->fg, &r->ov, &r->im};
    for (int i = 0; i < 4; i++) {
        base[i] = off;
        if (!layers[i]->n) continue;
        glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)(off * sizeof(Inst)), (GLsizeiptr)(layers[i]->n * sizeof(Inst)),
                        layers[i]->v);
        off += layers[i]->n;
    }
    draw_range(base[0], r->bg.n);
    draw_images(r, imgs, nimg, base[3], 0);
    draw_range(base[1], r->fg.n + r->ov.n);
    draw_images(r, imgs, nimg, base[3], 1);
}
