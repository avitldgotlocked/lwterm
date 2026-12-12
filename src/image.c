#include "image.h"
#include "term.h"

#include <fcntl.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static void premultiply(uint8_t *p, size_t npx)
{
    for (size_t i = 0; i < npx; i++, p += 4) {
        unsigned a = p[3];
        if (a == 255) continue;
        p[0] = (uint8_t)((p[0] * a + 127) / 255);
        p[1] = (uint8_t)((p[1] * a + 127) / 255);
        p[2] = (uint8_t)((p[2] * a + 127) / 255);
    }
}

static void free_img(ImageStore *s, int idx)
{
    ImgData *im = s->imgs[idx];
    s->bytes -= (size_t)im->w * (size_t)im->h * 4;
    int k = 0;
    for (int i = 0; i < s->npl; i++)
        if (s->pl[i].img != im) s->pl[k++] = s->pl[i];
    s->npl = k;
    free(im->rgba);
    free(im);
    memmove(&s->imgs[idx], &s->imgs[idx + 1], sizeof(ImgData *) * (size_t)(s->nimg - idx - 1));
    s->nimg--;
}

static ImgData *add_img(Term *t, uint8_t *rgba, int w, int h, uint32_t id, uint32_t number)
{
    ImageStore *s = &t->img;
    size_t sz = (size_t)w * (size_t)h * 4;
    for (int i = 0; id && i < s->nimg; i++)
        if (s->imgs[i]->id == id) { free_img(s, i); break; }
    while (s->nimg && s->bytes + sz > IMAGE_QUOTA) {
        int old = 0;
        for (int i = 1; i < s->nimg; i++)
            if (s->imgs[i]->stamp < s->imgs[old]->stamp) old = i;
        free_img(s, old);
    }
    ImgData *im = xcalloc(1, sizeof *im);
    im->id = id;
    im->number = number;
    im->serial = ++s->next_serial;
    im->w = w;
    im->h = h;
    im->rgba = rgba;
    im->stamp = ++s->clock;
    s->imgs = xrealloc(s->imgs, sizeof(ImgData *) * (size_t)(s->nimg + 1));
    s->imgs[s->nimg++] = im;
    s->bytes += sz;
    return im;
}

static Placement *add_placement(Term *t, ImgData *im)
{
    ImageStore *s = &t->img;
    s->pl = xrealloc(s->pl, sizeof(Placement) * (size_t)(s->npl + 1));
    Placement *p = &s->pl[s->npl++];
    memset(p, 0, sizeof *p);
    p->img = im;
    p->line = (int64_t)t->sb_pushed + t->cur.y;
    p->col = t->cur.x;
    p->alt = t->alt_active;
    p->sw = im->w;
    p->sh = im->h;
    p->cell_w = t->cell_w > 0 ? t->cell_w : 8;
    p->cell_h = t->cell_h > 0 ? t->cell_h : 16;
    im->stamp = ++s->clock;
    t->dirty = 1;
    return p;
}

void image_store_free(ImageStore *s)
{
    for (int i = 0; i < s->nimg; i++) { free(s->imgs[i]->rgba); free(s->imgs[i]); }
    free(s->imgs);
    free(s->pl);
    buf_free(&s->chunk);
    memset(s, 0, sizeof *s);
}

static int referenced(ImageStore *s, ImgData *im)
{
    for (int i = 0; i < s->npl; i++)
        if (s->pl[i].img == im) return 1;
    return 0;
}

void image_gc(Term *t)
{
    ImageStore *s = &t->img;
    int64_t first = (int64_t)t->sb_pushed - t->sb_count;
    int k = 0;
    for (int i = 0; i < s->npl; i++) {
        Placement *p = &s->pl[i];
        if (!p->alt && p->line + p->rows <= first) continue;
        s->pl[k++] = *p;
    }
    s->npl = k;
    for (int i = s->nimg - 1; i >= 0; i--)
        if (!s->imgs[i]->id && !referenced(s, s->imgs[i])) free_img(s, i);
}

void image_clear(Term *t, int what)
{
    ImageStore *s = &t->img;
    int k = 0;
    int64_t screen_top = (int64_t)t->sb_pushed;
    for (int i = 0; i < s->npl; i++) {
        Placement *p = &s->pl[i];
        int drop = 0;
        switch (what) {
        case IMG_CLEAR_ALL: drop = 1; break;
        case IMG_CLEAR_ALT: drop = p->alt; break;
        case IMG_CLEAR_HISTORY: drop = !p->alt && p->line < screen_top; break;
        case IMG_CLEAR_SCREEN: drop = p->alt == t->alt_active && p->line + p->rows > screen_top; break;
        }
        if (!drop) s->pl[k++] = *p;
        else t->dirty = 1;
    }
    s->npl = k;
    image_gc(t);
}

