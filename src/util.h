#ifndef LW_UTIL_H
#define LW_UTIL_H

#include <stddef.h>
#include <stdint.h>

#define MIN(a,b) ((a) < (b) ? (a) : (b))
#define MAX(a,b) ((a) > (b) ? (a) : (b))
#define CLAMP(x,lo,hi) ((x) < (lo) ? (lo) : (x) > (hi) ? (hi) : (x))
#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

void  lw_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void  lw_die(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);

int   utf8_encode(uint32_t cp, char *out);
int   lw_wcwidth(uint32_t cp);
uint64_t now_ms(void);

typedef struct { char *data; size_t len, cap; } Buf;
void buf_push(Buf *b, const void *d, size_t n);
void buf_pushs(Buf *b, const char *s);
void buf_free(Buf *b);

int parse_color(const char *s, uint32_t *out);

#endif
