/*
 * globe.c - see globe.h.
 *
 * One frame: space, the sea disk, land (scanline-filled polygons, even-odd so
 * lakes and holes cut out), lakes, coast ink, the graticule, the night side
 * and city lights, the limb, then pins clustered into coins, and the sight.
 *
 * Speed: every vertex's sin/cos is computed once into a table (about 1 MB in
 * PSRAM for both layers), so a frame is multiplies only; polygons outside the
 * visible cap are skipped by their bounding box.
 */
#include "globe.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define GLOBE_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#else
#define GLOBE_ALLOC(n) malloc(n)
#endif

#define DEG ((float)M_PI / 180.0f)
#define Q 180.0f
#define CX (GLOBE_W / 2)
#define CY (GLOBE_H / 2)

/* ---- colours (Muninn's day chart, beta.js INK) ---- */
#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define C_SPACE   RGB(0x0e, 0x10, 0x14)
#define C_HALO    RGB(0x2a, 0x34, 0x3c)
#define C_SEA     RGB(0xdf, 0xe9, 0xe7)
#define C_LAND    RGB(0xed, 0xe3, 0xc8)
#define C_COAST   RGB(0x8a, 0x75, 0x50)
#define C_GRAT    RGB(0xa9, 0xbd, 0xb9)
#define C_EQUATOR RGB(0x8f, 0xa6, 0xa2)
#define C_INK     RGB(0x3a, 0x2f, 0x1e)
#define C_NIGHT   RGB(0x14, 0x18, 0x22)
#define C_LIGHT   RGB(0xff, 0xd2, 0x7a)
#define C_FAV     RGB(0xa8, 0x48, 0x1c)
#define C_WTG     RGB(0x46, 0x70, 0x7d)
#define C_BRONZE  RGB(0x8a, 0x6a, 0x3e)
#define C_PINRIM  RGB(0x5e, 0x40, 0x1f)
#define C_CREAM   RGB(0xf7, 0xf0, 0xdc)
#define C_SELECT  RGB(0xb9, 0x5c, 0x2c)

static inline uint16_t mix(uint16_t a, uint16_t b, int t /* 0..32 */)
{
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
    int br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)(((ar + ((br - ar) * t >> 5)) << 11) | ((ag + ((bg - ag) * t >> 5)) << 5) | (ab + ((bb - ab) * t >> 5)));
}

float globe_radius(float zoom)
{
    return 512.0f * powf(2.0f, zoom) / (2.0f * (float)M_PI);
}

/* ---- projection ---- */

typedef struct {
    float R, sp0, cp0, sl0, cl0;
    double lat0, lng0;
    float cap_deg;           /* visible cap around the centre, degrees */
} proj_t;

static void proj_init(proj_t *p, const globe_view_t *v)
{
    p->R = globe_radius(v->zoom);
    p->lat0 = v->lat;
    p->lng0 = v->lng;
    p->sp0 = sinf((float)v->lat * DEG);
    p->cp0 = cosf((float)v->lat * DEG);
    p->sl0 = sinf((float)v->lng * DEG);
    p->cl0 = cosf((float)v->lng * DEG);
    float reach = 260.0f / p->R;   /* half diagonal of the screen, plus a little */
    p->cap_deg = reach >= 1.0f ? 90.0f : asinf(reach) / DEG + 1.0f;
}

/* From precomputed sin/cos. Returns cos(c): < 0 means the far side (then x, y are put on the limb). */
static inline float proj_tab(const proj_t *p, float sp, float cp, float sl, float cl, float *x, float *y)
{
    float cdl = cl * p->cl0 + sl * p->sl0;
    float sdl = sl * p->cl0 - cl * p->sl0;
    float px = p->R * cp * sdl;
    float py = p->R * (sp * p->cp0 - cp * p->sp0 * cdl);
    float cosc = sp * p->sp0 + cp * p->cp0 * cdl;
    if (cosc < 0) {
        float d = sqrtf(px * px + py * py);
        if (d > 1e-6f) { px *= p->R / d; py *= p->R / d; }
    }
    *x = CX + px;
    *y = CY - py;
    return cosc;
}

