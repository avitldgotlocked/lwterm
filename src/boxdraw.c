#include "boxdraw.h"
#include "util.h"

#include <math.h>
#include <string.h>

static const char *const box_arms[128] = {
    "0101", "0202", "1010", "2020", "0101", "0202", "1010", "2020",
    "0101", "0202", "1010", "2020", "0110", "0210", "0120", "0220",
    "0011", "0012", "0021", "0022", "1100", "1200", "2100", "2200",
    "1001", "1002", "2001", "2002", "1110", "1210", "2110", "1120",
    "2120", "2210", "1220", "2220", "1011", "1012", "2011", "1021",
    "2021", "2012", "1022", "2022", "0111", "0112", "0211", "0212",
    "0121", "0122", "0221", "0222", "1101", "1102", "1201", "1202",
    "2101", "2102", "2201", "2202", "1111", "1112", "1211", "1212",
    "2111", "1121", "2121", "2112", "2211", "1122", "1221", "2212",
    "1222", "2122", "2221", "2222", "0101", "0202", "1010", "2020",
    "0303", "3030", "0310", "0130", "0330", "0013", "0031", "0033",
    "1300", "3100", "3300", "1003", "3001", "3003", "1310", "3130",
    "3330", "1013", "3031", "3033", "0313", "0131", "0333", "1303",
    "3101", "3303", "1313", "3131", "3333", NULL,   NULL,   NULL,
    NULL,   NULL,   NULL,   NULL,   "0001", "1000", "0100", "0010",
    "0002", "2000", "0200", "0020", "0201", "1020", "0102", "2010",
};

typedef struct {
    uint8_t *a;
    int w, h;
} Canvas;

static void fill(Canvas *c, int x0, int y0, int x1, int y1, uint8_t v)
{
    x0 = MAX(x0, 0); y0 = MAX(y0, 0);
    x1 = MIN(x1, c->w); y1 = MIN(y1, c->h);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if (c->a[y * c->w + x] < v) c->a[y * c->w + x] = v;
}

typedef struct {
    int t1, t2, d;
} Metrics;

static int thick(const Metrics *m, int type) { return type == 2 ? m->t2 : m->t1; }

static int lo_edge(int p, int t) { return p - t / 2; }
static int hi_edge(int p, int t) { return p - t / 2 + t; }

static void draw_arm(Canvas *c, const Metrics *m, const int *arms, int dir)
{
    int type = arms[dir];
    if (!type) return;
    int horiz = dir == 1 || dir == 3;
    int across_c = horiz ? c->h / 2 : c->w / 2;
    int along_c = horiz ? c->w / 2 : c->h / 2;
    int len = horiz ? c->w : c->h;
    int pos = dir == 1 || dir == 2;
    int pa = horiz ? arms[0] : arms[3];
    int pb = horiz ? arms[2] : arms[1];
    int opp = arms[(dir + 2) % 4];
    int T = 0, dbl = 0;
    if (pa == 3 || pb == 3) dbl = 1;
    if (pa && pa != 3) T = MAX(T, thick(m, pa));
    if (pb && pb != 3) T = MAX(T, thick(m, pb));

    int noff = 0, offs[2], ks[2], kts[2];
    int t;
    if (type == 3) {
        t = m->t1;
        for (int side = 0; side < 2; side++) {
            int same = side == 0 ? pa : pb, other = side == 0 ? pb : pa;
            int k, kt;
            if (same == 3) { k = m->d; kt = m->t1; }
            else if (same) { k = 0; kt = thick(m, same); }
            else if (opp) { k = 0; kt = m->t1; }
            else if (other == 3) { k = -m->d; kt = m->t1; }
            else if (other) { k = 0; kt = thick(m, other); }
            else { k = 0; kt = m->t1; }
            offs[noff] = side == 0 ? -m->d : m->d;
            ks[noff] = k;
            kts[noff++] = kt;
        }
    } else {
        t = thick(m, type);
        int k, kt;
        if (!opp && dbl) { k = m->d; kt = m->t1; }
        else if (dbl) { k = -m->d; kt = m->t1; }
        else if (T) { k = 0; kt = T; }
        else { k = 0; kt = t; }
        offs[noff] = 0;
        ks[noff] = k;
        kts[noff++] = kt;
    }
    for (int i = 0; i < noff; i++) {
        int c0 = lo_edge(across_c + offs[i], t), c1 = c0 + t;
        int a0, a1;
        if (pos) { a0 = lo_edge(along_c + ks[i], kts[i]); a1 = len; }
        else { a0 = 0; a1 = hi_edge(along_c - ks[i], kts[i]); }
        if (horiz) fill(c, a0, c0, a1, c1, 255);
        else fill(c, c0, a0, c1, a1, 255);
    }
}

