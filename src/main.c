#include "config.h"
#include "font.h"
#include "gl.h"
#include "icon.h"
#include "input.h"
#include "ptyio.h"
#include "render.h"
#include "search.h"
#include "selection.h"
#include "term.h"
#include "util.h"

#include <SDL.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PARSE_BUDGET_MS 10
#define SYNC_TIMEOUT_MS 150

typedef struct {
    Config         cfg;
    SDL_Window    *win;
    SDL_GLContext  gl;
    Font          *font;
    Renderer      *rend;
    Term          *term;
    Pty           *pty;
    Selection      sel;
    Search         search;

    Uint32         ev_pty, ev_config;
    int            running;
    int            hold;
    int            child_exited;
    int            focused;
    int            dirty;
    float          scale;
    float          font_size;
    int            win_w, win_h, draw_w, draw_h;
    int            pad_x, pad_y;
    int            skip_text;
    int            mouse_buttons;
    int            mouse_col, mouse_row;
    int            mouse_hidden;
    int            selecting;
    char           preedit[256];
    uint64_t       blink_start;
    uint64_t       last_input;
    uint64_t       bell_start;
    int            reload_pending;
    int            last_phase;
    uint64_t       last_draw;
    int            fullscreen;
    int64_t        link_line;
    int            link_x0, link_x1;
    SDL_Cursor    *cur_text, *cur_hand;
    char         **argv0;
    char          *exe;
} App;

static App *g_app;

static struct { uint64_t frames, draw_us, swap_us, parse_us, bytes; } stats;

static uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static void spawn_detached(char *const argv[])
{
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        if (fork() == 0) {
            signal(SIGCHLD, SIG_DFL);
            execvp(argv[0], argv);
            _exit(127);
        }
        _exit(0);
    }
    if (pid > 0) waitpid(pid, NULL, 0);
}

static void on_pty_data(void *ud)
{
    App *a = ud;
    SDL_Event ev = {0};
    ev.type = a->ev_pty;
    SDL_PushEvent(&ev);
}

static void term_write_cb(void *ud, const char *s, size_t n)
{
    App *a = ud;
    if (a->pty) pty_write(a->pty, s, n);
}

static void clipboard_set_cb(void *ud, int primary, const char *text)
{
    (void)ud;
    if (primary) SDL_SetPrimarySelectionText(text);
    else SDL_SetClipboardText(text);
}

static char *clipboard_get_cb(void *ud, int primary)
{
    (void)ud;
    char *s = primary ? SDL_GetPrimarySelectionText() : SDL_GetClipboardText();
    if (!s) return NULL;
    char *r = xstrdup(s);
    SDL_free(s);
    return r;
}

static int sdl_mods(Uint16 m)
{
    int r = 0;
    if (m & KMOD_SHIFT) r |= MOD_SHIFT;
    if (m & KMOD_CTRL) r |= MOD_CTRL;
    if (m & KMOD_LALT) r |= MOD_ALT;
    if ((m & KMOD_RALT) && !(m & KMOD_MODE)) r |= MOD_ALT;
    if (m & KMOD_GUI) r |= MOD_SUPER;
    return r;
}

static void update_scale(App *a)
{
    SDL_GetWindowSize(a->win, &a->win_w, &a->win_h);
    SDL_GL_GetDrawableSize(a->win, &a->draw_w, &a->draw_h);
    a->scale = a->win_w > 0 ? (float)a->draw_w / (float)a->win_w : 1.0f;
    if (a->scale <= 0) a->scale = 1;
    a->pad_x = (int)(a->cfg.pad_x * a->scale);
    a->pad_y = (int)(a->cfg.pad_y * a->scale);
}

static float font_dpi(App *a)
{
    float user = a->cfg.dpi_scale > 0 ? a->cfg.dpi_scale : 1.0f;
    return 96.0f * a->scale * user;
}

static void grid_size(App *a, int *cols, int *rows)
{
    int cw = font_cell_w(a->font), ch = font_cell_h(a->font);
    *cols = MAX(2, (a->draw_w - 2 * a->pad_x) / cw);
    *rows = MAX(1, (a->draw_h - 2 * a->pad_y) / ch);
}

static void apply_size(App *a)
{
    update_scale(a);
    render_resize(a->rend, a->draw_w, a->draw_h);
    int cols, rows;
    grid_size(a, &cols, &rows);
    a->term->cell_w = font_cell_w(a->font);
    a->term->cell_h = font_cell_h(a->font);
    if (cols != a->term->cols || rows != a->term->rows) {
        term_resize(a->term, cols, rows);
        if (a->pty) pty_resize(a->pty, cols, rows, cols * a->term->cell_w, rows * a->term->cell_h);
        sel_clear(&a->sel);
    }
    a->dirty = 1;
}

static Font *make_font(App *a, float size)
{
    FontSpec fs = {0};
    fs.family = a->cfg.font_family;
    for (int i = 0; i < 4; i++) {
        fs.style_family[i] = a->cfg.font_style_family[i];
        fs.style_name[i] = a->cfg.font_style_name[i];
    }
    fs.size = size;
    fs.dpi = font_dpi(a);
    fs.offset_x = a->cfg.font_offset_x;
    fs.offset_y = a->cfg.font_offset_y;
    fs.glyph_offset_x = a->cfg.glyph_offset_x;
    fs.glyph_offset_y = a->cfg.glyph_offset_y;
    fs.hinting = a->cfg.font_hinting;
    return font_new(&fs);
}

static void set_font_size(App *a, float size)
{
    size = CLAMP(size, 4.0f, 200.0f);
    a->font_size = size;
    Font *nf = make_font(a, size);
    render_set_font(a->rend, nf);
    font_free(a->font);
    a->font = nf;
    apply_size(a);
}

