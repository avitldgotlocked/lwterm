#include "config.h"
#include "util.h"

#include <SDL.h>
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *const action_names[ACT_COUNT] = {
    [ACT_NONE] = "None", [ACT_COPY] = "Copy", [ACT_PASTE] = "Paste",
    [ACT_PASTE_SELECTION] = "PasteSelection", [ACT_FONT_INC] = "IncreaseFontSize",
    [ACT_FONT_DEC] = "DecreaseFontSize", [ACT_FONT_RESET] = "ResetFontSize",
    [ACT_SCROLL_PAGE_UP] = "ScrollPageUp", [ACT_SCROLL_PAGE_DOWN] = "ScrollPageDown",
    [ACT_SCROLL_HALF_UP] = "ScrollHalfPageUp", [ACT_SCROLL_HALF_DOWN] = "ScrollHalfPageDown",
    [ACT_SCROLL_LINE_UP] = "ScrollLineUp", [ACT_SCROLL_LINE_DOWN] = "ScrollLineDown",
    [ACT_SCROLL_TOP] = "ScrollToTop", [ACT_SCROLL_BOTTOM] = "ScrollToBottom",
    [ACT_PREV_PROMPT] = "ScrollToPreviousPrompt", [ACT_NEXT_PROMPT] = "ScrollToNextPrompt",
    [ACT_CLEAR_HISTORY] = "ClearHistory", [ACT_RESET] = "ResetTerminal",
    [ACT_SPAWN] = "SpawnNewInstance", [ACT_FULLSCREEN] = "ToggleFullscreen",
    [ACT_SEARCH_FWD] = "SearchForward", [ACT_SEARCH_BACK] = "SearchBackward",
    [ACT_RELOAD] = "ReloadConfig", [ACT_QUIT] = "Quit", [ACT_CLEAR_SELECTION] = "ClearSelection",
    [ACT_IGNORE] = "Ignore", [ACT_CHARS] = "Chars", [ACT_LUA] = "Lua",
};

const char *action_name(int a) { return (a >= 0 && a < ACT_COUNT) ? action_names[a] : "?"; }

static int parse_action(const char *s)
{
    for (int i = 0; i < ACT_COUNT; i++)
        if (action_names[i] && !SDL_strcasecmp(s, action_names[i])) return i;
    return -1;
}

static const uint32_t def16[16] = {
    0x1d1f21, 0xcc6666, 0xb5bd68, 0xf0c674, 0x81a2be, 0xb294bb, 0x8abeb7, 0xc5c8c6,
    0x666666, 0xd54e53, 0xb9ca4a, 0xe7c547, 0x7aa6da, 0xc397d8, 0x70c0b1, 0xeaeaea,
};

static void add_key(Config *c, int32_t key, uint16_t mods, int action, const char *chars, int ref)
{
    c->keys = xrealloc(c->keys, sizeof(KeyBinding) * (size_t)(c->nkeys + 1));
    KeyBinding *k = &c->keys[c->nkeys++];
    k->key = key;
    k->mods = mods;
    k->action = action;
    k->chars = chars ? xstrdup(chars) : NULL;
    k->lua_ref = ref;
}

