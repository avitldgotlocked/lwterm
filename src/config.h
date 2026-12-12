#ifndef LW_CONFIG_H
#define LW_CONFIG_H

#include <stdint.h>
#include "term.h"

enum Action {
    ACT_NONE,
    ACT_COPY, ACT_PASTE, ACT_PASTE_SELECTION,
    ACT_FONT_INC, ACT_FONT_DEC, ACT_FONT_RESET,
    ACT_SCROLL_PAGE_UP, ACT_SCROLL_PAGE_DOWN, ACT_SCROLL_HALF_UP, ACT_SCROLL_HALF_DOWN,
    ACT_SCROLL_LINE_UP, ACT_SCROLL_LINE_DOWN, ACT_SCROLL_TOP, ACT_SCROLL_BOTTOM,
    ACT_PREV_PROMPT, ACT_NEXT_PROMPT,
    ACT_CLEAR_HISTORY, ACT_RESET, ACT_SPAWN, ACT_FULLSCREEN,
    ACT_SEARCH_FWD, ACT_SEARCH_BACK, ACT_RELOAD, ACT_QUIT, ACT_CLEAR_SELECTION,
    ACT_IGNORE,
    ACT_CHARS,
    ACT_LUA,
    ACT_COUNT
};

enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4, MOD_SUPER = 8 };
enum { CURSOR_BLOCK, CURSOR_UNDERLINE, CURSOR_BEAM };
enum { STARTUP_WINDOWED, STARTUP_MAXIMIZED, STARTUP_FULLSCREEN };

typedef struct {
    int32_t  key;
    uint16_t mods;
    int      action;
    char    *chars;
    int      lua_ref;
} KeyBinding;

typedef struct Config {
    char    *font_family;
    char    *font_style_family[4];
    char    *font_style_name[4];
    float    font_size;
    int      font_offset_x, font_offset_y, glyph_offset_x, glyph_offset_y;
    int      font_hinting;
    int      bold_is_bright;
    int      builtin_box_drawing;
    int      font_ligatures;

    int      pad_x, pad_y;
    float    opacity;
    int      decorations;
    char    *title;
    int      dynamic_title;
    int      startup_mode;
    int      init_cols, init_rows;
    char    *class_name;
    float    dpi_scale;

    int      scrollback;
    int      scroll_multiplier;

    uint32_t colors[COL_NCOLORS];
    uint32_t cursor_text;
    uint32_t sel_fg, sel_bg;
    uint32_t search_fg, search_bg, search_cur_bg;
    uint32_t bar_fg, bar_bg;
    int      dim_factor_pct;

    int      cursor_style;
    int      cursor_blink;
    int      blink_interval;
    int      blink_timeout;
    int      unfocused_hollow;
    int      beam_thickness;

    char    *shell;
    char   **shell_args;
    int      nshell_args;
    char    *working_dir;
    char   **env;
    int      nenv;

    int      hide_mouse_typing;
    int      sel_to_clipboard;
    char    *semantic_escape;
    int      bell_visual;
    int      bell_duration;
    uint32_t bell_color;
    char    *bell_command;
    int      bell_urgent;
    int      osc52;
    int      live_reload;
    char    *url_launcher;

    KeyBinding *keys;
    int      nkeys;

    char    *path;
    void    *L;
} Config;

void        config_defaults(Config *c);
int         config_load(Config *c, const char *path);
void        config_free(Config *c);
char       *config_default_path(void);
const char *action_name(int a);
void        config_call(Config *c, int ref);

void  app_api_send(const char *s, size_t n);
void  app_api_action(int action);
void  app_api_set_font_size(float pt);
float app_api_get_font_size(void);
char *app_api_selection(void);
void  app_api_spawn(const char *cmd);
void  app_api_set_title(const char *s);

#endif