static void paste_text(App *a, const char *s)
{
    if (!s || !*s) return;
    Buf b = {0};
    int bracketed = (a->term->modes & MODE_BRACKETED) != 0;
    if (bracketed) buf_pushs(&b, "\033[200~");
    for (const char *p = s; *p; p++) {
        if (*p == '\r' && p[1] == '\n') continue;
        if (*p == '\n') { buf_push(&b, "\r", 1); continue; }
        if (bracketed && *p == '\033') continue;
        buf_push(&b, p, 1);
    }
    if (bracketed) buf_pushs(&b, "\033[201~");
    pty_write(a->pty, b.data, b.len);
    buf_free(&b);
    term_scroll_view_to(a->term, 0);
}

static void do_paste(App *a, int primary)
{
    char *s = primary ? SDL_GetPrimarySelectionText() : SDL_GetClipboardText();
    paste_text(a, s);
    SDL_free(s);
}

static void do_copy(App *a, int to_clipboard, int to_primary)
{
    char *s = sel_text(&a->sel, a->term);
    if (!s) return;
    if (to_clipboard) SDL_SetClipboardText(s);
    if (to_primary) SDL_SetPrimarySelectionText(s);
    free(s);
}

static char *link_at(App *a, int64_t line, int x, int *x0, int *x1)
{
    Term *t = a->term;
    Line *l = term_abs_line(t, line);
    if (!l) return NULL;
    const Cell *c = line_cell(l, x);
    if (c->link) {
        uint16_t id = c->link;
        int s = x, e = x;
        while (s > 0 && line_cell(l, s - 1)->link == id) s--;
        while (e + 1 < t->cols && line_cell(l, e + 1)->link == id) e++;
        *x0 = s;
        *x1 = e;
        return xstrdup(term_link(t, id));
    }
    char text[4096];
    int colmap[1024];
    int n = 0, cols = MIN(t->cols, 1023);
    for (int i = 0; i < cols && n < (int)sizeof text - 5; i++) {
        const Cell *ci = line_cell(l, i);
        if (ci->attr & ATTR_WIDE_SPACER) continue;
        uint32_t ch = ci->ch ? ci->ch : ' ';
        if (ch >= 0x80) ch = '?';
        colmap[n] = i;
        text[n++] = (char)ch;
    }
    text[n] = 0;
    static const char *schemes[] = {"https://", "http://", "file://", "ftp://", "mailto:", "git://", "ssh://"};
    for (int i = 0; i < n; i++) {
        for (size_t k = 0; k < ARRAY_LEN(schemes); k++) {
            size_t sl = strlen(schemes[k]);
            if (strncmp(text + i, schemes[k], sl)) continue;
            int e = i + (int)sl;
            while (e < n && text[e] > ' ' && !strchr("<>\"'`{}|\\^", text[e])) e++;
            while (e > i && strchr(".,:;!?)]", text[e - 1])) {
                if (text[e - 1] == ')') {
                    int open = 0, close = 0;
                    for (int q = i; q < e; q++) { open += text[q] == '('; close += text[q] == ')'; }
                    if (open >= close) break;
                }
                e--;
            }
            int s0 = colmap[i], s1 = colmap[e - 1];
            if (x >= s0 && x <= s1 && e - i > (int)sl) {
                *x0 = s0;
                *x1 = s1;
                char *u = xmalloc((size_t)(e - i) + 1);
                memcpy(u, text + i, (size_t)(e - i));
                u[e - i] = 0;
                return u;
            }
            i = e;
            break;
        }
    }
    return NULL;
}

static void open_url(App *a, const char *url)
{
    char *argv[] = {a->cfg.url_launcher, (char *)url, NULL};
    if (a->cfg.url_launcher) spawn_detached(argv);
}

static void spawn_instance(App *a, const char *cmd)
{
    char cwd[PATH_MAX] = "";
    char link[64];
    snprintf(link, sizeof link, "/proc/%d/cwd", (int)pty_pid(a->pty));
    ssize_t n = readlink(link, cwd, sizeof cwd - 1);
    if (n > 0) cwd[n] = 0; else cwd[0] = 0;
    char *argv[16];
    int k = 0;
    argv[k++] = a->exe;
    if (a->cfg.path) { argv[k++] = "--config"; argv[k++] = a->cfg.path; }
    if (cwd[0]) { argv[k++] = "--working-directory"; argv[k++] = cwd; }
    if (cmd) { argv[k++] = "-e"; argv[k++] = "/bin/sh"; argv[k++] = "-c"; argv[k++] = (char *)cmd; }
    argv[k] = NULL;
    spawn_detached(argv);
}

static void jump_prompt(App *a, int dir)
{
    Term *t = a->term;
    int64_t top = term_view_to_abs(t, 0);
    int64_t first = term_abs_first(t), last = term_abs_last(t);
    for (int64_t ln = top + dir; ln >= first && ln <= last; ln += dir) {
        Line *l = term_abs_line(t, ln);
        if (l && (l->flags & LINE_PROMPT)) {
            int64_t off = (int64_t)t->sb_pushed - ln;
            term_scroll_view_to(t, (int)CLAMP(off, 0, t->sb_count));
            a->dirty = 1;
            return;
        }
    }
    if (dir > 0) term_scroll_view_to(t, 0);
}