static void draw_arc(Canvas *c, const Metrics *m, uint32_t cp)
{
    int t = m->t1;
    int cx = c->w / 2, cy = c->h / 2;
    double lx = cx - t / 2 + t / 2.0;
    double ly = cy - t / 2 + t / 2.0;
    double r = MIN(c->w, c->h) / 2.0;
    int right = cp == 0x256D || cp == 0x2570;
    int down = cp == 0x256D || cp == 0x256E;
    double ax = lx + (right ? r : -r);
    double ay = ly + (down ? r : -r);
    for (int y = 0; y < c->h; y++) {
        for (int x = 0; x < c->w; x++) {
            double px = x + 0.5, py = y + 0.5;
            int in_q = (right ? px >= lx - t && px <= ax : px <= lx + t && px >= ax) &&
                       (down ? py >= ly - t && py <= ay : py <= ly + t && py >= ay);
            if (!in_q) continue;
            double dist = fabs(hypot(px - ax, py - ay) - r);
            double a = t / 2.0 + 0.5 - dist;
            if (a > 0) {
                uint8_t v = (uint8_t)(MIN(a, 1.0) * 255);
                if (c->a[y * c->w + x] < v) c->a[y * c->w + x] = v;
            }
        }
    }
    int x0 = (int)floor(ax), y0 = (int)floor(ay);
    int tx = cx - t / 2, ty = cy - t / 2;
    if (right) fill(c, x0, ty, c->w, ty + t, 255); else fill(c, 0, ty, x0 + 1, ty + t, 255);
    if (down) fill(c, tx, y0, tx + t, c->h, 255); else fill(c, tx, 0, tx + t, y0 + 1, 255);
}

static int blocks(Canvas *c, uint32_t cp)
{
    int w = c->w, h = c->h;
    int hw = w / 2, hh = h / 2;
    if (cp >= 0x2581 && cp <= 0x2588) {
        int n = (int)(cp - 0x2580);
        fill(c, 0, h - (h * n + 4) / 8, w, h, 255);
        return 1;
    }
    if (cp >= 0x2589 && cp <= 0x258F) {
        int n = 8 - (int)(cp - 0x2588);
        fill(c, 0, 0, (w * n + 4) / 8, h, 255);
        return 1;
    }
    switch (cp) {
    case 0x2580: fill(c, 0, 0, w, hh, 255); return 1;
    case 0x2590: fill(c, hw, 0, w, h, 255); return 1;
    case 0x2591: fill(c, 0, 0, w, h, 64); return 1;
    case 0x2592: fill(c, 0, 0, w, h, 128); return 1;
    case 0x2593: fill(c, 0, 0, w, h, 192); return 1;
    case 0x2594: fill(c, 0, 0, w, MAX(1, (h + 4) / 8), 255); return 1;
    case 0x2595: fill(c, w - MAX(1, (w + 4) / 8), 0, w, h, 255); return 1;
    }
    if (cp >= 0x2596 && cp <= 0x259F) {
        static const uint8_t q[10] = {
            0x4, 0x8, 0x1, 0x1 | 0x4 | 0x8, 0x1 | 0x8, 0x1 | 0x2 | 0x4, 0x1 | 0x2 | 0x8, 0x2, 0x2 | 0x4, 0x2 | 0x4 | 0x8,
        };
        uint8_t b = q[cp - 0x2596];
        if (b & 1) fill(c, 0, 0, hw, hh, 255);
        if (b & 2) fill(c, hw, 0, w, hh, 255);
        if (b & 4) fill(c, 0, hh, hw, h, 255);
        if (b & 8) fill(c, hw, hh, w, h, 255);
        return 1;
    }
    return 0;
}

