#include "input.h"
#include "config.h"
#include "util.h"

#include <SDL.h>
#include <stdio.h>
#include <string.h>

static int xterm_mod(int mods)
{
    int m = 1;
    if (mods & MOD_SHIFT) m += 1;
    if (mods & MOD_ALT) m += 2;
    if (mods & MOD_CTRL) m += 4;
    if (mods & MOD_SUPER) m += 8;
    return m;
}

static int letter_key(char letter, int mods, int ss3, char *out)
{
    int m = xterm_mod(mods);
    if (m > 1) return sprintf(out, "\033[1;%d%c", m, letter);
    if (ss3) return sprintf(out, "\033O%c", letter);
    return sprintf(out, "\033[%c", letter);
}

static int tilde_key(int num, int mods, char *out)
{
    int m = xterm_mod(mods);
    if (m > 1) return sprintf(out, "\033[%d;%d~", num, m);
    return sprintf(out, "\033[%d~", num);
}

static char shifted(char c)
{
    if (c >= 'a' && c <= 'z') return (char)(c - 32);
    static const char from[] = "1234567890-=[]\\;',./`";
    static const char to[] = "!@#$%^&*()_+{}|:\"<>?~";
    const char *p = strchr(from, c);
    return p ? to[p - from] : c;
}

int input_key(Term *t, int32_t key, int mods, char *out, int *text_follows)
{
    int app = (t->modes & MODE_APPCURSOR) != 0;
    int meta = (mods & MOD_ALT) != 0;
    int n = 0;
    *text_follows = 0;

    switch (key) {
    case SDLK_UP: return letter_key('A', mods, app, out);
    case SDLK_DOWN: return letter_key('B', mods, app, out);
    case SDLK_RIGHT: return letter_key('C', mods, app, out);
    case SDLK_LEFT: return letter_key('D', mods, app, out);
    case SDLK_HOME: return letter_key('H', mods, app, out);
    case SDLK_END: return letter_key('F', mods, app, out);
    case SDLK_F1: return letter_key('P', mods, 1, out);
    case SDLK_F2: return letter_key('Q', mods, 1, out);
    case SDLK_F3: return letter_key('R', mods, 1, out);
    case SDLK_F4: return letter_key('S', mods, 1, out);
    case SDLK_F5: return tilde_key(15, mods, out);
    case SDLK_F6: return tilde_key(17, mods, out);
    case SDLK_F7: return tilde_key(18, mods, out);
    case SDLK_F8: return tilde_key(19, mods, out);
    case SDLK_F9: return tilde_key(20, mods, out);
    case SDLK_F10: return tilde_key(21, mods, out);
    case SDLK_F11: return tilde_key(23, mods, out);
    case SDLK_F12: return tilde_key(24, mods, out);
    case SDLK_INSERT: return tilde_key(2, mods, out);
    case SDLK_DELETE: return tilde_key(3, mods, out);
    case SDLK_PAGEUP: return tilde_key(5, mods, out);
    case SDLK_PAGEDOWN: return tilde_key(6, mods, out);
    case SDLK_BACKSPACE:
        if (meta) out[n++] = '\033';
        out[n++] = (mods & MOD_CTRL) ? 0x08 : 0x7F;
        return n;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        if (key == SDLK_KP_ENTER && (t->modes & MODE_APPKEYPAD)) return sprintf(out, "\033OM");
        if (meta) out[n++] = '\033';
        out[n++] = '\r';
        if (t->modes & MODE_LNM) out[n++] = '\n';
        return n;
    case SDLK_TAB:
        if (mods & MOD_SHIFT) return sprintf(out, "\033[Z");
        if (meta) out[n++] = '\033';
        out[n++] = '\t';
        return n;
    case SDLK_ESCAPE:
        if (meta) out[n++] = '\033';
        out[n++] = '\033';
        return n;
    default: break;
    }

    if (key >= 0x20 && key < 0x7F && (mods & (MOD_CTRL | MOD_ALT))) {
        char c = (char)key;
        char ctl = 0;
        int has_ctl = 0;
        if (mods & MOD_CTRL) {
            has_ctl = 1;
            if (c >= 'a' && c <= 'z') ctl = (char)(c - 'a' + 1);
            else switch (c) {
                case ' ': case '2': case '@': ctl = 0; break;
                case '[': case '3': ctl = 0x1B; break;
                case '\\': case '4': ctl = 0x1C; break;
                case ']': case '5': ctl = 0x1D; break;
                case '^': case '6': ctl = 0x1E; break;
                case '_': case '-': case '/': case '7': ctl = 0x1F; break;
                case '8': case '?': ctl = 0x7F; break;
                default: has_ctl = 0; break;
            }
        }
        if (meta) out[n++] = '\033';
        if (has_ctl) out[n++] = ctl;
        else out[n++] = (mods & MOD_SHIFT) ? shifted(c) : c;
        *text_follows = 1;
        return n;
    }
    return 0;
}

