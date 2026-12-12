#include "font.h"
#include "util.h"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H
#include <hb-ft.h>
#include <hb.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FALLBACK 32
#define CP_CACHE     4096

typedef struct {
    FT_Face face;
    char   *file;
    int     index;
    int     embolden;
    int     oblique;
    int     bitmap_only;
    hb_font_t *hb;
} Face;

typedef struct {
    uint32_t cp;
    int8_t   face;
} CpEntry;

struct Font {
    FT_Library  ft;
    FontSpec    spec;
    Face        styles[4];
    Face        fallback[MAX_FALLBACK];
    int         nfallback;
    FcFontSet  *sorted;
    CpEntry     cpcache[CP_CACHE];
    int         cell_w, cell_h, baseline, ul_pos, ul_thick, strike_pos;
    int         load_flags;
    uint8_t    *scratch;
    size_t      scratch_cap;
};

static int set_size(Font *f, Face *fc)
{
    FT_Face face = fc->face;
    if (FT_IS_SCALABLE(face)) {
        FT_UInt dpi = (FT_UInt)lroundf(f->spec.dpi);
        return FT_Set_Char_Size(face, 0, (FT_F26Dot6)lroundf(f->spec.size * 64.0f), dpi, dpi) == 0;
    }
    if (face->num_fixed_sizes > 0) {
        float want = f->spec.size * f->spec.dpi / 72.0f;
        int best = 0;
        for (int i = 0; i < face->num_fixed_sizes; i++) {
            float h = (float)face->available_sizes[i].y_ppem / 64.0f;
            float bh = (float)face->available_sizes[best].y_ppem / 64.0f;
            if ((h >= want && (bh < want || h < bh)) || (bh < want && h > bh)) best = i;
        }
        fc->bitmap_only = 1;
        return FT_Select_Size(face, best) == 0;
    }
    return 0;
}

static int load_face(Font *f, Face *out, const char *file, int index)
{
    memset(out, 0, sizeof *out);
    if (FT_New_Face(f->ft, file, index, &out->face) != 0) return 0;
    out->file = xstrdup(file);
    out->index = index;
    if (!set_size(f, out)) {
        FT_Done_Face(out->face);
        free(out->file);
        memset(out, 0, sizeof *out);
        return 0;
    }
    return 1;
}

static void free_face(Face *fc)
{
    if (fc->hb) hb_font_destroy(fc->hb);
    if (fc->face) FT_Done_Face(fc->face);
    free(fc->file);
    memset(fc, 0, sizeof *fc);
}

static int family_matches(const FcChar8 *want, FcPattern *m)
{
    static const char *generic[] = {"monospace", "mono", "sans-serif", "sans", "serif", "system-ui", "emoji"};
    if (!want || !*want) return 1;
    for (size_t i = 0; i < ARRAY_LEN(generic); i++)
        if (!FcStrCmpIgnoreCase(want, (const FcChar8 *)generic[i])) return 1;
    FcChar8 *got;
    for (int i = 0; FcPatternGetString(m, FC_FAMILY, i, &got) == FcResultMatch; i++)
        if (!FcStrCmpIgnoreCase(want, got)) return 1;
    return 0;
}