/* Precise, for pins and lines (double: few points, deep zoom). */
static float proj_pt(const proj_t *p, double lat, double lng, float *x, float *y)
{
    double la = lat * (M_PI / 180), dl = (lng - p->lng0) * (M_PI / 180), la0 = p->lat0 * (M_PI / 180);
    double cp = cos(la), sdl = sin(dl), hs = sin(dl / 2);
    double px = p->R * cp * sdl;
    /* sin(la - la0) + sin(la0) cos(la) (1 - cos dl), without the cancellation of the textbook form */
    double py = p->R * (sin(la - la0) + sin(la0) * cp * 2 * hs * hs);
    double cosc = sin(la0) * sin(la) + cos(la0) * cp * cos(dl);
    *x = (float)(CX + px);
    *y = (float)(CY - py);
    return (float)cosc;
}

/* ---- vertex tables ---- */

typedef struct { float sp, cp, sl, cl; } trig_t;
typedef struct { const globe_layer_t *layer; trig_t *t; } table_t;
static table_t s_tab[4];
static uint32_t s_max_poly_pts;

static trig_t *table_for(const globe_layer_t *L)
{
    for (int i = 0; i < 4; i++) if (s_tab[i].layer == L) return s_tab[i].t;
    int slot = 0;
    while (slot < 4 && s_tab[slot].layer) slot++;
    if (slot == 4) return NULL;
    uint32_t n = L->rings[L->polys[L->npolys]];
    trig_t *t = GLOBE_ALLOC(n * sizeof(trig_t));
    if (!t) return NULL;
    for (uint32_t i = 0; i < n; i++) {
        float la = L->pts[2 * i] / Q * DEG, ln = L->pts[2 * i + 1] / Q * DEG;
        t[i].sp = sinf(la); t[i].cp = cosf(la); t[i].sl = sinf(ln); t[i].cl = cosf(ln);
    }
    for (uint32_t j = 0; j < L->npolys; j++) {
        uint32_t a = L->rings[L->polys[j]], b = L->rings[L->polys[j + 1]];
        if (b - a > s_max_poly_pts) s_max_poly_pts = b - a;
    }
    s_tab[slot].layer = L;
    s_tab[slot].t = t;
    return t;
}

static bool poly_visible(const proj_t *p, const globe_layer_t *L, uint32_t j)
{
    if (p->cap_deg >= 60) return true;
    const int16_t *b = &L->bbox[4 * j];
    float la0 = b[0] / Q, la1 = b[1] / Q, ln0 = b[2] / Q, ln1 = b[3] / Q;
    if (la0 > p->lat0 + p->cap_deg || la1 < p->lat0 - p->cap_deg) return false;
    float edge = fabsf((float)p->lat0) + p->cap_deg;
    if (edge >= 85 || ln1 - ln0 > 300) return true;
    float half = p->cap_deg / cosf(edge * DEG);
    float c = (float)p->lng0;
    for (int k = -1; k <= 1; k++) {
        float lo = c - half + 360 * k, hi = c + half + 360 * k;
        if (ln1 >= lo && ln0 <= hi) return true;
    }
    return false;
}

/* ---- polygon fill (even-odd, active edge list) ---- */

typedef struct { int16_t y0, y1; float x, dxdy; } edge_t;
static edge_t *s_edges;
static float *s_px, *s_py;
static uint32_t s_cap;

static bool scratch(uint32_t n)
{
    if (n <= s_cap) return true;
    free(s_edges); free(s_px); free(s_py);
    s_edges = GLOBE_ALLOC(n * sizeof(edge_t));
    s_px = GLOBE_ALLOC(n * sizeof(float));
    s_py = GLOBE_ALLOC(n * sizeof(float));
    s_cap = (s_edges && s_px && s_py) ? n : 0;
    return s_cap != 0;
}

static int edge_cmp(const void *a, const void *b)
{
    return ((const edge_t *)a)->y0 - ((const edge_t *)b)->y0;
}