static void do_action(App *a, int act)
{
    Term *t = a->term;
    switch (act) {
    case ACT_COPY: do_copy(a, 1, 0); break;
    case ACT_PASTE: do_paste(a, 0); break;
    case ACT_PASTE_SELECTION: do_paste(a, 1); break;
    case ACT_FONT_INC: set_font_size(a, a->font_size + 1); break;
    case ACT_FONT_DEC: set_font_size(a, a->font_size - 1); break;
    case ACT_FONT_RESET: set_font_size(a, a->cfg.font_size); break;
    case ACT_SCROLL_PAGE_UP: term_scroll_view(t, t->rows); break;
    case ACT_SCROLL_PAGE_DOWN: term_scroll_view(t, -t->rows); break;
    case ACT_SCROLL_HALF_UP: term_scroll_view(t, t->rows / 2); break;
    case ACT_SCROLL_HALF_DOWN: term_scroll_view(t, -t->rows / 2); break;
    case ACT_SCROLL_LINE_UP: term_scroll_view(t, 1); break;
    case ACT_SCROLL_LINE_DOWN: term_scroll_view(t, -1); break;
    case ACT_SCROLL_TOP: term_scroll_view_to(t, t->sb_count); break;
    case ACT_SCROLL_BOTTOM: term_scroll_view_to(t, 0); break;
    case ACT_PREV_PROMPT: jump_prompt(a, -1); break;
    case ACT_NEXT_PROMPT: jump_prompt(a, 1); break;
    case ACT_CLEAR_HISTORY: term_clear_history(t); sel_clear(&a->sel); break;
    case ACT_RESET: term_reset(t); break;
    case ACT_SPAWN: spawn_instance(a, NULL); break;
    case ACT_FULLSCREEN:
        a->fullscreen = !a->fullscreen;
        SDL_SetWindowFullscreen(a->win, a->fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
        break;
    case ACT_SEARCH_FWD:
    case ACT_SEARCH_BACK:
        search_open(&a->search, t, act == ACT_SEARCH_FWD ? 1 : -1);
        break;
    case ACT_RELOAD: a->reload_pending = 1; break;
    case ACT_QUIT: a->running = 0; break;
    case ACT_CLEAR_SELECTION: sel_clear(&a->sel); break;
    default: break;
    }
    a->dirty = 1;
}

void app_api_send(const char *s, size_t n) { if (g_app && g_app->pty) pty_write(g_app->pty, s, n); }
void app_api_action(int act) { if (g_app && g_app->term) do_action(g_app, act); }
void app_api_set_font_size(float pt) { if (g_app && g_app->rend) set_font_size(g_app, pt); }
float app_api_get_font_size(void) { return g_app ? g_app->font_size : 0; }
char *app_api_selection(void) { return g_app && g_app->term ? sel_text(&g_app->sel, g_app->term) : NULL; }
void app_api_spawn(const char *cmd) { if (g_app && g_app->pty) spawn_instance(g_app, cmd); }
void app_api_set_title(const char *s) { if (g_app && g_app->win) SDL_SetWindowTitle(g_app->win, s); }

static void *watch_thread(void *arg)
{
    App *a = arg;
    char *path = xstrdup(a->cfg.path);
    char *slash = strrchr(path, '/');
    if (!slash) { free(path); return NULL; }
    *slash = 0;
    const char *name = slash + 1;
    int fd = inotify_init1(IN_CLOEXEC);
    if (fd < 0) { free(path); return NULL; }
    if (inotify_add_watch(fd, path, IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE) < 0) {
        close(fd);
        free(path);
        return NULL;
    }
    char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0) { if (errno == EINTR) continue; break; }
        for (char *p = buf; p < buf + n;) {
            struct inotify_event *e = (struct inotify_event *)p;
            if (e->len && !strcmp(e->name, name)) {
                SDL_Event ev = {0};
                ev.type = a->ev_config;
                SDL_PushEvent(&ev);
            }
            p += sizeof *e + e->len;
        }
    }
    close(fd);
    free(path);
    return NULL;
}

static void apply_colors(App *a)
{
    uint32_t cols[COL_NCOLORS];
    memcpy(cols, a->cfg.colors, sizeof cols);
    term_set_default_colors(a->term, cols);
}

static void reload_config(App *a)
{
    Config nc;
    config_defaults(&nc);
    if (config_load(&nc, a->cfg.path) != 0) {
        config_free(&nc);
        return;
    }
    int font_changed = strcmp(nc.font_family ? nc.font_family : "", a->cfg.font_family ? a->cfg.font_family : "") ||
                       nc.font_size != a->cfg.font_size || nc.font_offset_x != a->cfg.font_offset_x ||
                       nc.font_offset_y != a->cfg.font_offset_y || nc.glyph_offset_x != a->cfg.glyph_offset_x ||
                       nc.glyph_offset_y != a->cfg.glyph_offset_y || nc.font_hinting != a->cfg.font_hinting ||
                       nc.dpi_scale != a->cfg.dpi_scale || nc.builtin_box_drawing != a->cfg.builtin_box_drawing ||
                       nc.font_ligatures != a->cfg.font_ligatures;
    for (int i = 0; i < 4; i++) {
        const char *x = nc.font_style_family[i] ? nc.font_style_family[i] : "";
        const char *y = a->cfg.font_style_family[i] ? a->cfg.font_style_family[i] : "";
        if (strcmp(x, y)) font_changed = 1;
    }
    Config old = a->cfg;
    a->cfg = nc;
    config_free(&old);
    apply_colors(a);
    term_set_scrollback(a->term, a->cfg.scrollback);
    a->term->osc52 = a->cfg.osc52;
    a->sel.word_sep = a->cfg.semantic_escape;
    if (font_changed) set_font_size(a, a->cfg.font_size);
    else apply_size(a);
    if (!a->cfg.dynamic_title || !a->term->title) SDL_SetWindowTitle(a->win, a->cfg.title ? a->cfg.title : "lwterm");
    lw_log("config reloaded");
    a->dirty = 1;
}

static void reset_blink(App *a)
{
    a->blink_start = now_ms();
    a->last_input = a->blink_start;
}