static void default_keys(Config *c)
{
    const uint16_t CS = MOD_CTRL | MOD_SHIFT;
    add_key(c, SDLK_c, CS, ACT_COPY, NULL, 0);
    add_key(c, SDLK_v, CS, ACT_PASTE, NULL, 0);
    add_key(c, SDLK_COPY, 0, ACT_COPY, NULL, 0);
    add_key(c, SDLK_PASTE, 0, ACT_PASTE, NULL, 0);
    add_key(c, SDLK_INSERT, MOD_SHIFT, ACT_PASTE_SELECTION, NULL, 0);
    add_key(c, SDLK_EQUALS, MOD_CTRL, ACT_FONT_INC, NULL, 0);
    add_key(c, SDLK_EQUALS, CS, ACT_FONT_INC, NULL, 0);
    add_key(c, SDLK_PLUS, MOD_CTRL, ACT_FONT_INC, NULL, 0);
    add_key(c, SDLK_KP_PLUS, MOD_CTRL, ACT_FONT_INC, NULL, 0);
    add_key(c, SDLK_MINUS, MOD_CTRL, ACT_FONT_DEC, NULL, 0);
    add_key(c, SDLK_KP_MINUS, MOD_CTRL, ACT_FONT_DEC, NULL, 0);
    add_key(c, SDLK_0, MOD_CTRL, ACT_FONT_RESET, NULL, 0);
    add_key(c, SDLK_PAGEUP, MOD_SHIFT, ACT_SCROLL_PAGE_UP, NULL, 0);
    add_key(c, SDLK_PAGEDOWN, MOD_SHIFT, ACT_SCROLL_PAGE_DOWN, NULL, 0);
    add_key(c, SDLK_UP, CS, ACT_SCROLL_LINE_UP, NULL, 0);
    add_key(c, SDLK_DOWN, CS, ACT_SCROLL_LINE_DOWN, NULL, 0);
    add_key(c, SDLK_HOME, MOD_SHIFT, ACT_SCROLL_TOP, NULL, 0);
    add_key(c, SDLK_END, MOD_SHIFT, ACT_SCROLL_BOTTOM, NULL, 0);
    add_key(c, SDLK_z, CS, ACT_PREV_PROMPT, NULL, 0);
    add_key(c, SDLK_x, CS, ACT_NEXT_PROMPT, NULL, 0);
    add_key(c, SDLK_f, CS, ACT_SEARCH_FWD, NULL, 0);
    add_key(c, SDLK_b, CS, ACT_SEARCH_BACK, NULL, 0);
    add_key(c, SDLK_n, CS, ACT_SPAWN, NULL, 0);
    add_key(c, SDLK_F11, 0, ACT_FULLSCREEN, NULL, 0);
    add_key(c, SDLK_RETURN, MOD_ALT, ACT_FULLSCREEN, NULL, 0);
    add_key(c, SDLK_k, CS, ACT_CLEAR_HISTORY, NULL, 0);
    add_key(c, SDLK_r, CS, ACT_RELOAD, NULL, 0);
}

void config_defaults(Config *c)
{
    memset(c, 0, sizeof *c);
    c->font_family = xstrdup("monospace");
    c->font_size = 11.0f;
    c->font_hinting = 1;
    c->builtin_box_drawing = 1;
    c->pad_x = c->pad_y = 4;
    c->opacity = 1.0f;
    c->decorations = 1;
    c->title = xstrdup("lwterm");
    c->dynamic_title = 1;
    c->init_cols = 100;
    c->init_rows = 30;
    c->class_name = xstrdup("lwterm");
    c->scrollback = 10000;
    c->scroll_multiplier = 3;

    for (int i = 0; i < 16; i++) c->colors[i] = def16[i];
    static const int lv[6] = {0, 95, 135, 175, 215, 255};
    for (int i = 0; i < 216; i++)
        c->colors[16 + i] = (uint32_t)(lv[i / 36] << 16 | lv[(i / 6) % 6] << 8 | lv[i % 6]);
    for (int i = 0; i < 24; i++) {
        uint32_t g = (uint32_t)(8 + 10 * i);
        c->colors[232 + i] = g << 16 | g << 8 | g;
    }
    c->colors[COL_FG] = 0xc5c8c6;
    c->colors[COL_BG] = 0x1d1f21;
    c->colors[COL_CURSOR] = COLOR_UNSET;
    c->cursor_text = COLOR_UNSET;
    c->sel_fg = COLOR_UNSET;
    c->sel_bg = COLOR_UNSET;
    c->search_fg = 0x1d1f21;
    c->search_bg = 0xb5bd68;
    c->search_cur_bg = 0xf0c674;
    c->bar_fg = 0x1d1f21;
    c->bar_bg = 0xc5c8c6;
    c->dim_factor_pct = 66;

    c->cursor_style = CURSOR_BLOCK;
    c->cursor_blink = 0;
    c->blink_interval = 600;
    c->blink_timeout = 5;
    c->unfocused_hollow = 1;
    c->beam_thickness = 0;

    c->hide_mouse_typing = 0;
    c->semantic_escape = xstrdup(",\xe2\x94\x82`|:\"' ()[]{}<>\t");
    c->bell_visual = 1;
    c->bell_duration = 120;
    c->bell_color = 0xffffff;
    c->bell_urgent = 1;
    c->osc52 = 1;
    c->live_reload = 1;
    c->url_launcher = xstrdup("xdg-open");
    default_keys(c);
}