static void fill_poly(uint16_t *fb, const proj_t *p, const globe_layer_t *L, const trig_t *T, uint32_t j, uint16_t color)
{
    uint32_t r0 = L->polys[j], r1 = L->polys[j + 1];
    uint32_t a = L->rings[r0], b = L->rings[r1];
    if (!scratch(b - a)) return;
    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
    bool any_front = false;
    for (uint32_t i = a; i < b; i++) {
        float x, y;
        if (proj_tab(p, T[i].sp, T[i].cp, T[i].sl, T[i].cl, &x, &y) >= 0) any_front = true;
        s_px[i - a] = x; s_py[i - a] = y;
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
        if (y < miny) miny = y;
        if (y > maxy) maxy = y;
    }
    if (!any_front || maxx < 0 || minx >= GLOBE_W || maxy < 0 || miny >= GLOBE_H) return;

    int ne = 0;
    for (uint32_t r = r0; r < r1; r++) {
        uint32_t s = L->rings[r] - a, e = L->rings[r + 1] - a;
        for (uint32_t i = s; i < e; i++) {
            uint32_t k = (i + 1 < e) ? i + 1 : s;
            float x0 = s_px[i], y0 = s_py[i], x1 = s_px[k], y1 = s_py[k];
            if (y0 == y1) continue;
            if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
            /* scanline centres y + 0.5 in [y0, y1) */
            float fy0 = ceilf(y0 - 0.5f), fy1 = ceilf(y1 - 0.5f) - 1;
            if (fy1 < 0 || fy0 >= GLOBE_H || fy1 < fy0) continue;
            float dxdy = (x1 - x0) / (y1 - y0);
            if (fy0 < 0) fy0 = 0;
            if (fy1 > GLOBE_H - 1) fy1 = GLOBE_H - 1;
            edge_t *E = &s_edges[ne++];
            E->y0 = (int16_t)fy0; E->y1 = (int16_t)fy1;
            E->x = x0 + (fy0 + 0.5f - y0) * dxdy;
            E->dxdy = dxdy;
        }
    }
    if (ne < 2) return;
    qsort(s_edges, ne, sizeof(edge_t), edge_cmp);

    /* active edges: indices kept in s_px (reused as scratch), crossings in s_py */
    int *act = (int *)s_px;
    int nact = 0, next = 0;
    for (int y = s_edges[0].y0; y < GLOBE_H && (next < ne || nact); y++) {
        while (next < ne && s_edges[next].y0 == y) act[nact++] = next++;
        if (!nact) { if (next < ne) y = s_edges[next].y0 - 1; continue; }
        int nx = 0;
        for (int i = 0; i < nact;) {
            edge_t *E = &s_edges[act[i]];
            if (E->y1 < y) { act[i] = act[--nact]; continue; }
            s_py[nx++] = E->x;
            E->x += E->dxdy;
            i++;
        }
        /* insertion sort: few crossings per row */
        for (int i = 1; i < nx; i++) {
            float v = s_py[i]; int k = i - 1;
            while (k >= 0 && s_py[k] > v) { s_py[k + 1] = s_py[k]; k--; }
            s_py[k + 1] = v;
        }
        uint16_t *row = fb + y * GLOBE_W;
        for (int i = 0; i + 1 < nx; i += 2) {
            float xa = s_py[i], xb = s_py[i + 1];
            int x0 = (int)ceilf(xa - 0.5f), x1 = (int)ceilf(xb - 0.5f) - 1;
            if (x0 < 0) x0 = 0;
            if (x1 > GLOBE_W - 1) x1 = GLOBE_W - 1;
            for (int x = x0; x <= x1; x++) row[x] = color;
        }
    }
}

/* ---- lines ---- */

static inline void plot(uint16_t *fb, int x, int y, uint16_t c)
{
    if ((unsigned)x < GLOBE_W && (unsigned)y < GLOBE_H) fb[y * GLOBE_W + x] = c;
}