static void user_typed(App *a)
{
    reset_blink(a);
    if (a->term->scroll_off) term_scroll_view_to(a->term, 0);
    if (a->cfg.hide_mouse_typing && !a->mouse_hidden) {
        SDL_ShowCursor(SDL_DISABLE);
        a->mouse_hidden = 1;
    }
    a->dirty = 1;
}

static const KeyBinding *find_binding(App *a, int32_t key, int mods)
{
    for (int i = a->cfg.nkeys - 1; i >= 0; i--) {
        const KeyBinding *k = &a->cfg.keys[i];
        if (k->key == key && k->mods == mods) return k;
    }
    return NULL;
}

static void search_key(App *a, SDL_Keysym ks)
{
    int mods = sdl_mods(ks.mod);
    switch (ks.sym) {
    case SDLK_ESCAPE:
        search_close(&a->search);
        break;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: {
        int dir = a->search.dir * ((mods & MOD_SHIFT) ? -1 : 1);
        search_next(&a->search, a->term, dir);
        break;
    }
    case SDLK_BACKSPACE:
        search_backspace(&a->search, a->term);
        break;
    case SDLK_u:
        if (mods & MOD_CTRL) { a->search.qlen = 0; a->search.has_match = 0; }
        break;
    default:
        break;
    }
    if (a->search.has_match) {
        int row = term_abs_to_view(a->term, a->search.match_line);
        if (row < 0 || row >= a->term->rows - 1) {
            int64_t off = (int64_t)a->term->sb_pushed - a->search.match_line + a->term->rows / 2;
            term_scroll_view_to(a->term, (int)CLAMP(off, 0, a->term->sb_count));
        }
    }
    a->dirty = 1;
}

static void key_down(App *a, SDL_Keysym ks, int repeat)
{
    a->skip_text = 0;
    int mods = sdl_mods(ks.mod);
    if (a->search.active) {
        if (ks.sym == SDLK_ESCAPE || ks.sym == SDLK_RETURN || ks.sym == SDLK_KP_ENTER ||
            ks.sym == SDLK_BACKSPACE || (ks.sym == SDLK_u && (mods & MOD_CTRL))) {
            search_key(a, ks);
            a->skip_text = 1;
            return;
        }
    }
    const KeyBinding *b = find_binding(a, ks.sym, mods);
    if (b && b->action != ACT_NONE) {
        a->skip_text = ks.sym >= 0x20 && ks.sym < 0x7F;
        switch (b->action) {
        case ACT_CHARS: if (b->chars) { pty_write(a->pty, b->chars, strlen(b->chars)); user_typed(a); } break;
        case ACT_LUA: config_call(&a->cfg, b->lua_ref); break;
        case ACT_IGNORE: break;
        default: do_action(a, b->action); break;
        }
        a->dirty = 1;
        return;
    }
    if (a->search.active) return;
    char buf[128];
    int follows = 0;
    int n = 0;
    if (term_kkbd_flags(a->term)) n = input_key_kitty(a->term, ks.sym, mods, repeat ? 2 : 1, buf, &follows);
    if (n <= 0) n = input_key(a->term, ks.sym, mods, buf, &follows);
    if (n > 0) {
        pty_write(a->pty, buf, (size_t)n);
        a->skip_text = follows;
        user_typed(a);
    }
}

static void text_input(App *a, const char *text)
{
    if (a->skip_text) { a->skip_text = 0; return; }
    if (a->search.active) {
        search_input(&a->search, a->term, text);
        if (a->search.has_match) {
            int row = term_abs_to_view(a->term, a->search.match_line);
            if (row < 0 || row >= a->term->rows - 1) {
                int64_t off = (int64_t)a->term->sb_pushed - a->search.match_line + a->term->rows / 2;
                term_scroll_view_to(a->term, (int)CLAMP(off, 0, a->term->sb_count));
            }
        }
        a->dirty = 1;
        return;
    }
    pty_write(a->pty, text, strlen(text));
    a->preedit[0] = 0;
    user_typed(a);
}

static void mouse_cell(App *a, int mx, int my, int *col, int *row)
{
    float px = (float)mx * a->scale - (float)a->pad_x, py = (float)my * a->scale - (float)a->pad_y;
    int c = (int)(px / (float)font_cell_w(a->font)), r = (int)(py / (float)font_cell_h(a->font));
    if (px < 0) c = -1;
    if (py < 0) r = -1;
    *col = c;
    *row = r;
}

static int mouse_reporting(App *a, int mods)
{
    return a->term->mouse_mode != MOUSE_NONE && !(mods & MOD_SHIFT);
}

static void report_mouse(App *a, int button, int event, int col, int row, int mods)
{
    char buf[64];
    col = CLAMP(col, 0, a->term->cols - 1);
    row = CLAMP(row, 0, a->term->rows - 1);
    int n = input_mouse(a->term, button, event, col, row, mods, buf);
    if (n > 0) pty_write(a->pty, buf, (size_t)n);
}

static int sdl_button(int b)
{
    switch (b) {
    case SDL_BUTTON_LEFT: return MB_LEFT;
    case SDL_BUTTON_MIDDLE: return MB_MIDDLE;
    case SDL_BUTTON_RIGHT: return MB_RIGHT;
    default: return -1;
    }
}