static int powerline(Canvas *c, uint32_t cp, int t)
{
    if (cp < 0xE0B0 || cp > 0xE0B3) return 0;
    int w = c->w, h = c->h;
    int mirror = cp == 0xE0B2 || cp == 0xE0B3;
    int solid = cp == 0xE0B0 || cp == 0xE0B2;
    const int S = 4;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int cov = 0;
            for (int sy = 0; sy < S; sy++)
                for (int sx = 0; sx < S; sx++) {
                    double px = x + (sx + 0.5) / S, py = y + (sy + 0.5) / S;
                    if (mirror) px = w - px;
                    double half = h / 2.0;
                    double xe = py <= half ? py / half * w : (h - py) / half * w;
                    if (solid) cov += px <= xe;
                    else {
                        double slope = w / half;
                        double d = fabs(px - xe) / sqrt(1 + slope * slope);
                        cov += d <= t / 2.0 + 0.25;
                    }
                }
            uint8_t v = (uint8_t)(cov * 255 / (S * S));
            if (c->a[y * w + x] < v) c->a[y * w + x] = v;
        }
    }
    return 1;
}

int boxdraw_render(uint32_t cp, int w, int h, int thickness, uint8_t *alpha)
{
    if (!boxdraw_handles(cp)) return 0;
    memset(alpha, 0, (size_t)w * (size_t)h);
    Canvas c = {alpha, w, h};
    Metrics m;
    m.t1 = MAX(1, thickness);
    m.t2 = MAX(2, m.t1 * 2);
    m.d = m.t1 + MAX(1, m.t1 / 2);

    if (cp >= 0x2500 && cp <= 0x257F) {
        if (cp >= 0x256D && cp <= 0x2570) { draw_arc(&c, &m, cp); return 1; }
        const char *s = box_arms[cp - 0x2500];
        if (!s) return 0;
        int arms[4] = {s[0] - '0', s[1] - '0', s[2] - '0', s[3] - '0'};
        for (int d = 0; d < 4; d++) draw_arm(&c, &m, arms, d);
        return 1;
    }
    if (cp >= 0x2580 && cp <= 0x259F) return blocks(&c, cp);
    return powerline(&c, cp, m.t1);
}

int boxdraw_handles(uint32_t cp)
{
    if (cp >= 0x2500 && cp <= 0x257F) return box_arms[cp - 0x2500] != NULL || (cp >= 0x256D && cp <= 0x2570);
    if (cp >= 0x2580 && cp <= 0x259F) return 1;
    return cp >= 0xE0B0 && cp <= 0xE0B3;
}

void sprite_underline(int style, int w, int h, int t, uint8_t *alpha)
{
    memset(alpha, 0, (size_t)w * (size_t)h);
    Canvas c = {alpha, w, h};
    t = MAX(1, t);
    switch (style) {
    case UL_SPRITE_CURLY: {
        double amp = (h - t) / 2.0;
        double mid = h / 2.0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                double px = x + 0.5, py = y + 0.5;
                double wy = mid - amp * cos(2 * M_PI * px / w);
                double slope = amp * 2 * M_PI / w * sin(2 * M_PI * px / w);
                double d = fabs(py - wy) / sqrt(1 + slope * slope);
                double a = t / 2.0 + 0.5 - d;
                if (a > 0) alpha[y * w + x] = (uint8_t)(MIN(a, 1.0) * 255);
            }
        break;
    }
    case UL_SPRITE_DOTTED: {
        int period = MAX(2, t * 2);
        int n = MAX(1, w / period);
        for (int i = 0; i < n; i++) {
            int x0 = i * w / n;
            fill(&c, x0, 0, x0 + MAX(1, (w / n) / 2), t, 255);
        }
        break;
    }
    case UL_SPRITE_DASHED: {
        int gap = MAX(1, w / 4);
        fill(&c, gap / 2, 0, w - gap / 2 - gap % 2, t, 255);
        break;
    }
    }
}