/* Liang-Barsky clip to the screen, then Bresenham. */
static void line(uint16_t *fb, float x0, float y0, float x1, float y1, uint16_t c)
{
    float t0 = 0, t1 = 1, dx = x1 - x0, dy = y1 - y0;
    float P[4] = {-dx, dx, -dy, dy}, Qv[4] = {x0, GLOBE_W - 1 - x0, y0, GLOBE_H - 1 - y0};
    for (int i = 0; i < 4; i++) {
        if (P[i] == 0) { if (Qv[i] < 0) return; continue; }
        float r = Qv[i] / P[i];
        if (P[i] < 0) { if (r > t1) return; if (r > t0) t0 = r; }
        else { if (r < t0) return; if (r < t1) t1 = r; }
    }
    int xa = (int)lroundf(x0 + t0 * dx), ya = (int)lroundf(y0 + t0 * dy);
    int xb = (int)lroundf(x0 + t1 * dx), yb = (int)lroundf(y0 + t1 * dy);
    int sx = xa < xb ? 1 : -1, sy = ya < yb ? 1 : -1;
    int ddx = abs(xb - xa), ddy = -abs(yb - ya), err = ddx + ddy;
    for (;;) {
        plot(fb, xa, ya, c);
        if (xa == xb && ya == yb) break;
        int e2 = 2 * err;
        if (e2 >= ddy) { err += ddy; xa += sx; }
        if (e2 <= ddx) { err += ddx; ya += sy; }
    }
}

static void stroke_poly(uint16_t *fb, const proj_t *p, const globe_layer_t *L, const trig_t *T, uint32_t j, uint16_t color)
{
    for (uint32_t r = L->polys[j]; r < L->polys[j + 1]; r++) {
        uint32_t s = L->rings[r], e = L->rings[r + 1];
        float px = 0, py = 0;
        bool pfront = false;
        for (uint32_t i = s; i <= e; i++) {
            uint32_t k = i < e ? i : s;
            float x, y;
            bool front = proj_tab(p, T[k].sp, T[k].cp, T[k].sl, T[k].cl, &x, &y) >= 0;
            if (i > s && front && pfront) {
                /* skip the cut edges Natural Earth adds along the antimeridian and the south pole */
                uint32_t km = (i - 1 < e) ? i - 1 : s;
                int16_t la0 = L->pts[2 * km], ln0 = L->pts[2 * km + 1], la1 = L->pts[2 * k], ln1 = L->pts[2 * k + 1];
                bool cut = (abs(ln0) >= 32390 && abs(ln1) >= 32390) || (la0 <= -16180 && la1 <= -16180);
                if (!cut) line(fb, px, py, x, y, color);
            }
            px = x; py = y; pfront = front;
        }
    }
}

static void draw_layer(uint16_t *fb, const proj_t *p, const globe_layer_t *L, uint16_t fill, uint16_t edge)
{
    const trig_t *T = table_for(L);
    if (!T) return;
    if (!scratch(s_max_poly_pts)) return;
    for (uint32_t j = 0; j < L->npolys; j++) {
        if (!poly_visible(p, L, j)) continue;
        fill_poly(fb, p, L, T, j, fill);
        if (edge) stroke_poly(fb, p, L, T, j, edge);
    }
}

/* ---- graticule ---- */

static void polyline_geo(uint16_t *fb, const proj_t *p, double la0, double ln0, double la1, double ln1, int steps, uint16_t c)
{
    float px = 0, py = 0;
    bool pf = false;
    for (int i = 0; i <= steps; i++) {
        double t = (double)i / steps;
        float x, y;
        bool f = proj_pt(p, la0 + (la1 - la0) * t, ln0 + (ln1 - ln0) * t, &x, &y) >= 0;
        if (i && f && pf) line(fb, px, py, x, y, c);
        px = x; py = y; pf = f;
    }
}

static void graticule(uint16_t *fb, const proj_t *p, float zoom)
{
    int step = zoom < 2.5f ? 30 : zoom < 5 ? 10 : zoom < 7 ? 5 : 0;
    if (!step) return;
    double span = p->cap_deg >= 60 ? 180 : p->cap_deg * 1.5;
    double lo = p->lat0 - span, hi = p->lat0 + span;
    if (lo < -80) lo = -80;
    if (hi > 80) hi = 80;
    int seg = 72;
    for (int ln = -180; ln < 180; ln += step) {
        if (span < 180) {
            double d = fmod(ln - p->lng0 + 540.0, 360.0) - 180.0;
            if (fabs(d) > span / fmax(0.1, cos(fmin(85, fabs(p->lat0) + span) * M_PI / 180))) continue;
        }
        polyline_geo(fb, p, lo, ln, hi, ln, seg, C_GRAT);
    }
    for (int la = -80; la <= 80; la += step) {
        if (la < lo || la > hi) continue;
        double half = span >= 180 ? 180 : fmin(180, span / fmax(0.1, cos(fmin(85, fabs((double)la)) * M_PI / 180)));
        polyline_geo(fb, p, la, p->lng0 - half, la, p->lng0 + half, 144, la == 0 ? C_EQUATOR : C_GRAT);
    }
}

