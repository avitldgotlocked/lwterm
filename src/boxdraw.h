#ifndef LW_BOXDRAW_H
#define LW_BOXDRAW_H

#include <stdint.h>

enum { UL_SPRITE_CURLY = 3, UL_SPRITE_DOTTED = 4, UL_SPRITE_DASHED = 5 };

int  boxdraw_handles(uint32_t cp);
int  boxdraw_render(uint32_t cp, int w, int h, int thickness, uint8_t *alpha);
void sprite_underline(int style, int w, int h, int thickness, uint8_t *alpha);

#endif