static void mouse_button(App *a, SDL_MouseButtonEvent *e, int down)
{
    int mods = sdl_mods(SDL_GetModState());
    int col, row;
    mouse_cell(a, e->x, e->y, &col, &row);
    int b = sdl_button(e->button);
    if (b < 0) return;
    if (down) a->mouse_buttons |= 1 << b; else a->mouse_buttons &= ~(1 << b);

    if (mouse_reporting(a, mods)) {
        report_mouse(a, b, down ? ME_PRESS : ME_RELEASE, col, row, mods);
        return;
    }
    Term *t = a->term;
    col = CLAMP(col, 0, t->cols - 1);
    row = CLAMP(row, 0, t->rows - 1);
    Pos p = {term_view_to_abs(t, row), col};

    if (b == MB_LEFT) {
        if (down) {
            if ((mods & MOD_CTRL) && e->clicks == 1) {
                int x0, x1;
                char *url = link_at(a, p.line, p.x, &x0, &x1);
                if (url) { open_url(a, url); free(url); return; }
            }
            int mode = e->clicks >= 3 ? SEL_LINE : e->clicks == 2 ? SEL_WORD : SEL_CHAR;
            a->sel.word_sep = a->cfg.semantic_escape;
            sel_start(&a->sel, t, p, mode, (mods & MOD_CTRL) != 0);
            a->selecting = 1;
        } else {
            a->selecting = 0;
            do_copy(a, a->cfg.sel_to_clipboard, 1);
        }
    } else if (b == MB_MIDDLE && down) {
        do_paste(a, 1);
    } else if (b == MB_RIGHT && down && a->sel.active) {
        sel_update(&a->sel, t, p);
        do_copy(a, a->cfg.sel_to_clipboard, 1);
    }
    a->dirty = 1;
}

static void update_link_hover(App *a, int col, int row, int mods)
{
    int64_t old = a->link_line;
    int ox0 = a->link_x0;
    a->link_line = -1;
    if ((mods & MOD_CTRL) && col >= 0 && row >= 0 && col < a->term->cols && row < a->term->rows) {
        int x0, x1;
        int64_t line = term_view_to_abs(a->term, row);
        char *u = link_at(a, line, col, &x0, &x1);
        if (u) {
            a->link_line = line;
            a->link_x0 = x0;
            a->link_x1 = x1;
            free(u);
        }
    }
    SDL_SetCursor(a->link_line >= 0 ? a->cur_hand : a->cur_text);
    if (old != a->link_line || ox0 != a->link_x0) a->dirty = 1;
}

static void mouse_motion(App *a, SDL_MouseMotionEvent *e)
{
    if (a->mouse_hidden) { SDL_ShowCursor(SDL_ENABLE); a->mouse_hidden = 0; }
    int mods = sdl_mods(SDL_GetModState());
    int col, row;
    mouse_cell(a, e->x, e->y, &col, &row);
    int moved = col != a->mouse_col || row != a->mouse_row;
    a->mouse_col = col;
    a->mouse_row = row;
    update_link_hover(a, col, row, mods);
    if (!moved) return;

    if (mouse_reporting(a, mods) && !a->selecting) {
        int b = MB_NONE;
        if (a->mouse_buttons & 1) b = MB_LEFT;
        else if (a->mouse_buttons & 2) b = MB_MIDDLE;
        else if (a->mouse_buttons & 4) b = MB_RIGHT;
        report_mouse(a, b, ME_MOTION, col, row, mods);
        return;
    }
    if (a->selecting && (a->mouse_buttons & 1)) {
        Term *t = a->term;
        if (row < 0) term_scroll_view(t, 1);
        else if (row >= t->rows) term_scroll_view(t, -1);
        int c = CLAMP(col, 0, t->cols - 1), r = CLAMP(row, 0, t->rows - 1);
        if (col < 0 && row >= 0) c = 0;
        sel_update(&a->sel, t, (Pos){term_view_to_abs(t, r), c});
        a->dirty = 1;
    }
}

static void mouse_wheel(App *a, SDL_MouseWheelEvent *e)
{
    static float acc;
    float dy = e->preciseY;
    if (e->direction == SDL_MOUSEWHEEL_FLIPPED) dy = -dy;
    acc += dy;
    int steps = (int)acc;
    if (!steps) return;
    acc -= (float)steps;
    int mods = sdl_mods(SDL_GetModState());
    Term *t = a->term;
    if (mouse_reporting(a, mods)) {
        int mx, my, col, row;
        SDL_GetMouseState(&mx, &my);
        mouse_cell(a, mx, my, &col, &row);
        for (int i = 0; i < abs(steps); i++)
            report_mouse(a, steps > 0 ? MB_WHEEL_UP : MB_WHEEL_DOWN, ME_PRESS, col, row, mods);
        return;
    }
    int lines = steps * MAX(1, a->cfg.scroll_multiplier);
    if (t->alt_active && (t->modes & MODE_ALT_SCROLL)) {
        const char *seq = (t->modes & MODE_APPCURSOR) ? (lines > 0 ? "\033OA" : "\033OB")
                                                      : (lines > 0 ? "\033[A" : "\033[B");
        for (int i = 0; i < abs(lines); i++) pty_write(a->pty, seq, 3);
        return;
    }
    term_scroll_view(t, lines);
    if (a->selecting) {
        int mx, my, col, row;
        SDL_GetMouseState(&mx, &my);
        mouse_cell(a, mx, my, &col, &row);
        sel_update(&a->sel, t, (Pos){term_view_to_abs(t, CLAMP(row, 0, t->rows - 1)), CLAMP(col, 0, t->cols - 1)});
    }
    a->dirty = 1;
}