/* ---- night ---- */

void globe_subsolar(int64_t t, float *lat, float *lng)
{
    double days = (double)t / 86400.0;           /* since 1970-01-01 */
    double n = days - 10957.5;                   /* since J2000.0 */
    double L = fmod(280.460 + 0.9856474 * n, 360.0);
    double g = fmod(357.528 + 0.9856003 * n, 360.0) * M_PI / 180;
    double lam = (L + 1.915 * sin(g) + 0.020 * sin(2 * g)) * M_PI / 180;
    double eps = (23.439 - 0.0000004 * n) * M_PI / 180;
    double dec = asin(sin(eps) * sin(lam));
    double ra = atan2(cos(eps) * sin(lam), cos(lam)) * 180 / M_PI;
    double gmst = fmod(280.46061837 + 360.98564736629 * n, 360.0);
    double lon = ra - gmst;
    lon = fmod(lon + 540.0, 360.0) - 180.0;
    *lat = (float)(dec * 180 / M_PI);
    *lng = (float)lon;
}

/* Sun direction in the view's frame: x east, y north, z towards the viewer. */
static void sun_in_view(const proj_t *p, float slat, float slng, float *sx, float *sy, float *sz)
{
    float cs = cosf(slat * DEG), wx = cs * cosf(slng * DEG), wy = cs * sinf(slng * DEG), wz = sinf(slat * DEG);
    *sx = -p->sl0 * wx + p->cl0 * wy;
    *sy = -p->sp0 * p->cl0 * wx - p->sp0 * p->sl0 * wy + p->cp0 * wz;
    *sz = p->cp0 * p->cl0 * wx + p->cp0 * p->sl0 * wy + p->sp0 * wz;
}

/* 0 = day .. 32 = full night, in Muninn's engraved bands */
static inline int night_level(float alt)
{
    float n = (0.02f - alt) / 0.24f;
    if (n <= 0) return 0;
    if (n >= 1) return 23;
    return ((int)(n * 5) + 1) * 23 / 6;
}

static void shade(uint16_t *fb, const proj_t *p, const globe_scene_t *s, float zoom)
{
    bool night = s->night && zoom < 7.5f;
    bool rim = p->R < 900;
    if (!night && !rim) return;
    float sx = 0, sy = 0, sz = 0;
    if (night) sun_in_view(p, s->sun_lat, s->sun_lng, &sx, &sy, &sz);
    float inv = 1.0f / p->R, R2 = p->R * p->R;
    for (int y = 0; y < GLOBE_H; y++) {
        float Y = (CY - y - 0.5f);
        float Y2 = Y * Y;
        if (Y2 >= R2) continue;
        float xr = sqrtf(R2 - Y2);
        int x0 = (int)ceilf(CX - xr), x1 = (int)floorf(CX + xr);
        if (x0 < 0) x0 = 0;
        if (x1 > GLOBE_W - 1) x1 = GLOBE_W - 1;
        uint16_t *row = fb + y * GLOBE_W;
        for (int x = x0; x <= x1; x++) {
            float X = (x + 0.5f - CX) * inv, Yn = Y * inv;
            float z2 = 1 - X * X - Yn * Yn;
            float Z = z2 > 0 ? sqrtf(z2) : 0;
            int t = 0;
            if (night) t = night_level(X * sx + Yn * sy + Z * sz);
            if (rim && Z < 0.35f) {
                int r = (int)((0.35f - Z) * 30);
                if (r > t) t = t + (r - t) / 2;
            }
            if (t) row[x] = mix(row[x], C_NIGHT, t);
        }
    }
    if (!night) return;
    for (uint32_t i = 0; i < globe_cities.n; i++) {
        const int16_t *c = &globe_cities.pts[3 * i];
        float x, y;
        if (proj_pt(p, c[0] / Q, c[1] / Q, &x, &y) < 0.05f) continue;
        if (x < 1 || y < 1 || x >= GLOBE_W - 1 || y >= GLOBE_H - 1) continue;
        float X = (x - CX) * inv, Yn = (CY - y) * inv, z2 = 1 - X * X - Yn * Yn;
        int lv = night_level(X * sx + Yn * sy + (z2 > 0 ? sqrtf(z2) : 0) * sz);
        if (lv < 12) continue;
        int xi = (int)x, yi = (int)y;
        uint16_t *px = &fb[yi * GLOBE_W + xi];
        *px = mix(*px, C_LIGHT, lv + 6);
        if (c[2] >= 2) {
            int t = c[2] == 3 ? lv : lv / 2;
            px[1] = mix(px[1], C_LIGHT, t); px[-1] = mix(px[-1], C_LIGHT, t);
            px[GLOBE_W] = mix(px[GLOBE_W], C_LIGHT, t); px[-GLOBE_W] = mix(px[-GLOBE_W], C_LIGHT, t);
        }
    }
}