void config_free(Config *c)
{
    free(c->font_family);
    for (int i = 0; i < 4; i++) { free(c->font_style_family[i]); free(c->font_style_name[i]); }
    free(c->title);
    free(c->class_name);
    free(c->shell);
    for (int i = 0; i < c->nshell_args; i++) free(c->shell_args[i]);
    free(c->shell_args);
    free(c->working_dir);
    for (int i = 0; i < c->nenv; i++) free(c->env[i]);
    free(c->env);
    free(c->semantic_escape);
    free(c->bell_command);
    free(c->url_launcher);
    for (int i = 0; i < c->nkeys; i++) free(c->keys[i].chars);
    free(c->keys);
    free(c->path);
    if (c->L) lua_close(c->L);
    memset(c, 0, sizeof *c);
}

char *config_default_path(void)
{
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    char buf[4096];
    if (xdg && *xdg) snprintf(buf, sizeof buf, "%s/lwterm/lwterm.lua", xdg);
    else if (home) snprintf(buf, sizeof buf, "%s/.config/lwterm/lwterm.lua", home);
    else return NULL;
    if (access(buf, R_OK) != 0 && home && xdg && *xdg) {
        char alt[4096];
        snprintf(alt, sizeof alt, "%s/.config/lwterm/lwterm.lua", home);
        if (access(alt, R_OK) == 0) return xstrdup(alt);
    }
    return xstrdup(buf);
}

static int skip_self(lua_State *L) { return lua_istable(L, 1) ? 1 : 0; }

static int l_send(lua_State *L)
{
    size_t n;
    const char *s = luaL_checklstring(L, 1 + skip_self(L), &n);
    app_api_send(s, n);
    return 0;
}

static int l_action(lua_State *L)
{
    const char *s = luaL_checkstring(L, 1 + skip_self(L));
    int a = parse_action(s);
    if (a < 0) return luaL_error(L, "unknown action '%s'", s);
    app_api_action(a);
    return 0;
}

static int l_set_font_size(lua_State *L)
{
    app_api_set_font_size((float)luaL_checknumber(L, 1 + skip_self(L)));
    return 0;
}

static int l_get_font_size(lua_State *L)
{
    lua_pushnumber(L, app_api_get_font_size());
    return 1;
}

static int l_selection(lua_State *L)
{
    char *s = app_api_selection();
    if (s) lua_pushstring(L, s); else lua_pushnil(L);
    free(s);
    return 1;
}

static int l_spawn(lua_State *L)
{
    app_api_spawn(luaL_optstring(L, 1 + skip_self(L), NULL));
    return 0;
}

static int l_spawn_new_instance(lua_State *L)
{
    (void)L;
    app_api_spawn(NULL);
    return 0;
}

static int l_set_title(lua_State *L)
{
    app_api_set_title(luaL_checkstring(L, 1 + skip_self(L)));
    return 0;
}

static int l_copy(lua_State *L) { (void)L; app_api_action(ACT_COPY); return 0; }
static int l_paste(lua_State *L) { (void)L; app_api_action(ACT_PASTE); return 0; }

static const luaL_Reg api[] = {
    {"send", l_send}, {"action", l_action}, {"set_font_size", l_set_font_size},
    {"get_font_size", l_get_font_size}, {"selection", l_selection}, {"spawn", l_spawn},
    {"spawn_new_instance", l_spawn_new_instance}, {"set_title", l_set_title},
    {"copy", l_copy}, {"paste", l_paste}, {NULL, NULL},
};