static void handle_event(App *a, SDL_Event *e)
{
    if (e->type == a->ev_pty) return;
    if (e->type == a->ev_config) {
        if (a->cfg.live_reload) a->reload_pending = 1;
        return;
    }
    switch (e->type) {
    case SDL_QUIT: a->running = 0; break;
    case SDL_KEYDOWN: key_down(a, e->key.keysym, e->key.repeat); break;
    case SDL_TEXTINPUT: text_input(a, e->text.text); break;
    case SDL_TEXTEDITING:
        snprintf(a->preedit, sizeof a->preedit, "%s", e->edit.text);
        a->dirty = 1;
        break;
    case SDL_MOUSEBUTTONDOWN: mouse_button(a, &e->button, 1); break;
    case SDL_MOUSEBUTTONUP: mouse_button(a, &e->button, 0); break;
    case SDL_MOUSEMOTION: mouse_motion(a, &e->motion); break;
    case SDL_MOUSEWHEEL: mouse_wheel(a, &e->wheel); break;
    case SDL_KEYUP:
        if (!(SDL_GetModState() & KMOD_CTRL) && a->link_line >= 0) update_link_hover(a, -1, -1, 0);
        if ((term_kkbd_flags(a->term) & KKBD_EVENTS) && !a->search.active) {
            char buf[128];
            int follows;
            int n = input_key_kitty(a->term, e->key.keysym.sym, sdl_mods(e->key.keysym.mod), 3, buf, &follows);
            if (n > 0) pty_write(a->pty, buf, (size_t)n);
        }
        break;
    case SDL_WINDOWEVENT:
        switch (e->window.event) {
        case SDL_WINDOWEVENT_SIZE_CHANGED:
        case SDL_WINDOWEVENT_RESIZED:
            apply_size(a);
            break;
        case SDL_WINDOWEVENT_DISPLAY_CHANGED: {
            float old = a->scale;
            update_scale(a);
            if (old != a->scale) set_font_size(a, a->font_size);
            break;
        }
        case SDL_WINDOWEVENT_FOCUS_GAINED:
            a->focused = 1;
            reset_blink(a);
            if (a->term->modes & MODE_FOCUS) pty_write(a->pty, "\033[I", 3);
            a->dirty = 1;
            break;
        case SDL_WINDOWEVENT_FOCUS_LOST:
            a->focused = 0;
            if (a->term->modes & MODE_FOCUS) pty_write(a->pty, "\033[O", 3);
            a->dirty = 1;
            break;
        case SDL_WINDOWEVENT_EXPOSED:
        case SDL_WINDOWEVENT_SHOWN:
        case SDL_WINDOWEVENT_RESTORED:
            a->dirty = 1;
            break;
        }
        break;
    default:
        break;
    }
}

static void process_pty(App *a)
{
    static char buf[1 << 16];
    uint64_t start = now_ms(), pus = now_us();
    for (;;) {
        size_t n = pty_read(a->pty, buf, sizeof buf);
        if (n == 0) break;
        stats.bytes += n;
        term_feed(a->term, buf, n);
        if (now_ms() - start >= PARSE_BUDGET_MS) break;
    }
    stats.parse_us += now_us() - pus;
    Term *t = a->term;
    if (t->dirty) a->dirty = 1;
    if (t->cleared) {
        sel_clear(&a->sel);
        t->cleared = 0;
    }
    if (t->title_dirty) {
        t->title_dirty = 0;
        if (a->cfg.dynamic_title) SDL_SetWindowTitle(a->win, t->title && *t->title ? t->title : a->cfg.title);
    }
    if (t->bell) {
        t->bell = 0;
        if (a->cfg.bell_visual) { a->bell_start = now_ms(); a->dirty = 1; }
        if (!a->focused && (a->cfg.bell_urgent || (t->modes & MODE_URGENT_BELL)))
            SDL_FlashWindow(a->win, SDL_FLASH_UNTIL_FOCUSED);
        if (a->cfg.bell_command) {
            char *argv[] = {"/bin/sh", "-c", a->cfg.bell_command, NULL};
            spawn_detached(argv);
        }
    }
    if (pty_dead(a->pty) && pty_available(a->pty) == 0) {
        if (!a->child_exited) {
            a->child_exited = 1;
            if (!a->hold) a->running = 0;
        }
    }
}

static int cursor_shape(App *a, int *blinks)
{
    int s = a->term->cursor_style;
    if (s == 0) { *blinks = a->cfg.cursor_blink; return a->cfg.cursor_style; }
    *blinks = s % 2 == 1 || s == 0;
    if (s <= 2) return CURSOR_BLOCK;
    if (s <= 4) return CURSOR_UNDERLINE;
    return CURSOR_BEAM;
}

static int blink_phase(App *a, int *timeout)
{
    uint64_t now = now_ms();
    int blinks;
    cursor_shape(a, &blinks);
    if (timeout) *timeout = -1;
    if (!blinks || !a->focused || a->cfg.blink_interval <= 0) return 1;
    if (a->cfg.blink_timeout > 0 && now - a->last_input > (uint64_t)a->cfg.blink_timeout * 1000) return 1;
    uint64_t iv = (uint64_t)a->cfg.blink_interval, el = now - a->blink_start;
    if (timeout) *timeout = (int)MAX(1, iv - el % iv);
    return (el / iv) % 2 == 0;
}

