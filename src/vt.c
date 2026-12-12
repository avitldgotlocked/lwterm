#include "vt.h"
#include "term.h"

#include <string.h>

enum {
    S_GROUND,
    S_ESC,
    S_ESC_INT,
    S_CSI_ENTRY,
    S_CSI_PARAM,
    S_CSI_INT,
    S_CSI_IGNORE,
    S_OSC,
    S_DCS_ENTRY,
    S_DCS_PARAM,
    S_DCS_INT,
    S_DCS_PASS,
    S_DCS_IGNORE,
    S_SOS,
    S_APC,
};

void vt_init(VtParser *p)
{
    memset(p, 0, sizeof *p);
}

void vt_free(VtParser *p)
{
    buf_free(&p->str);
}

static void clear(VtParser *p)
{
    p->nparams = 0;
    p->have_param = 0;
    p->submask = 0;
    p->params[0] = 0;
    p->ninter = 0;
    p->priv = 0;
}

static void str_start(VtParser *p)
{
    p->str.len = 0;
    p->str_overflow = 0;
}

static void str_put(VtParser *p, uint8_t c)
{
    if (p->str.len >= VT_MAX_STRING) {
        p->str_overflow = 1;
        return;
    }
    buf_push(&p->str, &c, 1);
}

static void collect(VtParser *p, uint8_t c)
{
    if (p->ninter < VT_MAX_INTER) p->inter[p->ninter++] = (char)c;
}

static void param_byte(VtParser *p, uint8_t c)
{
    if (c == ';' || c == ':') {
        if (p->nparams < VT_MAX_PARAMS - 1) {
            p->nparams++;
            p->params[p->nparams] = 0;
            if (c == ':') p->submask |= 1u << p->nparams;
        }
        p->have_param = 1;
        return;
    }
    if (!p->have_param) { p->have_param = 1; }
    int *v = &p->params[p->nparams];
    if (*v < 100000) *v = *v * 10 + (c - '0');
}

static int finish_params(VtParser *p)
{
    return p->have_param ? p->nparams + 1 : 0;
}

static void osc_end(Term *t, VtParser *p, int bel)
{
    if (!p->str_overflow) {
        buf_push(&p->str, "", 1);
        p->str.len--;
        term_vt_osc(t, p->str.data ? p->str.data : "", p->str.len, bel);
    }
}

static void dcs_end(Term *t, VtParser *p)
{
    if (!p->str_overflow) {
        buf_push(&p->str, "", 1);
        p->str.len--;
        term_vt_dcs(t, p->priv, p->params, finish_params(p), p->inter, p->ninter, p->dcs_final,
                    p->str.data ? p->str.data : "", p->str.len);
    }
}

static void leave_string(Term *t, VtParser *p)
{
    if (p->state == S_OSC) osc_end(t, p, 0);
    else if (p->state == S_DCS_PASS) dcs_end(t, p);
    else if (p->state == S_APC && !p->str_overflow) term_vt_apc(t, p->str.data ? p->str.data : "", p->str.len);
}

