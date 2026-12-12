#include "icon.h"

#include <png.h>
#include <stdlib.h>
#include <string.h>

#ifndef LOGO_PATH
#define LOGO_PATH "docs/logo.png"
#endif

__asm__(".section .rodata\n"
        ".global lw_logo_png\n"
        ".type lw_logo_png, @object\n"
        ".balign 16\n"
        "lw_logo_png:\n"
        ".incbin \"" LOGO_PATH "\"\n"
        ".global lw_logo_png_end\n"
        "lw_logo_png_end:\n"
        ".previous\n");

extern const unsigned char lw_logo_png[];
extern const unsigned char lw_logo_png_end[];

void icon_set(SDL_Window *win)
{
    png_image img;
    memset(&img, 0, sizeof img);
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&img, lw_logo_png, (size_t)(lw_logo_png_end - lw_logo_png))) return;
    img.format = PNG_FORMAT_RGBA;
    unsigned char *px = malloc(PNG_IMAGE_SIZE(img));
    if (!px) {
        png_image_free(&img);
        return;
    }
    if (png_image_finish_read(&img, NULL, px, 0, NULL)) {
        SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(px, (int)img.width, (int)img.height, 32,
                                                            (int)img.width * 4, SDL_PIXELFORMAT_RGBA32);
        if (s) {
            SDL_SetWindowIcon(win, s);
            SDL_FreeSurface(s);
        }
    }
    free(px);
}
