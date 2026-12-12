#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "util.h"

#include <ctype.h>
#include <locale.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>

void lw_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("lwterm: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

void lw_die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("lwterm: fatal: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) lw_die("out of memory");
    return p;
}

void *xcalloc(size_t n, size_t sz)
{
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) lw_die("out of memory");
    return p;
}

void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) lw_die("out of memory");
    return p;
}

char *xstrdup(const char *s)
{
    if (!s) return NULL;
    char *d = strdup(s);
    if (!d) lw_die("out of memory");
    return d;
}

int utf8_encode(uint32_t cp, char *o)
{
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        o[2] = (char)(0x80 | (cp & 0x3F)); return 3;
    }
    o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static const uint32_t wide_extra[][2] = {
    {0x1F300, 0x1F64F}, {0x1F680, 0x1F6FF}, {0x1F900, 0x1F9FF}, {0x1FA70, 0x1FAFF},
};

int lw_wcwidth(uint32_t cp)
{
    static int init;
    if (!init) {
        const char *cur = setlocale(LC_CTYPE, NULL);
        if (!cur || (!strstr(cur, "UTF-8") && !strstr(cur, "utf8") && !strstr(cur, "UTF8")))
            if (!setlocale(LC_CTYPE, "C.UTF-8")) setlocale(LC_CTYPE, "");
        init = 1;
    }
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return -1;
    if (cp < 0x7F) return 1;
    for (size_t i = 0; i < ARRAY_LEN(wide_extra); i++)
        if (cp >= wide_extra[i][0] && cp <= wide_extra[i][1]) return 2;
    int w = wcwidth((wchar_t)cp);
    if (w < 0) {
        return 1;
    }
    return w;
}

uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

void buf_push(Buf *b, const void *d, size_t n)
{
    if (b->len + n > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 256;
        while (nc < b->len + n) nc *= 2;
        b->data = xrealloc(b->data, nc);
        b->cap = nc;
    }
    memcpy(b->data + b->len, d, n);
    b->len += n;
}

void buf_pushs(Buf *b, const char *s) { buf_push(b, s, strlen(s)); }

void buf_free(Buf *b)
{
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = tolower(c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int parse_comp(const char *s, int n, int *out)
{
    if (n < 1 || n > 4) return 0;
    unsigned v = 0;
    for (int i = 0; i < n; i++) {
        int h = hexval((unsigned char)s[i]);
        if (h < 0) return 0;
        v = v * 16 + (unsigned)h;
    }
    unsigned max = (1u << (4 * n)) - 1;
    *out = (int)((v * 255 + max / 2) / max);
    return 1;
}

int parse_color(const char *s, uint32_t *out)
{
    if (!s) return 0;
    if (s[0] == '#' || (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))) {
        s += s[0] == '#' ? 1 : 2;
        size_t n = strlen(s);
        if (n != 3 && n != 6 && n != 9 && n != 12) return 0;
        int k = (int)n / 3, r, g, b;
        if (!parse_comp(s, k, &r) || !parse_comp(s + k, k, &g) || !parse_comp(s + 2 * k, k, &b))
            return 0;
        if (n == 3) { }
        *out = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        return 1;
    }
    if (!strncmp(s, "rgb:", 4)) {
        s += 4;
        int comp[3];
        for (int i = 0; i < 3; i++) {
            const char *e = s;
            while (*e && *e != '/') e++;
            if (!parse_comp(s, (int)(e - s), &comp[i])) return 0;
            if (i < 2 && *e != '/') return 0;
            s = *e ? e + 1 : e;
        }
        *out = ((uint32_t)comp[0] << 16) | ((uint32_t)comp[1] << 8) | (uint32_t)comp[2];
        return 1;
    }
    return 0;
}