static void advance_cursor(Term *t, int rows, int cols, int after)
{
    for (int i = 0; i < rows - (after ? 1 : 0); i++) term_linefeed(t);
    if (after) t->cur.x = MIN(t->cur.x + cols, t->cols - 1);
    t->cur.wrapnext = 0;
}

static uint32_t hls_to_rgb(int h, int l, int s)
{
    double H = ((h + 240) % 360) / 360.0, L = l / 100.0, S = s / 100.0;
    double q = L < 0.5 ? L * (1 + S) : L + S - L * S, p = 2 * L - q;
    double c[3];
    for (int i = 0; i < 3; i++) {
        double tt = H + (1 - i) / 3.0;
        if (tt < 0) tt += 1;
        if (tt > 1) tt -= 1;
        double v = tt < 1 / 6.0 ? p + (q - p) * 6 * tt : tt < 0.5 ? q : tt < 2 / 3.0 ? p + (q - p) * (2 / 3.0 - tt) * 6 : p;
        if (S == 0) v = L;
        c[i] = v;
    }
    return (uint32_t)(c[0] * 255 + 0.5) << 16 | (uint32_t)(c[1] * 255 + 0.5) << 8 | (uint32_t)(c[2] * 255 + 0.5);
}

static const uint32_t vt340[16] = {
    0x000000, 0x3333cc, 0xcc2121, 0x33cc33, 0xcc33cc, 0x33cccc, 0xcccc33, 0x878787,
    0x424242, 0x545499, 0x994242, 0x549954, 0x995499, 0x549999, 0x999954, 0xcccccc,
};