static int get_field(lua_State *L, int tbl, const char *k)
{
    lua_getfield(L, tbl, k);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); return 0; }
    return 1;
}

static void warn_type(const char *path, const char *want)
{
    lw_log("config: '%s' should be %s", path, want);
}

static void rd_num(lua_State *L, int tbl, const char *k, const char *path, double *out)
{
    if (!get_field(L, tbl, k)) return;
    if (lua_isnumber(L, -1)) *out = lua_tonumber(L, -1);
    else warn_type(path, "a number");
    lua_pop(L, 1);
}

static void rd_int(lua_State *L, int tbl, const char *k, const char *path, int *out)
{
    double d = *out;
    rd_num(L, tbl, k, path, &d);
    *out = (int)d;
}

static void rd_float(lua_State *L, int tbl, const char *k, const char *path, float *out)
{
    double d = *out;
    rd_num(L, tbl, k, path, &d);
    *out = (float)d;
}

static void rd_bool(lua_State *L, int tbl, const char *k, const char *path, int *out)
{
    if (!get_field(L, tbl, k)) return;
    if (lua_isboolean(L, -1)) *out = lua_toboolean(L, -1);
    else warn_type(path, "a boolean");
    lua_pop(L, 1);
}

static void rd_str(lua_State *L, int tbl, const char *k, const char *path, char **out)
{
    if (!get_field(L, tbl, k)) return;
    if (lua_type(L, -1) == LUA_TSTRING) { free(*out); *out = xstrdup(lua_tostring(L, -1)); }
    else if (lua_type(L, -1) == LUA_TBOOLEAN && !lua_toboolean(L, -1)) { free(*out); *out = NULL; }
    else warn_type(path, "a string");
    lua_pop(L, 1);
}

static void rd_color(lua_State *L, int tbl, const char *k, const char *path, uint32_t *out)
{
    if (!get_field(L, tbl, k)) return;
    if (lua_type(L, -1) == LUA_TSTRING) {
        const char *s = lua_tostring(L, -1);
        uint32_t c;
        if (!SDL_strcasecmp(s, "none") || !SDL_strcasecmp(s, "auto")) *out = COLOR_UNSET;
        else if (parse_color(s, &c)) *out = c;
        else lw_log("config: '%s': bad colour '%s'", path, s);
    } else if (lua_isinteger(L, -1)) {
        *out = (uint32_t)lua_tointeger(L, -1) & 0xFFFFFF;
    } else {
        warn_type(path, "a colour string like \"#rrggbb\"");
    }
    lua_pop(L, 1);
}

static int sub_table(lua_State *L, int tbl, const char *k)
{
    lua_getfield(L, tbl, k);
    if (lua_istable(L, -1)) return lua_gettop(L);
    if (!lua_isnil(L, -1)) lw_log("config: '%s' should be a table", k);
    lua_pop(L, 1);
    return 0;
}