/* ---- discs and digits ---- */

static void disc(uint16_t *fb, int cx, int cy, int r, uint16_t fill, uint16_t rim)
{
    int r2 = r * r, ri2 = (r - 1) * (r - 1);
    for (int y = -r; y <= r; y++) {
        int yy = cy + y;
        if ((unsigned)yy >= GLOBE_H) continue;
        for (int x = -r; x <= r; x++) {
            int xx = cx + x, d = x * x + y * y;
            if ((unsigned)xx >= GLOBE_W || d > r2) continue;
            fb[yy * GLOBE_W + xx] = d > ri2 ? rim : fill;
        }
    }
}

static void ring(uint16_t *fb, int cx, int cy, int r, int w, uint16_t c)
{
    int ro = r * r, ri = (r - w) * (r - w);
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++) {
            int d = x * x + y * y;
            if (d <= ro && d > ri) plot(fb, cx + x, cy + y, c);
        }
}

/* 3x5 digits, drawn at 2x */
static const uint16_t DIGITS[11] = {
    075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717, 002720,
};

static void digits(uint16_t *fb, int cx, int cy, const char *s, uint16_t c)
{
    int n = (int)strlen(s), w = n * 8 - 2, x = cx - w / 2, y = cy - 5;
    for (int i = 0; i < n; i++, x += 8) {
        int d = s[i] == '+' ? 10 : s[i] - '0';
        if (d < 0 || d > 10) continue;
        for (int r = 0; r < 5; r++)
            for (int k = 0; k < 3; k++)
                if (DIGITS[d] >> ((4 - r) * 3 + (2 - k)) & 1)
                    for (int a = 0; a < 2; a++)
                        for (int b = 0; b < 2; b++) plot(fb, x + k * 2 + b, y + r * 2 + a, c);
    }
}

/* ---- pins: clustered into coins on a screen grid, like the app's coins ---- */

#define CELL 28
#define GRID ((GLOBE_W + CELL - 1) / CELL)

typedef struct { float sx, sy; double slat, slng; uint16_t n, fav; int32_t first; } cell_t;