uint8_t *sixel_decode(const char *d, size_t len, int *ow, int *oh)
{
    uint32_t pal[256];
    for (int i = 0; i < 256; i++) pal[i] = vt340[i % 16];
    int cap_w = 0, cap_h = 0;
    uint8_t *px = NULL;
    int x = 0, y = 0, maxx = 0, maxy = 0, color = 0, rw = 0, rh = 0;
    size_t i = 0;

#define NUM(v) do { v = 0; while (i < len && d[i] >= '0' && d[i] <= '9') { if (v < 100000) v = v * 10 + (d[i] - '0'); i++; } } while (0)

    while (i < len) {
        char c = d[i];
        if (c == '"') {
            i++;
            int a[4] = {0};
            for (int k = 0; k < 4; k++) {
                NUM(a[k]);
                if (i < len && d[i] == ';') i++; else break;
            }
            int w = MIN(a[2], IMAGE_MAXDIM), h = MIN(a[3], IMAGE_MAXDIM);
            rw = w;
            rh = h;
            if (w > cap_w || h > cap_h) {
                uint8_t *n = xcalloc((size_t)MAX(w, cap_w) * (size_t)MAX(h, cap_h), 4);
                for (int r = 0; r < cap_h; r++) memcpy(n + (size_t)r * (size_t)MAX(w, cap_w) * 4, px + (size_t)r * (size_t)cap_w * 4, (size_t)cap_w * 4);
                free(px);
                px = n;
                cap_w = MAX(w, cap_w);
                cap_h = MAX(h, cap_h);
            }
        } else if (c == '#') {
            i++;
            int pc, a[4] = {0}, na = 0;
            NUM(pc);
            while (i < len && d[i] == ';' && na < 4) { i++; NUM(a[na]); na++; }
            color = pc & 255;
            if (na >= 4) {
                if (a[0] == 2) pal[color] = (uint32_t)(MIN(a[1], 100) * 255 / 100) << 16 | (uint32_t)(MIN(a[2], 100) * 255 / 100) << 8 | (uint32_t)(MIN(a[3], 100) * 255 / 100);
                else if (a[0] == 1) pal[color] = hls_to_rgb(a[1], MIN(a[2], 100), MIN(a[3], 100));
            }
        } else if (c == '$') { x = 0; i++; }
        else if (c == '-') { x = 0; y += 6; i++; }
        else if (c == '!' || (c >= '?' && c <= '~')) {
            int rep = 1;
            if (c == '!') {
                i++;
                NUM(rep);
                if (i >= len) break;
                c = d[i];
                if (c < '?' || c > '~') continue;
                rep = MAX(rep, 1);
            }
            i++;
            int bits = c - '?';
            if (x + rep > IMAGE_MAXDIM || y + 6 > IMAGE_MAXDIM) { x += rep; continue; }
            if (x + rep > cap_w || y + 6 > cap_h) {
                int nw = MAX(cap_w, x + rep), nh = MAX(cap_h, y + 6);
                if (nw > cap_w) nw = MAX(nw, cap_w * 2);
                if (nh > cap_h) nh = MAX(nh, cap_h * 2);
                nw = MIN(nw, IMAGE_MAXDIM);
                nh = MIN(nh, IMAGE_MAXDIM);
                uint8_t *n = xcalloc((size_t)nw * (size_t)nh, 4);
                for (int r = 0; r < cap_h; r++) memcpy(n + (size_t)r * (size_t)nw * 4, px + (size_t)r * (size_t)cap_w * 4, (size_t)cap_w * 4);
                free(px);
                px = n;
                cap_w = nw;
                cap_h = nh;
            }
            if (bits) {
                uint32_t col = pal[color];
                for (int b = 0; b < 6; b++) {
                    if (!(bits & (1 << b))) continue;
                    uint8_t *p = px + ((size_t)(y + b) * (size_t)cap_w + (size_t)x) * 4;
                    for (int r = 0; r < rep; r++, p += 4) {
                        p[0] = (uint8_t)(col >> 16); p[1] = (uint8_t)(col >> 8); p[2] = (uint8_t)col; p[3] = 255;
                    }
                    maxy = MAX(maxy, y + b + 1);
                }
            }
            x += rep;
            maxx = MAX(maxx, x);
        } else {
            i++;
        }
    }
#undef NUM
    if (rw > 0 && rw < maxx) maxx = rw;
    if (rh > 0 && rh < maxy) maxy = rh;
    if (!px || maxx == 0 || maxy == 0) { free(px); return NULL; }
    uint8_t *out = xmalloc((size_t)maxx * (size_t)maxy * 4);
    for (int r = 0; r < maxy; r++) memcpy(out + (size_t)r * (size_t)maxx * 4, px + (size_t)r * (size_t)cap_w * 4, (size_t)maxx * 4);
    free(px);
    *ow = maxx;
    *oh = maxy;
    return out;
}

void image_sixel(Term *t, const int *params, int n, const char *data, size_t len)
{
    (void)params; (void)n;
    int w, h;
    uint8_t *rgba = sixel_decode(data, len, &w, &h);
    if (!rgba) return;
    ImgData *im = add_img(t, rgba, w, h, 0, 0);
    Placement *p = add_placement(t, im);
    int cw = p->cell_w, ch = p->cell_h;
    p->cols = (w + cw - 1) / cw;
    p->rows = (h + ch - 1) / ch;
    p->dw = w;
    p->dh = h;
    for (int r = 0; r < p->rows && t->cur.y + r < t->rows; r++) {
        Line *l = t->screen[t->cur.y + r];
        for (int c = t->cur.x; c < t->cur.x + p->cols && c < l->len; c++) memset(&l->c[c], 0, sizeof(Cell));
    }
    advance_cursor(t, p->rows, p->cols, 0);
}

typedef struct {
    char     a, t, o, d;
    int      f, s, v, x, y, w, h, c, r, z, C, m, q, S, O;
    uint32_t i, I, p;
} KCtrl;

static void parse_ctrl(const char *s, KCtrl *k)
{
    memset(k, 0, sizeof *k);
    k->a = 't';
    k->t = 'd';
    k->f = 32;
    k->d = 'a';
    while (*s && *s != ';') {
        char key = *s++;
        if (*s != '=') break;
        s++;
        const char *v = s;
        while (*s && *s != ',' && *s != ';') s++;
        long num = strtol(v, NULL, 10);
        switch (key) {
        case 'a': k->a = *v; break;
        case 't': k->t = *v; break;
        case 'o': k->o = *v; break;
        case 'd': k->d = *v; break;
        case 'f': k->f = (int)num; break;
        case 's': k->s = (int)num; break;
        case 'v': k->v = (int)num; break;
        case 'S': k->S = (int)num; break;
        case 'O': k->O = (int)num; break;
        case 'x': k->x = (int)num; break;
        case 'y': k->y = (int)num; break;
        case 'w': k->w = (int)num; break;
        case 'h': k->h = (int)num; break;
        case 'c': k->c = (int)num; break;
        case 'r': k->r = (int)num; break;
        case 'z': k->z = (int)num; break;
        case 'C': k->C = (int)num; break;
        case 'm': k->m = (int)num; break;
        case 'q': k->q = (int)num; break;
        case 'i': k->i = (uint32_t)strtoul(v, NULL, 10); break;
        case 'I': k->I = (uint32_t)strtoul(v, NULL, 10); break;
        case 'p': k->p = (uint32_t)strtoul(v, NULL, 10); break;
        default: break;
        }
        if (*s == ',') s++;
    }
}