static void rd_str_list(lua_State *L, int tbl, const char *k, char ***out, int *n)
{
    int t = sub_table(L, tbl, k);
    if (!t) return;
    for (int i = 0; i < *n; i++) free((*out)[i]);
    free(*out);
    *out = NULL;
    *n = 0;
    lua_Integer len = luaL_len(L, t);
    *out = xcalloc((size_t)len + 1, sizeof(char *));
    for (lua_Integer i = 1; i <= len; i++) {
        lua_geti(L, t, i);
        if (lua_type(L, -1) == LUA_TSTRING || lua_isnumber(L, -1)) (*out)[(*n)++] = xstrdup(lua_tostring(L, -1));
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

static int parse_mods(const char *s)
{
    int m = 0;
    char buf[128];
    snprintf(buf, sizeof buf, "%s", s);
    for (char *save = NULL, *tok = strtok_r(buf, "|+, ", &save); tok; tok = strtok_r(NULL, "|+, ", &save)) {
        if (!SDL_strcasecmp(tok, "ctrl") || !SDL_strcasecmp(tok, "control")) m |= MOD_CTRL;
        else if (!SDL_strcasecmp(tok, "shift")) m |= MOD_SHIFT;
        else if (!SDL_strcasecmp(tok, "alt") || !SDL_strcasecmp(tok, "option")) m |= MOD_ALT;
        else if (!SDL_strcasecmp(tok, "super") || !SDL_strcasecmp(tok, "command") || !SDL_strcasecmp(tok, "logo")) m |= MOD_SUPER;
        else if (SDL_strcasecmp(tok, "none")) lw_log("config: unknown modifier '%s'", tok);
    }
    return m;
}

static int32_t parse_key(const char *s)
{
    static const struct { const char *alias, *sdl; } aliases[] = {
        {"Equals", "="}, {"Minus", "-"}, {"Plus", "+"}, {"Enter", "Return"}, {"Esc", "Escape"},
        {"Comma", ","}, {"Period", "."}, {"Slash", "/"}, {"Backslash", "\\"}, {"Semicolon", ";"},
        {"Apostrophe", "'"}, {"Grave", "`"}, {"LBracket", "["}, {"RBracket", "]"},
        {"PageUp", "PageUp"}, {"PageDown", "PageDown"}, {"Back", "Backspace"}, {"Del", "Delete"},
        {"NumpadAdd", "Keypad +"}, {"NumpadSubtract", "Keypad -"}, {"NumpadEnter", "Keypad Enter"},
    };
    for (size_t i = 0; i < ARRAY_LEN(aliases); i++)
        if (!SDL_strcasecmp(s, aliases[i].alias)) { s = aliases[i].sdl; break; }
    if (strlen(s) == 1) {
        char ch = s[0];
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        return (int32_t)(unsigned char)ch;
    }
    if (s[0] == 'F' && s[1] >= '1' && s[1] <= '9') {
        int n = atoi(s + 1);
        if (n >= 1 && n <= 12) return SDLK_F1 + n - 1;
        if (n >= 13 && n <= 24) return SDLK_F13 + n - 13;
    }
    return SDL_GetKeyFromName(s);
}

static void rd_keys(lua_State *L, int tbl, Config *c)
{
    int t = sub_table(L, tbl, "keys");
    if (!t) return;
    lua_Integer len = luaL_len(L, t);
    for (lua_Integer i = 1; i <= len; i++) {
        lua_geti(L, t, i);
        int e = lua_gettop(L);
        if (!lua_istable(L, e)) { lua_pop(L, 1); continue; }
        char *key = NULL, *mods = NULL, *act = NULL, *chars = NULL;
        rd_str(L, e, "key", "keys[].key", &key);
        rd_str(L, e, "mods", "keys[].mods", &mods);
        rd_str(L, e, "action", "keys[].action", &act);
        rd_str(L, e, "chars", "keys[].chars", &chars);
        int ref = 0;
        lua_getfield(L, e, "fn");
        if (lua_isfunction(L, -1)) ref = luaL_ref(L, LUA_REGISTRYINDEX);
        else lua_pop(L, 1);

        int32_t k = key ? parse_key(key) : SDLK_UNKNOWN;
        int action = ACT_NONE;
        if (ref) action = ACT_LUA;
        else if (chars) action = ACT_CHARS;
        else if (act) {
            action = parse_action(act);
            if (action < 0) { lw_log("config: unknown action '%s'", act); action = ACT_IGNORE; }
        }
        if (k == SDLK_UNKNOWN) lw_log("config: keys[%lld]: unknown key '%s'", (long long)i, key ? key : "(nil)");
        else add_key(c, k, (uint16_t)(mods ? parse_mods(mods) : 0), action, chars, ref);
        free(key); free(mods); free(act); free(chars);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

static void rd_palette(lua_State *L, int tbl, const char *k, uint32_t *dst)
{
    int t = sub_table(L, tbl, k);
    if (!t) return;
    static const char *names[8] = {"black", "red", "green", "yellow", "blue", "magenta", "cyan", "white"};
    for (int i = 0; i < 8; i++) {
        char path[64];
        snprintf(path, sizeof path, "colors.%s[%d]", k, i + 1);
        lua_geti(L, t, i + 1);
        if (!lua_isnil(L, -1)) {
            uint32_t col;
            if (lua_type(L, -1) == LUA_TSTRING && parse_color(lua_tostring(L, -1), &col)) dst[i] = col;
            else lw_log("config: bad colour at %s", path);
        }
        lua_pop(L, 1);
        rd_color(L, t, names[i], path, &dst[i]);
    }
    lua_pop(L, 1);
}

static void apply(lua_State *L, int root, Config *c)
{
    int t;
    if ((t = sub_table(L, root, "font"))) {
        rd_str(L, t, "family", "font.family", &c->font_family);
        rd_float(L, t, "size", "font.size", &c->font_size);
        rd_bool(L, t, "builtin_box_drawing", "font.builtin_box_drawing", &c->builtin_box_drawing);
        rd_bool(L, t, "bold_is_bright", "font.bold_is_bright", &c->bold_is_bright);
        rd_bool(L, t, "ligatures", "font.ligatures", &c->font_ligatures);
        if (get_field(L, t, "hinting")) {
            const char *h = lua_tostring(L, -1);
            if (h) c->font_hinting = !strcmp(h, "none") ? 0 : !strcmp(h, "full") ? 2 : 1;
            lua_pop(L, 1);
        }
        static const char *styles[4] = {"normal", "bold", "italic", "bold_italic"};
        for (int s = 0; s < 4; s++) {
            int st = sub_table(L, t, styles[s]);
            if (!st) continue;
            rd_str(L, st, "family", "font.<style>.family", &c->font_style_family[s]);
            rd_str(L, st, "style", "font.<style>.style", &c->font_style_name[s]);
            lua_pop(L, 1);
        }
        int o;
        if ((o = sub_table(L, t, "offset"))) {
            rd_int(L, o, "x", "font.offset.x", &c->font_offset_x);
            rd_int(L, o, "y", "font.offset.y", &c->font_offset_y);
            lua_pop(L, 1);
        }
        if ((o = sub_table(L, t, "glyph_offset"))) {
            rd_int(L, o, "x", "font.glyph_offset.x", &c->glyph_offset_x);
            rd_int(L, o, "y", "font.glyph_offset.y", &c->glyph_offset_y);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    if ((t = sub_table(L, root, "window"))) {
        int o;
        if ((o = sub_table(L, t, "padding"))) {
            rd_int(L, o, "x", "window.padding.x", &c->pad_x);
            rd_int(L, o, "y", "window.padding.y", &c->pad_y);
            lua_pop(L, 1);
        }
        if ((o = sub_table(L, t, "dimensions"))) {
            rd_int(L, o, "columns", "window.dimensions.columns", &c->init_cols);
            rd_int(L, o, "lines", "window.dimensions.lines", &c->init_rows);
            lua_pop(L, 1);
        }
        rd_float(L, t, "opacity", "window.opacity", &c->opacity);
        rd_bool(L, t, "decorations", "window.decorations", &c->decorations);
        rd_str(L, t, "title", "window.title", &c->title);
        rd_bool(L, t, "dynamic_title", "window.dynamic_title", &c->dynamic_title);
        rd_str(L, t, "class", "window.class", &c->class_name);
        rd_float(L, t, "dpi_scale", "window.dpi_scale", &c->dpi_scale);
        char *mode = NULL;
        rd_str(L, t, "startup_mode", "window.startup_mode", &mode);
        if (mode) {
            c->startup_mode = !SDL_strcasecmp(mode, "maximized") ? STARTUP_MAXIMIZED
                            : !SDL_strcasecmp(mode, "fullscreen") ? STARTUP_FULLSCREEN : STARTUP_WINDOWED;
            free(mode);
        }
        lua_pop(L, 1);
    }
    if ((t = sub_table(L, root, "scrollback"))) {
        rd_int(L, t, "lines", "scrollback.lines", &c->scrollback);
        rd_int(L, t, "multiplier", "scrollback.multiplier", &c->scroll_multiplier);
        lua_pop(L, 1);
    }
    if ((t = sub_table(L, root, "colors"))) {
        rd_color(L, t, "foreground", "colors.foreground", &c->colors[COL_FG]);
        rd_color(L, t, "background", "colors.background", &c->colors[COL_BG]);
        rd_palette(L, t, "normal", &c->colors[0]);
        rd_palette(L, t, "bright", &c->colors[8]);
        int o;
        if ((o = sub_table(L, t, "indexed"))) {
            lua_pushnil(L);
            while (lua_next(L, o)) {
                if (lua_isinteger(L, -2) && lua_type(L, -1) == LUA_TSTRING) {
                    lua_Integer i = lua_tointeger(L, -2);
                    uint32_t col;
                    if (i >= 0 && i < 256 && parse_color(lua_tostring(L, -1), &col)) c->colors[i] = col;
                }
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        if ((o = sub_table(L, t, "cursor"))) {
            rd_color(L, o, "cursor", "colors.cursor.cursor", &c->colors[COL_CURSOR]);
            rd_color(L, o, "text", "colors.cursor.text", &c->cursor_text);
            lua_pop(L, 1);
        }
        if ((o = sub_table(L, t, "selection"))) {
            rd_color(L, o, "background", "colors.selection.background", &c->sel_bg);
            rd_color(L, o, "foreground", "colors.selection.foreground", &c->sel_fg);
            lua_pop(L, 1);
        }
        if ((o = sub_table(L, t, "search"))) {
            rd_color(L, o, "foreground", "colors.search.foreground", &c->search_fg);
            rd_color(L, o, "background", "colors.search.background", &c->search_bg);
            rd_color(L, o, "focused", "colors.search.focused", &c->search_cur_bg);
            lua_pop(L, 1);
        }
        if ((o = sub_table(L, t, "bar"))) {
            rd_color(L, o, "foreground", "colors.bar.foreground", &c->bar_fg);
            rd_color(L, o, "background", "colors.bar.background", &c->bar_bg);
            lua_pop(L, 1);
        }
        rd_int(L, t, "dim_percent", "colors.dim_percent", &c->dim_factor_pct);
        lua_pop(L, 1);
    }
    if ((t = sub_table(L, root, "cursor"))) {
        char *style = NULL;
        rd_str(L, t, "style", "cursor.style", &style);
        if (style) {
            c->cursor_style = !SDL_strcasecmp(style, "underline") ? CURSOR_UNDERLINE
                            : (!SDL_strcasecmp(style, "beam") || !SDL_strcasecmp(style, "bar")) ? CURSOR_BEAM : CURSOR_BLOCK;
            free(style);
        }
        rd_bool(L, t, "blink", "cursor.blink", &c->cursor_blink);
        rd_int(L, t, "blink_interval", "cursor.blink_interval", &c->blink_interval);
        rd_int(L, t, "blink_timeout", "cursor.blink_timeout", &c->blink_timeout);
        rd_bool(L, t, "unfocused_hollow", "cursor.unfocused_hollow", &c->unfocused_hollow);
        rd_int(L, t, "thickness", "cursor.thickness", &c->beam_thickness);
        lua_pop(L, 1);
    }
    if ((t = sub_table(L, root, "shell"))) {
        rd_str(L, t, "program", "shell.program", &c->shell);
        rd_str_list(L, t, "args", &c->shell_args, &c->nshell_args);
        lua_pop(L, 1);
    } else if (get_field(L, root, "shell")) {
        if (lua_type(L, -1) == LUA_TSTRING) { free(c->shell); c->shell = xstrdup(lua_tostring(L, -1)); }
        lua_pop(L, 1);
    }
    rd_str(L, root, "working_directory", "working_directory", &c->working_dir);
    if ((t = sub_table(L, root, "env"))) {
        lua_pushnil(L);
        while (lua_next(L, t)) {
            if (lua_type(L, -2) == LUA_TSTRING && (lua_type(L, -1) == LUA_TSTRING || lua_isnumber(L, -1))) {
                char kv[4096];
                snprintf(kv, sizeof kv, "%s=%s", lua_tostring(L, -2), lua_tostring(L, -1));
                c->env = xrealloc(c->env, sizeof(char *) * (size_t)(c->nenv + 2));
                c->env[c->nenv++] = xstrdup(kv);
                c->env[c->nenv] = NULL;
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    if ((t = sub_table(L, root, "mouse"))) {
        rd_bool(L, t, "hide_when_typing", "mouse.hide_when_typing", &c->hide_mouse_typing);
        rd_str(L, t, "url_launcher", "mouse.url_launcher", &c->url_launcher);
        lua_pop(L, 1);
    }
    if ((t = sub_table(L, root, "selection"))) {
        rd_bool(L, t, "save_to_clipboard", "selection.save_to_clipboard", &c->sel_to_clipboard);
        rd_str(L, t, "semantic_escape_chars", "selection.semantic_escape_chars", &c->semantic_escape);
        lua_pop(L, 1);
    }
    if ((t = sub_table(L, root, "bell"))) {
        rd_bool(L, t, "visual", "bell.visual", &c->bell_visual);
        rd_int(L, t, "duration", "bell.duration", &c->bell_duration);
        rd_color(L, t, "color", "bell.color", &c->bell_color);
        rd_str(L, t, "command", "bell.command", &c->bell_command);
        rd_bool(L, t, "urgent", "bell.urgent", &c->bell_urgent);
        lua_pop(L, 1);
    }
    if (get_field(L, root, "osc52")) {
        const char *s = lua_tostring(L, -1);
        if (s) c->osc52 = !strcmp(s, "disabled") ? 0 : !strcmp(s, "copy_paste") ? 2 : 1;
        else if (lua_isboolean(L, -1)) c->osc52 = lua_toboolean(L, -1);
        lua_pop(L, 1);
    }
    rd_bool(L, root, "live_reload", "live_reload", &c->live_reload);
    rd_keys(L, root, c);
}

static lua_State *new_state(const char *dir)
{
    lua_State *L = luaL_newstate();
    if (!L) return NULL;
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_LOADLIBNAME, luaopen_package, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_OSLIBNAME, luaopen_os, 1);
    int os = lua_gettop(L);
    lua_newtable(L);
    static const char *keep[] = {"getenv", "time", "date", "clock"};
    for (size_t i = 0; i < ARRAY_LEN(keep); i++) {
        lua_getfield(L, os, keep[i]);
        lua_setfield(L, -2, keep[i]);
    }
    lua_setglobal(L, "os");
    lua_pop(L, 1);

    lua_getglobal(L, "package");
    lua_pushfstring(L, "%s/?.lua;%s/?/init.lua", dir, dir);
    lua_setfield(L, -2, "path");
    lua_pushstring(L, "");
    lua_setfield(L, -2, "cpath");
    lua_pop(L, 1);

    luaL_newlib(L, api);
    lua_pushstring(L, "0.1.0");
    lua_setfield(L, -2, "version");
    lua_setglobal(L, "lwterm");
    lua_newtable(L);
    lua_setglobal(L, "config");
    return L;
}

int config_load(Config *c, const char *path)
{
    free(c->path);
    c->path = path ? xstrdup(path) : NULL;
    if (!path || access(path, R_OK) != 0) return 0;

    char dir[4096];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = 0; else snprintf(dir, sizeof dir, ".");

    lua_State *L = new_state(dir);
    if (!L) return -1;
    if (luaL_loadfile(L, path) != LUA_OK || lua_pcall(L, 0, 1, 0) != LUA_OK) {
        lw_log("config: %s", lua_tostring(L, -1));
        lua_close(L);
        return -1;
    }
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_getglobal(L, "config");
    }
    apply(L, lua_gettop(L), c);
    lua_settop(L, 0);
    c->L = L;
    return 0;
}

void config_call(Config *c, int ref)
{
    lua_State *L = c->L;
    if (!L || !ref) return;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    lua_getglobal(L, "lwterm");
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        lw_log("lua: %s", lua_tostring(L, -1));
        lua_pop(L, 1);
    }
}