void vt_feed(Term *t, const uint8_t *buf, size_t len)
{
    VtParser *p = &t->vt;

    for (size_t i = 0; i < len; i++) {
        uint8_t c = buf[i];

        if (p->state == S_GROUND) {
            if (p->need) {
                if ((c & 0xC0) == 0x80) {
                    p->cp = (p->cp << 6) | (c & 0x3F);
                    if (--p->need == 0) {
                        uint32_t cp = p->cp;
                        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
                        term_vt_print(t, cp);
                    }
                    continue;
                }
                p->need = 0;
                term_vt_print(t, 0xFFFD);
            }
            if (c >= 0x20 && c < 0x7F) {
                size_t j = i;
                while (j < len && buf[j] >= 0x20 && buf[j] < 0x7F) j++;
                term_vt_print_ascii(t, buf + i, j - i);
                i = j - 1;
                continue;
            }
            if (c >= 0x80) {
                if ((c & 0xE0) == 0xC0) { p->cp = c & 0x1F; p->need = 1; }
                else if ((c & 0xF0) == 0xE0) { p->cp = c & 0x0F; p->need = 2; }
                else if ((c & 0xF8) == 0xF0) { p->cp = c & 0x07; p->need = 3; }
                else term_vt_print(t, 0xFFFD);
                continue;
            }
            if (c == 0x1B) { p->state = S_ESC; clear(p); continue; }
            if (c == 0x7F) continue;
            term_vt_execute(t, c);
            continue;
        }

        if (c == 0x18 || c == 0x1A) {
            p->state = S_GROUND;
            if (c == 0x1A) term_vt_print(t, 0xFFFD);
            continue;
        }
        if (c == 0x1B) {
            leave_string(t, p);
            p->state = S_ESC;
            clear(p);
            continue;
        }

        switch (p->state) {
        case S_ESC:
            if (c < 0x20) { term_vt_execute(t, c); break; }
            if (c >= 0x20 && c <= 0x2F) { collect(p, c); p->state = S_ESC_INT; break; }
            if (c == '[') { clear(p); p->state = S_CSI_ENTRY; break; }
            if (c == ']') { str_start(p); p->state = S_OSC; break; }
            if (c == 'P') { clear(p); str_start(p); p->state = S_DCS_ENTRY; break; }
            if (c == '_') { str_start(p); p->state = S_APC; break; }
            if (c == 'X' || c == '^') { p->state = S_SOS; break; }
            if (c == 0x7F) break;
            term_vt_esc(t, p->inter, p->ninter, (char)c);
            p->state = S_GROUND;
            break;

        case S_ESC_INT:
            if (c < 0x20) { term_vt_execute(t, c); break; }
            if (c >= 0x20 && c <= 0x2F) { collect(p, c); break; }
            if (c == 0x7F) break;
            term_vt_esc(t, p->inter, p->ninter, (char)c);
            p->state = S_GROUND;
            break;

        case S_CSI_ENTRY:
        case S_CSI_PARAM:
            if (c < 0x20) { term_vt_execute(t, c); break; }
            if ((c >= '0' && c <= '9') || c == ';' || c == ':') {
                param_byte(p, c);
                p->state = S_CSI_PARAM;
                break;
            }
            if (c >= 0x3C && c <= 0x3F) {
                if (p->state == S_CSI_ENTRY) { p->priv = (char)c; p->state = S_CSI_PARAM; }
                else p->state = S_CSI_IGNORE;
                break;
            }
            if (c >= 0x20 && c <= 0x2F) { collect(p, c); p->state = S_CSI_INT; break; }
            if (c >= 0x40 && c <= 0x7E) {
                term_vt_csi(t, p->priv, p->params, finish_params(p), p->submask, p->inter, p->ninter, (char)c);
                p->state = S_GROUND;
                break;
            }
            if (c >= 0x80) { p->state = S_CSI_IGNORE; }
            break;

        case S_CSI_INT:
            if (c < 0x20) { term_vt_execute(t, c); break; }
            if (c >= 0x20 && c <= 0x2F) { collect(p, c); break; }
            if (c >= 0x40 && c <= 0x7E) {
                term_vt_csi(t, p->priv, p->params, finish_params(p), p->submask, p->inter, p->ninter, (char)c);
                p->state = S_GROUND;
                break;
            }
            p->state = S_CSI_IGNORE;
            break;

        case S_CSI_IGNORE:
            if (c < 0x20) { term_vt_execute(t, c); break; }
            if (c >= 0x40 && c <= 0x7E) p->state = S_GROUND;
            break;

        case S_OSC:
            if (c == 0x07) { osc_end(t, p, 1); p->state = S_GROUND; break; }
            if (c < 0x20) break;
            str_put(p, c);
            break;

        case S_DCS_ENTRY:
        case S_DCS_PARAM:
            if (c < 0x20) break;
            if ((c >= '0' && c <= '9') || c == ';' || c == ':') {
                param_byte(p, c);
                p->state = S_DCS_PARAM;
                break;
            }
            if (c >= 0x3C && c <= 0x3F) {
                if (p->state == S_DCS_ENTRY) { p->priv = (char)c; p->state = S_DCS_PARAM; }
                else p->state = S_DCS_IGNORE;
                break;
            }
            if (c >= 0x20 && c <= 0x2F) { collect(p, c); p->state = S_DCS_INT; break; }
            if (c >= 0x40 && c <= 0x7E) { p->dcs_final = (char)c; p->state = S_DCS_PASS; break; }
            p->state = S_DCS_IGNORE;
            break;

        case S_DCS_INT:
            if (c < 0x20) break;
            if (c >= 0x20 && c <= 0x2F) { collect(p, c); break; }
            if (c >= 0x40 && c <= 0x7E) { p->dcs_final = (char)c; p->state = S_DCS_PASS; break; }
            p->state = S_DCS_IGNORE;
            break;

        case S_DCS_PASS:
            if (c == 0x07) { dcs_end(t, p); p->state = S_GROUND; break; }
            str_put(p, c);
            break;

        case S_APC:
            if (c == 0x07) {
                if (!p->str_overflow) term_vt_apc(t, p->str.data ? p->str.data : "", p->str.len);
                p->state = S_GROUND;
                break;
            }
            str_put(p, c);
            break;

        case S_DCS_IGNORE:
        case S_SOS:
            if (c == 0x07) p->state = S_GROUND;
            break;
        }
    }
}