static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void b64_append(Buf *out, const char *s, size_t n)
{
    static int8_t rev[256];
    static int init;
    if (!init) {
        memset(rev, -1, sizeof rev);
        for (int i = 0; i < 64; i++) rev[(unsigned char)b64[i]] = (int8_t)i;
        init = 1;
    }
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        int v = rev[(unsigned char)s[i]];
        if (v < 0) continue;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            uint8_t byte = (uint8_t)(acc >> bits);
            buf_push(out, &byte, 1);
        }
    }
}

static void reply(Term *t, const KCtrl *k, const char *msg)
{
    if (!k->i && !k->I) return;
    int ok = !strcmp(msg, "OK");
    if ((ok && k->q >= 1) || (!ok && k->q >= 2)) return;
    char buf[256];
    int n = snprintf(buf, sizeof buf, "\033_G");
    if (k->i) n += snprintf(buf + n, sizeof buf - (size_t)n, "i=%u", k->i);
    if (k->I) n += snprintf(buf + n, sizeof buf - (size_t)n, "%sI=%u", k->i ? "," : "", k->I);
    if (k->p) n += snprintf(buf + n, sizeof buf - (size_t)n, ",p=%u", k->p);
    n += snprintf(buf + n, sizeof buf - (size_t)n, ";%s\033\\", msg);
    term_respond(t, buf, (size_t)MIN(n, (int)sizeof buf - 1));
}

static uint8_t *inflate_all(const uint8_t *in, size_t n, size_t *outn)
{
    z_stream zs;
    memset(&zs, 0, sizeof zs);
    if (inflateInit(&zs) != Z_OK) return NULL;
    size_t cap = n * 4 + 1024, len = 0;
    uint8_t *out = xmalloc(cap);
    zs.next_in = (Bytef *)in;
    zs.avail_in = (uInt)n;
    int r;
    do {
        if (len == cap) {
            if (cap > ((size_t)IMAGE_MAXDIM * IMAGE_MAXDIM * 4)) { free(out); inflateEnd(&zs); return NULL; }
            cap *= 2;
            out = xrealloc(out, cap);
        }
        zs.next_out = out + len;
        zs.avail_out = (uInt)(cap - len);
        r = inflate(&zs, Z_NO_FLUSH);
        len = cap - zs.avail_out;
    } while (r == Z_OK);
    inflateEnd(&zs);
    if (r != Z_STREAM_END) { free(out); return NULL; }
    *outn = len;
    return out;
}

static uint8_t *decode_png(const uint8_t *d, size_t n, int *w, int *h)
{
    png_image img;
    memset(&img, 0, sizeof img);
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&img, d, n)) return NULL;
    if (img.width > IMAGE_MAXDIM || img.height > IMAGE_MAXDIM) { png_image_free(&img); return NULL; }
    img.format = PNG_FORMAT_RGBA;
    uint8_t *px = xmalloc(PNG_IMAGE_SIZE(img));
    if (!png_image_finish_read(&img, NULL, px, 0, NULL)) { free(px); return NULL; }
    *w = (int)img.width;
    *h = (int)img.height;
    return px;
}

