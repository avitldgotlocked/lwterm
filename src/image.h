#ifndef LW_IMAGE_H
#define LW_IMAGE_H

#include <stddef.h>
#include <stdint.h>
#include "util.h"

#define IMAGE_QUOTA  (320u << 20)
#define IMAGE_MAXDIM 10000

typedef struct {
    uint32_t id;
    uint32_t number;
    uint32_t serial;
    int      w, h;
    uint8_t *rgba;
    uint64_t stamp;
} ImgData;

typedef struct {
    ImgData *img;
    uint32_t pid;
    int64_t  line;
    int      col;
    int      cols, rows;
    int      dw, dh;
    int      cell_w, cell_h;
    int      sx, sy, sw, sh;
    int      z;
    int      alt;
} Placement;

typedef struct {
    ImgData  **imgs;
    int        nimg;
    Placement *pl;
    int        npl;
    uint32_t   next_serial, next_id;
    uint64_t   clock;
    size_t     bytes;
    Buf        chunk;
    char       ctrl[512];
    int        chunking;
} ImageStore;

struct Term;
void image_store_free(ImageStore *s);
void image_sixel(struct Term *t, const int *params, int n, const char *data, size_t len);
void image_kitty(struct Term *t, const char *data, size_t len);
void image_gc(struct Term *t);
enum { IMG_CLEAR_ALL, IMG_CLEAR_ALT, IMG_CLEAR_HISTORY, IMG_CLEAR_SCREEN };
void image_clear(struct Term *t, int what);

uint8_t *sixel_decode(const char *data, size_t len, int *w, int *h);

#endif