static void draw(App *a)
{
    uint64_t t0 = now_us();
    uint64_t now = now_ms();
    int blinks;
    int shape = cursor_shape(a, &blinks);
    int on = blink_phase(a, NULL);
    a->last_phase = on;
    float bell = 0;
    if (a->bell_start && a->cfg.bell_duration > 0) {
        uint64_t dt = now - a->bell_start;
        if (dt < (uint64_t)a->cfg.bell_duration) bell = 1.0f - (float)dt / (float)a->cfg.bell_duration;
        else a->bell_start = 0;
    }
    char bar[1100];
    const char *barp = NULL;
    if (a->search.active) {
        char q[1024];
        search_text(&a->search, q, sizeof q);
        snprintf(bar, sizeof bar, "%s: %s%s", a->search.dir > 0 ? "Search" : "Backward search", q,
                 a->search.qlen && !a->search.has_match ? "  [no match]" : "");
        barp = bar;
    }
    Frame f = {
        .t = a->term, .cfg = &a->cfg, .sel = &a->sel, .search = &a->search, .focused = a->focused,
        .cursor_shape = shape, .cursor_on = on, .bell = bell, .preedit = a->preedit[0] ? a->preedit : NULL,
        .bar = barp, .link_line = a->link_line, .link_x0 = a->link_x0, .link_x1 = a->link_x1,
        .pad_x = a->pad_x, .pad_y = a->pad_y,
    };
    render_frame(a->rend, &f);
    uint64_t t1 = now_us();
    SDL_GL_SwapWindow(a->win);
    stats.frames++;
    stats.draw_us += t1 - t0;
    stats.swap_us += now_us() - t1;
    a->term->dirty = 0;
    a->dirty = 0;

    SDL_Rect r = {
        (int)((float)(a->pad_x + a->term->cur.x * font_cell_w(a->font)) / a->scale),
        (int)((float)(a->pad_y + a->term->cur.y * font_cell_h(a->font)) / a->scale),
        (int)((float)font_cell_w(a->font) / a->scale), (int)((float)font_cell_h(a->font) / a->scale),
    };
    SDL_SetTextInputRect(&r);
}

static int next_timeout(App *a)
{
    uint64_t now = now_ms();
    int to;
    blink_phase(a, &to);
    if (a->bell_start) to = to < 0 ? 16 : MIN(to, 16);
    if (a->term->modes & MODE_SYNC) {
        uint64_t el = now - a->term->sync_start;
        int rem = el >= SYNC_TIMEOUT_MS ? 0 : (int)(SYNC_TIMEOUT_MS - el);
        to = to < 0 ? rem : MIN(to, rem);
    }
    return to;
}

static void usage(void)
{
    puts("usage: lwterm [options] [-e command [args...]]\n"
         "  -e, --command CMD...        run CMD instead of the shell (must be last)\n"
         "  -c, --config FILE           config file (default: $XDG_CONFIG_HOME/lwterm/lwterm.lua)\n"
         "  -d, --working-directory DIR start in DIR\n"
         "  -T, --title TITLE           window title\n"
         "      --class NAME            window class (WM_CLASS / app_id)\n"
         "      --hold                  keep the window open after the command exits\n"
         "  -v, --version               print version\n"
         "  -h, --help                  this help");
}