static uint8_t *load_medium(const KCtrl *k, Buf *payload, size_t *n, const char **err)
{
    if (k->t == 'd') {
        *n = payload->len;
        uint8_t *d = xmalloc(payload->len + 1);
        memcpy(d, payload->data, payload->len);
        return d;
    }
    if (k->t != 'f' && k->t != 't') { *err = "EINVAL:unsupported transmission medium"; return NULL; }
    char path[4096];
    size_t pl = MIN(payload->len, sizeof path - 1);
    memcpy(path, payload->data, pl);
    path[pl] = 0;
    if (k->t == 't' && !strstr(path, "tty-graphics-protocol")) { *err = "EPERM:not a temporary file"; return NULL; }
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) { *err = "EBADF:cannot open file"; return NULL; }
    struct stat st;
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size > (off_t)IMAGE_QUOTA) {
        close(fd);
        *err = "EINVAL:not a regular file";
        return NULL;
    }
    size_t off = (size_t)k->O, want = k->S ? (size_t)k->S : (size_t)st.st_size - MIN(off, (size_t)st.st_size);
    uint8_t *d = xmalloc(want + 1);
    ssize_t r = pread(fd, d, want, (off_t)off);
    close(fd);
    if (k->t == 't') unlink(path);
    if (r < 0) { free(d); *err = "EBADF:read failed"; return NULL; }
    *n = (size_t)r;
    return d;
}

static uint8_t *decode_image(const KCtrl *k, Buf *payload, int *w, int *h, const char **err)
{
    size_t n = 0;
    uint8_t *d = load_medium(k, payload, &n, err);
    if (!d) return NULL;
    if (k->o == 'z') {
        size_t m;
        uint8_t *z = inflate_all(d, n, &m);
        free(d);
        if (!z) { *err = "EINVAL:zlib decompression failed"; return NULL; }
        d = z;
        n = m;
    }
    uint8_t *px = NULL;
    if (k->f == 100) {
        px = decode_png(d, n, w, h);
        if (!px) *err = "EBADPNG:could not decode PNG";
    } else if (k->f == 24 || k->f == 32) {
        int bpp = k->f / 8;
        if (k->s <= 0 || k->v <= 0 || k->s > IMAGE_MAXDIM || k->v > IMAGE_MAXDIM ||
            n < (size_t)k->s * (size_t)k->v * (size_t)bpp) {
            *err = "ENODATA:insufficient image data";
        } else {
            size_t npx = (size_t)k->s * (size_t)k->v;
            px = xmalloc(npx * 4);
            for (size_t i = 0; i < npx; i++) {
                px[i * 4] = d[i * bpp];
                px[i * 4 + 1] = d[i * bpp + 1];
                px[i * 4 + 2] = d[i * bpp + 2];
                px[i * 4 + 3] = bpp == 4 ? d[i * bpp + 3] : 255;
            }
            *w = k->s;
            *h = k->v;
        }
    } else {
        *err = "EINVAL:unsupported format";
    }
    free(d);
    if (px) premultiply(px, (size_t)*w * (size_t)*h);
    return px;
}

static ImgData *find_img(Term *t, uint32_t id, uint32_t number)
{
    ImageStore *s = &t->img;
    for (int i = s->nimg - 1; i >= 0; i--) {
        if (id && s->imgs[i]->id == id) return s->imgs[i];
        if (!id && number && s->imgs[i]->number == number) return s->imgs[i];
    }
    return NULL;
}

static void display(Term *t, ImgData *im, const KCtrl *k)
{
    ImageStore *s = &t->img;
    if (k->p) {
        int j = 0;
        for (int i = 0; i < s->npl; i++)
            if (!(s->pl[i].img == im && s->pl[i].pid == k->p)) s->pl[j++] = s->pl[i];
        s->npl = j;
    }
    Placement *p = add_placement(t, im);
    p->pid = k->p;
    p->z = k->z;
    p->sx = CLAMP(k->x, 0, im->w - 1);
    p->sy = CLAMP(k->y, 0, im->h - 1);
    p->sw = k->w > 0 ? MIN(k->w, im->w - p->sx) : im->w - p->sx;
    p->sh = k->h > 0 ? MIN(k->h, im->h - p->sy) : im->h - p->sy;
    int cw = p->cell_w, ch = p->cell_h;
    if (k->c > 0 && k->r > 0) { p->cols = k->c; p->rows = k->r; p->dw = k->c * cw; p->dh = k->r * ch; }
    else if (k->c > 0) { p->cols = k->c; p->dw = k->c * cw; p->dh = p->dw * p->sh / MAX(p->sw, 1); p->rows = (p->dh + ch - 1) / ch; }
    else if (k->r > 0) { p->rows = k->r; p->dh = k->r * ch; p->dw = p->dh * p->sw / MAX(p->sh, 1); p->cols = (p->dw + cw - 1) / cw; }
    else { p->dw = p->sw; p->dh = p->sh; p->cols = (p->dw + cw - 1) / cw; p->rows = (p->dh + ch - 1) / ch; }
    p->cols = MAX(p->cols, 1);
    p->rows = MAX(p->rows, 1);
    if (!k->C) advance_cursor(t, p->rows, p->cols, 1);
}

