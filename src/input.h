#ifndef LW_INPUT_H
#define LW_INPUT_H

#include <stdint.h>
#include "term.h"

enum { MB_LEFT = 0, MB_MIDDLE = 1, MB_RIGHT = 2, MB_NONE = 3, MB_WHEEL_UP = 64, MB_WHEEL_DOWN = 65,
       MB_WHEEL_LEFT = 66, MB_WHEEL_RIGHT = 67 };
enum { ME_PRESS, ME_RELEASE, ME_MOTION };

int input_key(Term *t, int32_t sdl_key, int mods, char *out, int *text_follows);

int input_key_kitty(Term *t, int32_t sdl_key, int mods, int event, char *out, int *text_follows);

int input_mouse(Term *t, int button, int event, int col, int row, int mods, char *out);

#endif