static int put_coord_utf8(char *out, int v)
{
    v += 32;
    if (v < 128) { out[0] = (char)v; return 1; }
    return utf8_encode((uint32_t)MIN(v, 2047), out);
}

int input_mouse(Term *t, int button, int event, int col, int row, int mods, char *out)
{
    int mode = t->mouse_mode;
    if (mode == MOUSE_NONE) return 0;
    if (event == ME_MOTION) {
        if (mode == MOUSE_ANY) { }
        else if (mode == MOUSE_BUTTON && button != MB_NONE) { }
        else return 0;
    }
    if (mode == MOUSE_X10 && event != ME_PRESS) return 0;
    int is_wheel = button >= 64;
    if (event == ME_RELEASE && is_wheel) return 0;

    int cb = button;
    if (mode != MOUSE_X10) {
        if (mods & MOD_SHIFT) cb += 4;
        if (mods & MOD_ALT) cb += 8;
        if (mods & MOD_CTRL) cb += 16;
    }
    if (event == ME_MOTION) cb += 32;

    int x = col + 1, y = row + 1;
    switch (t->mouse_enc) {
    case MOUSE_ENC_SGR:
        return sprintf(out, "\033[<%d;%d;%d%c", cb, x, y, event == ME_RELEASE ? 'm' : 'M');
    case MOUSE_ENC_URXVT:
        if (event == ME_RELEASE) cb = (cb & ~3) | 3;
        return sprintf(out, "\033[%d;%d;%dM", cb + 32, x, y);
    case MOUSE_ENC_UTF8: {
        if (event == ME_RELEASE) cb = (cb & ~3) | 3;
        int n = sprintf(out, "\033[M");
        out[n++] = (char)(32 + cb);
        n += put_coord_utf8(out + n, x);
        n += put_coord_utf8(out + n, y);
        return n;
    }
    default:
        if (event == ME_RELEASE) cb = (cb & ~3) | 3;
        if (x > 223 || y > 223) return 0;
        return sprintf(out, "\033[M%c%c%c", 32 + cb, 32 + x, 32 + y);
    }
}

typedef struct {
    int32_t key;
    int     num;
    char    final;
} KFunc;

static const KFunc kfuncs[] = {
    {SDLK_ESCAPE, 27, 'u'}, {SDLK_RETURN, 13, 'u'}, {SDLK_TAB, 9, 'u'}, {SDLK_BACKSPACE, 127, 'u'},
    {SDLK_INSERT, 2, '~'}, {SDLK_DELETE, 3, '~'}, {SDLK_LEFT, 1, 'D'}, {SDLK_RIGHT, 1, 'C'},
    {SDLK_UP, 1, 'A'}, {SDLK_DOWN, 1, 'B'}, {SDLK_PAGEUP, 5, '~'}, {SDLK_PAGEDOWN, 6, '~'},
    {SDLK_HOME, 1, 'H'}, {SDLK_END, 1, 'F'}, {SDLK_F1, 1, 'P'}, {SDLK_F2, 1, 'Q'}, {SDLK_F3, 13, '~'},
    {SDLK_F4, 1, 'S'}, {SDLK_F5, 15, '~'}, {SDLK_F6, 17, '~'}, {SDLK_F7, 18, '~'}, {SDLK_F8, 19, '~'},
    {SDLK_F9, 20, '~'}, {SDLK_F10, 21, '~'}, {SDLK_F11, 23, '~'}, {SDLK_F12, 24, '~'},
    {SDLK_F13, 57376, 'u'}, {SDLK_F14, 57377, 'u'}, {SDLK_F15, 57378, 'u'}, {SDLK_F16, 57379, 'u'},
    {SDLK_F17, 57380, 'u'}, {SDLK_F18, 57381, 'u'}, {SDLK_F19, 57382, 'u'}, {SDLK_F20, 57383, 'u'},
    {SDLK_CAPSLOCK, 57358, 'u'}, {SDLK_SCROLLLOCK, 57359, 'u'}, {SDLK_NUMLOCKCLEAR, 57360, 'u'},
    {SDLK_PRINTSCREEN, 57361, 'u'}, {SDLK_PAUSE, 57362, 'u'}, {SDLK_APPLICATION, 57363, 'u'},
    {SDLK_KP_0, 57399, 'u'}, {SDLK_KP_1, 57400, 'u'}, {SDLK_KP_2, 57401, 'u'}, {SDLK_KP_3, 57402, 'u'},
    {SDLK_KP_4, 57403, 'u'}, {SDLK_KP_5, 57404, 'u'}, {SDLK_KP_6, 57405, 'u'}, {SDLK_KP_7, 57406, 'u'},
    {SDLK_KP_8, 57407, 'u'}, {SDLK_KP_9, 57408, 'u'}, {SDLK_KP_PERIOD, 57409, 'u'},
    {SDLK_KP_DIVIDE, 57410, 'u'}, {SDLK_KP_MULTIPLY, 57411, 'u'}, {SDLK_KP_MINUS, 57412, 'u'},
    {SDLK_KP_PLUS, 57413, 'u'}, {SDLK_KP_ENTER, 57414, 'u'}, {SDLK_KP_EQUALS, 57415, 'u'},
    {SDLK_LSHIFT, 57441, 'u'}, {SDLK_LCTRL, 57442, 'u'}, {SDLK_LALT, 57443, 'u'}, {SDLK_LGUI, 57444, 'u'},
    {SDLK_RSHIFT, 57447, 'u'}, {SDLK_RCTRL, 57448, 'u'}, {SDLK_RALT, 57449, 'u'}, {SDLK_RGUI, 57450, 'u'},
};

