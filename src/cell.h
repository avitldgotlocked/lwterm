#ifndef LW_CELL_H
#define LW_CELL_H

#include <stdint.h>

#define COLOR_KIND(c)     ((c) >> 24)
#define COLOR_DEFAULT     0x00000000u
#define COLOR_PALETTE(i)  (0x01000000u | (uint32_t)(i))
#define COLOR_RGB(r,g,b)  (0x02000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define CK_DEFAULT 0
#define CK_PALETTE 1
#define CK_RGB     2

#define CH_CLUSTER 0x80000000u

enum {
    ATTR_BOLD        = 1 << 0,
    ATTR_DIM         = 1 << 1,
    ATTR_ITALIC      = 1 << 2,
    ATTR_BLINK       = 1 << 3,
    ATTR_INVERSE     = 1 << 4,
    ATTR_HIDDEN      = 1 << 5,
    ATTR_STRIKE      = 1 << 6,
    ATTR_WIDE        = 1 << 7,
    ATTR_WIDE_SPACER = 1 << 8,
    ATTR_UL_SHIFT    = 9,
    ATTR_UL_MASK     = 7 << 9,
    ATTR_OVERLINE    = 1 << 12,
};

enum { UL_NONE, UL_SINGLE, UL_DOUBLE, UL_CURLY, UL_DOTTED, UL_DASHED };

#define ATTR_UL(a)        (((a) & ATTR_UL_MASK) >> ATTR_UL_SHIFT)

typedef struct {
    uint32_t ch;
    uint32_t fg;
    uint32_t bg;
    uint32_t ulc;
    uint16_t attr;
    uint16_t link;
} Cell;

enum {
    LINE_WRAPPED = 1 << 0,
    LINE_PROMPT  = 1 << 1,
};

typedef struct {
    uint16_t len;
    uint16_t flags;
    Cell     c[];
} Line;

static inline int cell_is_blank(const Cell *c)
{
    return (c->ch == 0 || c->ch == ' ') && COLOR_KIND(c->bg) == CK_DEFAULT &&
           !(c->attr & (ATTR_INVERSE | ATTR_UL_MASK | ATTR_STRIKE));
}

#endif