static void pins(uint16_t *fb, const proj_t *p, const globe_scene_t *s, globe_hits_t *hits)
{
    static cell_t cells[GRID * GRID];
    memset(cells, 0, sizeof cells);
    float sel_x = -1, sel_y = -1;
    for (int i = 0; i < s->npins; i++) {
        float x, y;
        if (proj_pt(p, s->pins[i].lat, s->pins[i].lng, &x, &y) < 0) continue;
        if (x < 0 || y < 0 || x >= GLOBE_W || y >= GLOBE_H) continue;
        if (i == s->selected) { sel_x = x; sel_y = y; }
        cell_t *c = &cells[(int)(y / CELL) * GRID + (int)(x / CELL)];
        if (!c->n) c->first = i;
        c->n++;
        c->fav += s->pins[i].fav;
        c->sx += x; c->sy += y;
        c->slat += s->pins[i].lat; c->slng += s->pins[i].lng;
    }
    if (hits) hits->n = 0;
    for (int k = 0; k < GRID * GRID; k++) {
        cell_t *c = &cells[k];
        if (!c->n) continue;
        int x = (int)lroundf(c->sx / c->n), y = (int)lroundf(c->sy / c->n), r;
        if (c->n == 1) {
            r = 4;
            disc(fb, x, y, r, s->pins[c->first].fav ? C_FAV : C_WTG, C_PINRIM);
        } else {
            int lg = 0;
            for (int v = c->n; v > 1; v >>= 1) lg++;
            r = 8 + (lg > 4 ? 4 : lg);
            int ratio = c->fav * 32 / c->n;   /* slate -> bronze -> sienna, as the app's coins */
            uint16_t col = ratio < 16 ? mix(C_WTG, C_BRONZE, ratio * 2) : mix(C_BRONZE, C_FAV, (ratio - 16) * 2);
            disc(fb, x, y, r, col, C_PINRIM);
            ring(fb, x, y, r - 2, 1, mix(col, C_CREAM, 12));
            char buf[8];
            if (c->n > 999) strcpy(buf, "999+");
            else { int v = c->n, j = 0; char t[4]; while (v) { t[j++] = (char)('0' + v % 10); v /= 10; } int o = 0; while (j) buf[o++] = t[--j]; buf[o] = 0; }
            digits(fb, x, y, buf, C_CREAM);
        }
        if (hits && hits->n < GLOBE_MAX_HITS) {
            globe_hit_t *h = &hits->hit[hits->n++];
            h->x = (int16_t)x; h->y = (int16_t)y; h->r = (int16_t)r; h->count = c->n;
            h->pin = c->n == 1 ? c->first : -1;
            h->lat = (float)(c->slat / c->n); h->lng = (float)(c->slng / c->n);
        }
    }
    if (sel_x >= 0) {
        ring(fb, (int)lroundf(sel_x), (int)lroundf(sel_y), 9, 2, C_SELECT);
    }
}

/* ---- the frame ---- */

void globe_pan(globe_view_t *v, float dx, float dy)
{
    float R = globe_radius(v->zoom);
    double c = cos(v->lat * M_PI / 180);
    v->lat += dy / R * (180 / M_PI);
    if (v->lat > 85) v->lat = 85;
    if (v->lat < -85) v->lat = -85;
    v->lng -= dx / (R * (c < 0.05 ? 0.05 : c)) * (180 / M_PI);
    v->lng = fmod(v->lng + 540.0, 360.0) - 180.0;
}

void globe_render(uint16_t *fb, const globe_view_t *v, const globe_scene_t *s, globe_hits_t *hits)
{
    proj_t p;
    proj_init(&p, v);
    float R = p.R;

    /* space, halo and sea */
    for (int i = 0; i < GLOBE_W * GLOBE_H; i++) fb[i] = C_SPACE;
    if (R < 260) {
        ring(fb, CX, CY, (int)R + 3, 3, C_HALO);
        disc(fb, CX, CY, (int)R, C_SEA, C_SEA);
    } else {
        for (int i = 0; i < GLOBE_W * GLOBE_H; i++) fb[i] = C_SEA;
    }

    bool fine = v->zoom >= 2.5f;
    draw_layer(fb, &p, fine ? &globe_land50 : &globe_land110, C_LAND, C_COAST);
    draw_layer(fb, &p, fine ? &globe_lakes50 : &globe_lakes110, C_SEA, C_COAST);
    graticule(fb, &p, v->zoom);
    shade(fb, &p, s, v->zoom);
    if (R < 260) ring(fb, CX, CY, (int)R, 1, C_COAST);
    pins(fb, &p, s, hits);

    /* the sight, from region zoom */
    if (v->zoom > 3) {
        ring(fb, CX, CY, 7, 1, C_INK);
        line(fb, CX - 13, CY, CX - 9, CY, C_INK);
        line(fb, CX + 9, CY, CX + 13, CY, C_INK);
        line(fb, CX, CY - 13, CX, CY - 9, C_INK);
        line(fb, CX, CY + 9, CX, CY + 13, C_INK);
    }
}