static const KFunc *kfunc(int32_t key)
{
    for (size_t i = 0; i < ARRAY_LEN(kfuncs); i++)
        if (kfuncs[i].key == key) return &kfuncs[i];
    return NULL;
}

static int is_modifier_key(int32_t k)
{
    return k == SDLK_LSHIFT || k == SDLK_RSHIFT || k == SDLK_LCTRL || k == SDLK_RCTRL || k == SDLK_LALT ||
           k == SDLK_RALT || k == SDLK_LGUI || k == SDLK_RGUI;
}

int input_key_kitty(Term *t, int32_t key, int mods, int event, char *out, int *text_follows)
{
    int flags = term_kkbd_flags(t);
    *text_follows = 0;
    if (!flags) return 0;
    int all = flags & KKBD_ALL_ESC;
    int m = xterm_mod(mods);
    const KFunc *fk = kfunc(key);
    int printable = !fk && key >= 0x20 && key < 0x110000 && !(key & SDLK_SCANCODE_MASK);
    if (!fk && !printable) return 0;
    if (!(flags & KKBD_EVENTS)) {
        if (event == 3) return 0;
        event = 1;
    }

    int encode;
    if (all) encode = 1;
    else if (fk) {
        if (is_modifier_key(key)) encode = 0;
        else if (key == SDLK_RETURN || key == SDLK_TAB || key == SDLK_BACKSPACE)
            encode = m > 1;
        else encode = 1;
    } else {
        encode = (mods & (MOD_CTRL | MOD_ALT | MOD_SUPER)) != 0;
    }
    if (!encode) return 0;
    if (event == 3 && !all && (printable || key == SDLK_RETURN || key == SDLK_TAB || key == SDLK_BACKSPACE) &&
        !(mods & (MOD_CTRL | MOD_ALT | MOD_SUPER)))
        return 0;

    int ev = (flags & KKBD_EVENTS) ? event : 1;
    char modfield[32] = "";
    if (m > 1 || ev > 1) {
        if (ev > 1) snprintf(modfield, sizeof modfield, "%d:%d", m, ev);
        else snprintf(modfield, sizeof modfield, "%d", m);
    }
    int n;
    if (fk && fk->final != 'u') {
        if (fk->final == '~') n = modfield[0] ? sprintf(out, "\033[%d;%s~", fk->num, modfield) : sprintf(out, "\033[%d~", fk->num);
        else n = modfield[0] ? sprintf(out, "\033[1;%s%c", modfield, fk->final) : sprintf(out, "\033[%c", fk->final);
        return n;
    }
    int code = fk ? fk->num : (int)key;
    char keyfield[48];
    int kn = snprintf(keyfield, sizeof keyfield, "%d", code);
    if ((flags & KKBD_ALTKEYS) && printable && (mods & MOD_SHIFT) && code < 0x80) {
        char sh = shifted((char)code);
        if (sh != (char)code) snprintf(keyfield + kn, sizeof keyfield - (size_t)kn, ":%d", (unsigned char)sh);
    }
    char textfield[32] = "";
    if ((flags & KKBD_TEXT) && all && printable && event != 3 && !(mods & (MOD_CTRL | MOD_ALT | MOD_SUPER))) {
        int tc = (mods & MOD_SHIFT) && code < 0x80 ? (unsigned char)shifted((char)code) : code;
        snprintf(textfield, sizeof textfield, "%d", tc);
    }
    if (textfield[0]) n = sprintf(out, "\033[%s;%s;%su", keyfield, modfield[0] ? modfield : "1", textfield);
    else if (modfield[0]) n = sprintf(out, "\033[%s;%su", keyfield, modfield);
    else n = sprintf(out, "\033[%su", keyfield);
    *text_follows = printable;
    return n;
}