static void delete_images(Term *t, const KCtrl *k)
{
    ImageStore *s = &t->img;
    char d = k->d ? k->d : 'a';
    int free_data = d >= 'A' && d <= 'Z';
    char dl = (char)(free_data ? d - 'A' + 'a' : d);
    int j = 0;
    for (int i = 0; i < s->npl; i++) {
        Placement *p = &s->pl[i];
        int del = 0;
        switch (dl) {
        case 'i': del = p->img->id == k->i && (!k->p || p->pid == k->p); break;
        case 'n': del = p->img->number == k->I && (!k->p || p->pid == k->p); break;
        case 'c': {
            int64_t cl = (int64_t)t->sb_pushed + t->cur.y;
            del = cl >= p->line && cl < p->line + p->rows && t->cur.x >= p->col && t->cur.x < p->col + p->cols;
            break;
        }
        case 'z': del = p->z == k->z; break;
        default:
            del = p->alt == t->alt_active && p->line + p->rows > (int64_t)t->sb_pushed;
            break;
        }
        if (!del) s->pl[j++] = *p;
    }
    s->npl = j;
    if (free_data) {
        for (int i = s->nimg - 1; i >= 0; i--)
            if (!referenced(s, s->imgs[i]) && (dl == 'a' || (dl == 'i' && s->imgs[i]->id == k->i) ||
                                                (dl == 'n' && s->imgs[i]->number == k->I) || !s->imgs[i]->id))
                free_img(s, i);
    }
    image_gc(t);
    t->dirty = 1;
}

void image_kitty(Term *t, const char *data, size_t len)
{
    if (len < 1 || data[0] != 'G') return;
    ImageStore *s = &t->img;
    const char *ctrl = data + 1;
    const char *semi = memchr(ctrl, ';', len - 1);
    const char *payload = semi ? semi + 1 : data + len;
    size_t plen = (size_t)(data + len - payload);

    KCtrl k;
    if (s->chunking) {
        KCtrl cont;
        char tmp[128];
        size_t cl = MIN((size_t)(semi ? semi - ctrl : (long)(len - 1)), sizeof tmp - 1);
        memcpy(tmp, ctrl, cl);
        tmp[cl] = 0;
        parse_ctrl(tmp, &cont);
        b64_append(&s->chunk, payload, plen);
        if (s->chunk.len > IMAGE_QUOTA) { s->chunking = 0; s->chunk.len = 0; return; }
        if (cont.m) return;
        s->chunking = 0;
        parse_ctrl(s->ctrl, &k);
    } else {
        size_t cl = MIN((size_t)(semi ? semi - ctrl : (long)(len - 1)), sizeof s->ctrl - 1);
        memcpy(s->ctrl, ctrl, cl);
        s->ctrl[cl] = 0;
        parse_ctrl(s->ctrl, &k);
        s->chunk.len = 0;
        b64_append(&s->chunk, payload, plen);
        if (k.m) { s->chunking = 1; return; }
    }

    if (k.a == 'd') { delete_images(t, &k); return; }
    if (k.a == 'p') {
        ImgData *im = find_img(t, k.i, k.I);
        if (!im) { reply(t, &k, "ENOENT:image not found"); return; }
        display(t, im, &k);
        reply(t, &k, "OK");
        return;
    }
    if (k.a != 't' && k.a != 'T' && k.a != 'q') {
        reply(t, &k, "EINVAL:unsupported action");
        return;
    }
    const char *err = NULL;
    int w = 0, h = 0;
    uint8_t *px = decode_image(&k, &s->chunk, &w, &h, &err);
    s->chunk.len = 0;
    if (!px) { reply(t, &k, err ? err : "EINVAL"); return; }
    if (k.a == 'q') { free(px); reply(t, &k, "OK"); return; }
    uint32_t id = k.i;
    if (!id) {
        do id = ++s->next_id | 0x80000000u; while (find_img(t, id, 0));
        if (k.I) k.i = id;
    }
    ImgData *im = add_img(t, px, w, h, id, k.I);
    if (k.a == 'T') display(t, im, &k);
    reply(t, &k, "OK");
    if (!k.i && !k.I) { }
}