static int match_font(Font *f, int style, Face *out)
{
    const char *family = f->spec.style_family[style] ? f->spec.style_family[style] : f->spec.family;
    if (!family || !*family) family = "monospace";
    FcPattern *pat = FcNameParse((const FcChar8 *)family);
    if (!pat) return 0;
    if (f->spec.style_name[style]) {
        FcPatternAddString(pat, FC_STYLE, (const FcChar8 *)f->spec.style_name[style]);
    } else {
        FcPatternAddInteger(pat, FC_WEIGHT, (style & STYLE_BOLD) ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
        FcPatternAddInteger(pat, FC_SLANT, (style & STYLE_ITALIC) ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    }
    FcPatternAddDouble(pat, FC_SIZE, f->spec.size);
    FcPatternAddDouble(pat, FC_DPI, f->spec.dpi);
    FcChar8 *req = NULL, *want = NULL;
    if (FcPatternGetString(pat, FC_FAMILY, 0, &req) == FcResultMatch && req) want = FcStrCopy(req);
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    int ok = 0;
    if (m && !family_matches(want, m)) {
        FcPatternDestroy(m);
        m = NULL;
    }
    if (m) {
        FcChar8 *file = NULL;
        int index = 0, weight = FC_WEIGHT_REGULAR, slant = FC_SLANT_ROMAN;
        FcBool emb = FcFalse;
        FcPatternGetString(m, FC_FILE, 0, &file);
        FcPatternGetInteger(m, FC_INDEX, 0, &index);
        FcPatternGetInteger(m, FC_WEIGHT, 0, &weight);
        FcPatternGetInteger(m, FC_SLANT, 0, &slant);
        FcPatternGetBool(m, FC_EMBOLDEN, 0, &emb);
        if (file && load_face(f, out, (const char *)file, index)) {
            ok = 1;
            if ((style & STYLE_BOLD) && (emb || weight < FC_WEIGHT_DEMIBOLD)) out->embolden = 1;
            if ((style & STYLE_ITALIC) && slant == FC_SLANT_ROMAN) out->oblique = 1;
            if (out->oblique) {
                FT_Matrix shear = {0x10000, 0x0366A, 0, 0x10000};
                FT_Set_Transform(out->face, &shear, NULL);
            }
        }
        FcPatternDestroy(m);
    }
    FcStrFree(want);
    FcPatternDestroy(pat);
    return ok;
}

static void compute_metrics(Font *f)
{
    FT_Face face = f->styles[0].face;
    FT_Size_Metrics *m = &face->size->metrics;
    int asc = (int)ceil(m->ascender / 64.0);
    int desc = (int)floor(m->descender / 64.0);
    int adv = 0;
    if (FT_Load_Char(face, 'M', f->load_flags) == 0) adv = (int)ceil(face->glyph->advance.x / 64.0);
    if (adv <= 0) adv = (int)ceil(m->max_advance / 64.0);
    if (adv <= 0) adv = (int)ceil(f->spec.size * f->spec.dpi / 72.0 * 0.6);
    int height = asc - desc;
    int line_h = (int)ceil(m->height / 64.0);
    if (line_h > height) height = line_h;

    f->cell_w = MAX(1, adv + f->spec.offset_x);
    f->cell_h = MAX(1, height + f->spec.offset_y);
    f->baseline = asc + (height - (asc - desc)) / 2 + f->spec.offset_y / 2;

    double ys = face->size->metrics.y_scale / 65536.0;
    int ulp = (int)round(-face->underline_position * ys / 64.0);
    int ult = (int)round(face->underline_thickness * ys / 64.0);
    if (!FT_IS_SCALABLE(face)) { ulp = 2; ult = 1; }
    f->ul_thick = CLAMP(ult, 1, MAX(1, f->cell_h / 8));
    f->ul_pos = CLAMP(ulp, 1, MAX(1, f->cell_h - f->baseline - f->ul_thick));
    f->strike_pos = MAX(1, (int)round(asc * 0.3));
}

Font *font_new(const FontSpec *spec)
{
    static int fc_init;
    if (!fc_init) {
        if (!FcInit()) lw_log("fontconfig init failed");
        fc_init = 1;
    }
    Font *f = xcalloc(1, sizeof *f);
    f->spec = *spec;
    if (f->spec.size <= 1) f->spec.size = 11;
    if (f->spec.dpi <= 1) f->spec.dpi = 96;
    if (FT_Init_FreeType(&f->ft) != 0) lw_die("FreeType init failed");

    switch (spec->hinting) {
    case 0: f->load_flags = FT_LOAD_NO_HINTING; break;
    case 2: f->load_flags = FT_LOAD_TARGET_NORMAL; break;
    default: f->load_flags = FT_LOAD_TARGET_LIGHT; break;
    }

    if (!match_font(f, STYLE_REGULAR, &f->styles[0])) {
        lw_log("font '%s' not found, falling back to monospace", spec->family ? spec->family : "");
        f->spec.family = "monospace";
        for (int i = 0; i < 4; i++) f->spec.style_family[i] = NULL;
        if (!match_font(f, STYLE_REGULAR, &f->styles[0])) lw_die("no usable monospace font");
    }
    for (int s = 1; s < 4; s++) {
        if (!match_font(f, s, &f->styles[s])) {
            load_face(f, &f->styles[s], f->styles[0].file, f->styles[0].index);
            f->styles[s].embolden = (s & STYLE_BOLD) != 0;
            f->styles[s].oblique = (s & STYLE_ITALIC) != 0;
        }
    }
    compute_metrics(f);

    FcPattern *pat = FcNameParse((const FcChar8 *)(f->spec.family ? f->spec.family : "monospace"));
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    f->sorted = FcFontSort(NULL, pat, FcFalse, NULL, &res);
    FcPatternDestroy(pat);
    return f;
}

void font_free(Font *f)
{
    if (!f) return;
    for (int i = 0; i < 4; i++) free_face(&f->styles[i]);
    for (int i = 0; i < f->nfallback; i++) free_face(&f->fallback[i]);
    if (f->sorted) FcFontSetDestroy(f->sorted);
    FT_Done_FreeType(f->ft);
    free(f->scratch);
    free(f);
}

int font_cell_w(const Font *f) { return f->cell_w; }
int font_cell_h(const Font *f) { return f->cell_h; }
int font_baseline(const Font *f) { return f->baseline; }
int font_ul_pos(const Font *f) { return f->ul_pos; }
int font_ul_thickness(const Font *f) { return f->ul_thick; }
int font_strike_pos(const Font *f) { return f->strike_pos; }

static uint8_t *scratch(Font *f, size_t n)
{
    if (n > f->scratch_cap) {
        f->scratch = xrealloc(f->scratch, n);
        f->scratch_cap = n;
    }
    return f->scratch;
}

static int raster(Font *f, Face *fc, FT_UInt gi, int cells, FontBitmap *out)
{
    FT_Face face = fc->face;
    int flags = f->load_flags;
    if (FT_HAS_COLOR(face)) flags |= FT_LOAD_COLOR;
    if (FT_Load_Glyph(face, gi, flags) != 0) return 0;
    FT_GlyphSlot slot = face->glyph;
    if (fc->embolden && slot->format == FT_GLYPH_FORMAT_OUTLINE) FT_GlyphSlot_Embolden(slot);
    if (slot->format != FT_GLYPH_FORMAT_BITMAP && FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL) != 0) return 0;

    FT_Bitmap *bm = &slot->bitmap;
    int w = (int)bm->width, h = (int)bm->rows;
    out->left = slot->bitmap_left;
    out->top = slot->bitmap_top;
    out->colored = bm->pixel_mode == FT_PIXEL_MODE_BGRA;
    if (w == 0 || h == 0) {
        out->w = out->h = 0;
        out->rgba = NULL;
        return -1;
    }
    uint8_t *px = scratch(f, (size_t)w * (size_t)h * 4);
    for (int y = 0; y < h; y++) {
        const uint8_t *row = bm->buffer + (ptrdiff_t)y * bm->pitch;
        uint8_t *o = px + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++, o += 4) {
            switch (bm->pixel_mode) {
            case FT_PIXEL_MODE_BGRA:
                o[0] = row[x * 4 + 2]; o[1] = row[x * 4 + 1]; o[2] = row[x * 4 + 0]; o[3] = row[x * 4 + 3];
                break;
            case FT_PIXEL_MODE_MONO: {
                uint8_t a = (row[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0;
                o[0] = o[1] = o[2] = o[3] = a;
                break;
            }
            default:
                o[0] = o[1] = o[2] = o[3] = row[x];
                break;
            }
        }
    }
    out->w = w;
    out->h = h;
    out->rgba = px;

    int maxw = f->cell_w * cells, maxh = f->cell_h;
    if (out->colored && (w > maxw || h > maxh || fc->bitmap_only)) {
        double s = MIN((double)maxw / w, (double)maxh / h);
        int nw = MAX(1, (int)(w * s)), nh = MAX(1, (int)(h * s));
        uint8_t *dst = xmalloc((size_t)nw * (size_t)nh * 4);
        for (int y = 0; y < nh; y++) {
            int y0 = (int)(y / s), y1 = MAX(y0 + 1, (int)((y + 1) / s));
            for (int x = 0; x < nw; x++) {
                int x0 = (int)(x / s), x1 = MAX(x0 + 1, (int)((x + 1) / s));
                unsigned acc[4] = {0}, cnt = 0;
                for (int yy = y0; yy < y1 && yy < h; yy++)
                    for (int xx = x0; xx < x1 && xx < w; xx++) {
                        const uint8_t *p = px + ((size_t)yy * (size_t)w + (size_t)xx) * 4;
                        acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2]; acc[3] += p[3];
                        cnt++;
                    }
                uint8_t *o = dst + ((size_t)y * (size_t)nw + (size_t)x) * 4;
                for (int k = 0; k < 4; k++) o[k] = (uint8_t)(cnt ? acc[k] / cnt : 0);
            }
        }
        uint8_t *sp = scratch(f, (size_t)nw * (size_t)nh * 4);
        memcpy(sp, dst, (size_t)nw * (size_t)nh * 4);
        free(dst);
        out->rgba = sp;
        out->w = nw;
        out->h = nh;
        out->left = (maxw - nw) / 2;
        out->top = f->baseline - (f->cell_h - nh) / 2;
    }
    out->left += f->spec.glyph_offset_x;
    out->top += f->spec.glyph_offset_y;
    return 1;
}

static CpEntry *cp_slot(Font *f, uint32_t cp)
{
    uint32_t h = (cp * 2654435761u) & (CP_CACHE - 1);
    for (int i = 0; i < CP_CACHE; i++) {
        CpEntry *e = &f->cpcache[(h + (uint32_t)i) & (CP_CACHE - 1)];
        if (e->cp == cp || e->cp == 0) return e;
    }
    memset(f->cpcache, 0, sizeof f->cpcache);
    return &f->cpcache[h];
}

static int find_or_load_fallback(Font *f, const char *file, int index)
{
    for (int i = 0; i < f->nfallback; i++)
        if (f->fallback[i].index == index && !strcmp(f->fallback[i].file, file)) return i;
    if (f->nfallback >= MAX_FALLBACK) return -1;
    if (!load_face(f, &f->fallback[f->nfallback], file, index)) return -1;
    return f->nfallback++;
}

static int resolve_fallback(Font *f, uint32_t cp, int cells)
{
    CpEntry *e = cp_slot(f, cp);
    if (e->cp == cp) return e->face;

    int found = -1;
    for (int i = 0; i < f->nfallback && found < 0; i++) {
        FT_UInt gi = FT_Get_Char_Index(f->fallback[i].face, cp);
        FontBitmap bm;
        if (gi && raster(f, &f->fallback[i], gi, cells, &bm) == 1) found = i;
    }
    for (int k = 0; f->sorted && found < 0 && k < f->sorted->nfont; k++) {
        FcPattern *p = f->sorted->fonts[k];
        FcCharSet *cs = NULL;
        if (FcPatternGetCharSet(p, FC_CHARSET, 0, &cs) != FcResultMatch || !FcCharSetHasChar(cs, cp)) continue;
        FcChar8 *file = NULL;
        int index = 0;
        if (FcPatternGetString(p, FC_FILE, 0, &file) != FcResultMatch) continue;
        FcPatternGetInteger(p, FC_INDEX, 0, &index);
        int already = 0;
        for (int i = 0; i < f->nfallback; i++)
            if (f->fallback[i].index == index && !strcmp(f->fallback[i].file, (const char *)file)) already = 1;
        if (already) continue;
        int idx = find_or_load_fallback(f, (const char *)file, index);
        if (idx < 0) continue;
        FT_UInt gi = FT_Get_Char_Index(f->fallback[idx].face, cp);
        FontBitmap bm;
        if (gi && raster(f, &f->fallback[idx], gi, cells, &bm) == 1) found = idx;
    }
    e->cp = cp;
    e->face = (int8_t)found;
    return found;
}

static Face *face_by_index(Font *f, int style, int face)
{
    if (face < 0) return &f->styles[style & 3];
    if (face < 4) return &f->styles[face];
    if (face - 4 < f->nfallback) return &f->fallback[face - 4];
    return NULL;
}

int font_fallback_face(Font *f, uint32_t cp, int cells)
{
    int idx = resolve_fallback(f, cp, cells);
    return idx < 0 ? -1 : idx + 4;
}

int font_shape(Font *f, int style, int face, const uint32_t *cps, const int *clusters, int n, int liga,
               ShapedGlyph *out, int max)
{
    Face *fc = face_by_index(f, style, face);
    if (!fc || !fc->face || n <= 0) return 0;
    if (face < 0) face = style & 3;
    if (!fc->hb) {
        fc->hb = hb_ft_font_create_referenced(fc->face);
        hb_ft_font_set_load_flags(fc->hb, f->load_flags);
    }
    hb_buffer_t *buf = hb_buffer_create();
    for (int i = 0; i < n; i++) hb_buffer_add(buf, cps[i], (unsigned)clusters[i]);
    hb_buffer_set_content_type(buf, HB_BUFFER_CONTENT_TYPE_UNICODE);
    hb_buffer_set_cluster_level(buf, HB_BUFFER_CLUSTER_LEVEL_MONOTONE_CHARACTERS);
    hb_buffer_guess_segment_properties(buf);
    hb_buffer_set_direction(buf, HB_DIRECTION_LTR);
    static hb_feature_t off[3];
    static int init;
    if (!init) {
        hb_feature_from_string("-liga", -1, &off[0]);
        hb_feature_from_string("-calt", -1, &off[1]);
        hb_feature_from_string("-dlig", -1, &off[2]);
        init = 1;
    }
    hb_shape(fc->hb, buf, liga ? NULL : off, liga ? 0 : 3);

    unsigned count;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf, &count);
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, &count);
    int k = 0;
    int pen = 0, cluster_pen = 0, cur_cluster = -1;
    for (unsigned i = 0; i < count && k < max; i++) {
        int cl = (int)info[i].cluster;
        if (cl != cur_cluster) { cur_cluster = cl; cluster_pen = pen; }
        out[k].gid = info[i].codepoint;
        out[k].face = face;
        out[k].cluster = cl;
        out[k].x = (int)lround((pen - cluster_pen + pos[i].x_offset) / 64.0);
        out[k].y = (int)lround(pos[i].y_offset / 64.0);
        pen += pos[i].x_advance;
        k++;
    }
    hb_buffer_destroy(buf);
    return k;
}

int font_render_glyph(Font *f, int face, uint32_t gid, int style, int cells, FontBitmap *out)
{
    memset(out, 0, sizeof *out);
    Face *fc = face_by_index(f, style, face);
    if (!fc || !gid) return 0;
    return raster(f, fc, gid, cells, out) != 0;
}

int font_render(Font *f, uint32_t cp, int style, int cells, FontBitmap *out)
{
    memset(out, 0, sizeof *out);
    Face *fc = &f->styles[style & 3];
    FT_UInt gi = FT_Get_Char_Index(fc->face, cp);
    if (!gi && style) {
        fc = &f->styles[0];
        gi = FT_Get_Char_Index(fc->face, cp);
    }
    if (gi) {
        int r = raster(f, fc, gi, cells, out);
        if (r != 0) return 1;
    }
    int idx = resolve_fallback(f, cp, cells);
    if (idx < 0) return 0;
    Face *fb = &f->fallback[idx];
    gi = FT_Get_Char_Index(fb->face, cp);
    return raster(f, fb, gi, cells, out) != 0;
}