int main(int argc, char **argv)
{
    App app;
    memset(&app, 0, sizeof app);
    App *a = &app;
    g_app = a;
    a->link_line = -1;
    a->mouse_col = a->mouse_row = -1;

    const char *config_path = NULL, *cwd = NULL, *title = NULL, *klass = NULL;
    char **cmd = NULL;
    for (int i = 1; i < argc; i++) {
        const char *s = argv[i];
        if ((!strcmp(s, "-e") || !strcmp(s, "--command")) && i + 1 < argc) { cmd = &argv[i + 1]; break; }
        else if ((!strcmp(s, "-c") || !strcmp(s, "--config")) && i + 1 < argc) config_path = argv[++i];
        else if ((!strcmp(s, "-d") || !strcmp(s, "--working-directory")) && i + 1 < argc) cwd = argv[++i];
        else if ((!strcmp(s, "-T") || !strcmp(s, "--title")) && i + 1 < argc) title = argv[++i];
        else if (!strcmp(s, "--class") && i + 1 < argc) klass = argv[++i];
        else if (!strcmp(s, "--hold")) a->hold = 1;
        else if (!strcmp(s, "-v") || !strcmp(s, "--version")) { puts("lwterm 0.1.0"); return 0; }
        else if (!strcmp(s, "-h") || !strcmp(s, "--help")) { usage(); return 0; }
        else { fprintf(stderr, "lwterm: unknown option '%s'\n", s); usage(); return 1; }
    }

    char exe[PATH_MAX];
    ssize_t el = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (el > 0) { exe[el] = 0; a->exe = xstrdup(exe); }
    else a->exe = xstrdup(argv[0]);

    config_defaults(&a->cfg);
    char *path = config_path ? xstrdup(config_path) : config_default_path();
    config_load(&a->cfg, path);
    if (!a->cfg.path) a->cfg.path = path ? xstrdup(path) : NULL;
    free(path);
    if (title) { free(a->cfg.title); a->cfg.title = xstrdup(title); a->cfg.dynamic_title = 0; }
    if (klass) { free(a->cfg.class_name); a->cfg.class_name = xstrdup(klass); }

    signal(SIGPIPE, SIG_IGN);
    if (a->cfg.class_name) {
        setenv("SDL_VIDEO_X11_WMCLASS", a->cfg.class_name, 1);
        setenv("SDL_VIDEO_WAYLAND_WMCLASS", a->cfg.class_name, 1);
        SDL_SetHint("SDL_APP_ID", a->cfg.class_name);
    }
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
    SDL_SetHint(SDL_HINT_IME_SHOW_UI, "1");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) lw_die("SDL_Init: %s", SDL_GetError());

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    if (a->cfg.opacity < 1.0f) SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);

    Uint32 wflags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_HIDDEN;
    if (!a->cfg.decorations) wflags |= SDL_WINDOW_BORDERLESS;
    a->win = SDL_CreateWindow(a->cfg.title ? a->cfg.title : "lwterm", SDL_WINDOWPOS_UNDEFINED,
                              SDL_WINDOWPOS_UNDEFINED, 800, 600, wflags);
    if (!a->win) lw_die("SDL_CreateWindow: %s", SDL_GetError());
    icon_set(a->win);
    a->gl = SDL_GL_CreateContext(a->win);
    int gles = 0;
    if (!a->gl) {
        lw_log("OpenGL 3.3 core unavailable (%s), trying OpenGL ES 3.0", SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        a->gl = SDL_GL_CreateContext(a->win);
        gles = 1;
    }
    if (!a->gl) lw_die("could not create an OpenGL 3.3 or OpenGL ES 3.0 context: %s", SDL_GetError());
    if (gl_load(SDL_GL_GetProcAddress) != 0) lw_die("failed to load OpenGL functions");
    if (SDL_GL_SetSwapInterval(-1) != 0) SDL_GL_SetSwapInterval(1);

    update_scale(a);
    a->font_size = a->cfg.font_size;
    a->font = make_font(a, a->font_size);
    a->rend = render_new(a->font, gles || getenv("LWTERM_FORCE_GLES") != NULL);

    int cw = font_cell_w(a->font), ch = font_cell_h(a->font);
    int ww = (int)((float)(a->cfg.init_cols * cw + 2 * a->pad_x) / a->scale + 0.5f);
    int wh = (int)((float)(a->cfg.init_rows * ch + 2 * a->pad_y) / a->scale + 0.5f);
    SDL_SetWindowSize(a->win, ww, wh);
    SDL_SetWindowMinimumSize(a->win, (int)((float)(cw * 2 + 2 * a->pad_x) / a->scale) + 1,
                             (int)((float)(ch + 2 * a->pad_y) / a->scale) + 1);
    if (a->cfg.opacity < 1.0f) SDL_SetWindowOpacity(a->win, 1.0f);
    update_scale(a);

    int cols, rows;
    grid_size(a, &cols, &rows);
    a->term = term_new(cols, rows, a->cfg.scrollback);
    a->term->ud = a;
    a->term->write = term_write_cb;
    a->term->clipboard_set = clipboard_set_cb;
    a->term->clipboard_get = clipboard_get_cb;
    a->term->osc52 = a->cfg.osc52;
    a->term->cell_w = cw;
    a->term->cell_h = ch;
    apply_colors(a);
    a->sel.word_sep = a->cfg.semantic_escape;
    render_resize(a->rend, a->draw_w, a->draw_h);

    a->ev_pty = SDL_RegisterEvents(2);
    a->ev_config = a->ev_pty + 1;

    char **pargv = NULL;
    if (cmd) pargv = cmd;
    else if (a->cfg.shell) {
        pargv = xcalloc((size_t)a->cfg.nshell_args + 2, sizeof(char *));
        pargv[0] = a->cfg.shell;
        for (int i = 0; i < a->cfg.nshell_args; i++) pargv[i + 1] = a->cfg.shell_args[i];
    }
    PtyOptions po = {
        .program = a->cfg.shell, .argv = pargv, .cwd = cwd ? cwd : a->cfg.working_dir, .env = a->cfg.env,
        .cols = cols, .rows = rows, .pixel_w = cols * cw, .pixel_h = rows * ch,
    };
    a->pty = pty_spawn(&po, on_pty_data, a);
    if (!cmd) free(pargv);
    if (!a->pty) lw_die("could not start the shell");

    if (a->cfg.path && a->cfg.live_reload) {
        pthread_t th;
        if (pthread_create(&th, NULL, watch_thread, a) == 0) pthread_detach(th);
    }

    a->cur_text = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_IBEAM);
    a->cur_hand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
    SDL_SetCursor(a->cur_text);
    if (a->cfg.startup_mode == STARTUP_MAXIMIZED) SDL_MaximizeWindow(a->win);
    if (a->cfg.startup_mode == STARTUP_FULLSCREEN) {
        a->fullscreen = 1;
        SDL_SetWindowFullscreen(a->win, SDL_WINDOW_FULLSCREEN_DESKTOP);
    }
    SDL_ShowWindow(a->win);
    SDL_StartTextInput();
    a->focused = 1;
    reset_blink(a);
    a->running = 1;
    a->dirty = 1;

    while (a->running) {
        int timeout = a->dirty ? 0 : next_timeout(a);
        if (pty_available(a->pty)) timeout = 0;
        SDL_Event ev;
        if (timeout != 0 ? SDL_WaitEventTimeout(&ev, timeout) : SDL_PollEvent(&ev)) {
            handle_event(a, &ev);
            while (SDL_PollEvent(&ev)) handle_event(a, &ev);
        }
        if (!a->running) break;
        process_pty(a);
        if (a->reload_pending) {
            a->reload_pending = 0;
            reload_config(a);
        }
        if (a->bell_start) a->dirty = 1;
        if (blink_phase(a, NULL) != a->last_phase) a->dirty = 1;

        int synced = (a->term->modes & MODE_SYNC) && now_ms() - a->term->sync_start < SYNC_TIMEOUT_MS;
        int backlog = pty_available(a->pty) > 0 && now_ms() - a->last_draw < 33;
        if (a->dirty && !synced && !backlog) {
            draw(a);
            a->last_draw = now_ms();
        }
    }

    if (getenv("LWTERM_STATS") && stats.frames)
        fprintf(stderr, "lwterm: %llu frames, build %.2f ms/frame, swap %.2f ms/frame, parse %.1f MB in %.2f s\n",
                (unsigned long long)stats.frames, stats.draw_us / 1000.0 / (double)stats.frames,
                stats.swap_us / 1000.0 / (double)stats.frames, stats.bytes / 1048576.0, stats.parse_us / 1e6);
    pty_free(a->pty);
    term_free(a->term);
    render_free(a->rend);
    font_free(a->font);
    SDL_FreeCursor(a->cur_text);
    SDL_FreeCursor(a->cur_hand);
    SDL_GL_DeleteContext(a->gl);
    SDL_DestroyWindow(a->win);
    SDL_Quit();
    config_free(&a->cfg);
    free(a->exe);
    return 0;
}
