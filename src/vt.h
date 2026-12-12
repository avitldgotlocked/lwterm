#ifndef LW_VT_H
#define LW_VT_H

#include <stddef.h>
#include <stdint.h>
#include "util.h"

#define VT_MAX_PARAMS 32
#define VT_MAX_INTER  4
#define VT_MAX_STRING (64u << 20)

typedef struct {
    int      state;
    uint32_t cp;
    int      need;
    int      params[VT_MAX_PARAMS];
    uint32_t submask;
    int      nparams;
    int      have_param;
    char     inter[VT_MAX_INTER];
    int      ninter;
    char     priv;
    char     dcs_final;
    Buf      str;
    int      str_overflow;
} VtParser;

struct Term;
void vt_init(VtParser *p);
void vt_free(VtParser *p);
void vt_feed(struct Term *t, const uint8_t *buf, size_t len);

static inline int vt_param(const int *params, int n, int i, int def)
{
    return (i < n && params[i] > 0) ? params[i] : def;
}

#endif
