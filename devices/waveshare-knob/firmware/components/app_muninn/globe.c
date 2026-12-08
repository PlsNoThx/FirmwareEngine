/*
 * globe.c - see globe.h.
 *
 * A frame, in the phone's layer order (beta.js), each with the phone's own
 * colours and opacities:
 *   paper, the sea disk with its engraved scallops, the soft coastal band,
 *   land (country tints to zoom 6.5, plain land after), lakes, then one pass
 *   per pixel for relief, banded night and the limb tone (and paper grain),
 *   the graticule and its named lines, coast ink and sketched borders, city
 *   lamps, the brass ring and axis, coins and pins, the sight.
 *
 * Speed: every vertex's sin/cos is computed once into a table, polygons
 * outside the visible cap are skipped by their bounding box, and while the
 * globe is moving (scene.draft) the relief and grain wait for the frame
 * where it stops.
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

/* ---- colours, from beta.js / beta.css ---- */
#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define HEX(h) RGB(((h) >> 16) & 255, ((h) >> 8) & 255, (h) & 255)
#define C_PAPER     HEX(0xefe6cf)   /* body background */
#define C_SEA       HEX(0xdfe9e7)   /* INK.water */
#define C_WAVE_DK   HEX(0xaec8c6)   /* mn-pat-water strokes */
#define C_WAVE_LT   HEX(0xf2f7f5)
#define C_LAND      HEX(0xede3c8)   /* INK.bg */
#define C_COASTBAND HEX(0x8e9a96)   /* mn-coast-band */
#define C_COASTINK  HEX(0x6b5335)   /* mn-coast-ink */
#define C_WATEREDGE HEX(0x8a7550)   /* INK.waterEdge, the basemap's coast */
#define C_BORDER    HEX(0x8a6540)   /* INK.boundary */
#define C_SKETCH    HEX(0xa5825a)   /* the boundary's sketched twin */
#define C_GRID      HEX(0x6e5a3a)   /* mn-grid */
#define C_GRIDNAMED HEX(0x5c482a)
#define C_HILITE    HEX(0xfbf5e4)   /* hillshade highlight */
#define C_SHADOW    HEX(0x8b7148)   /* hillshade shadow */
#define C_NIGHT     HEX(0x2c2a40)   /* mn-night */
#define C_LIMB      HEX(0x584222)   /* .orb gradient */
#define C_LAMP      HEX(0xffd27a)
#define C_CLOUD     HEX(0xfdfbf4)
#define C_CLOUDSHADOW HEX(0x4a3f2e)
#define C_RIM       HEX(0x7a5a33)   /* the ring frame */
#define C_INK       HEX(0x3a2f1e)
#define C_FAV       HEX(0xa8481c)
#define C_WTG       HEX(0x46707d)
#define C_BRONZE    HEX(0x8a6a3e)
#define C_PINRIM    HEX(0x5e401f)
#define C_COINTEXT  HEX(0xfdf6e6)
#define C_SELECT    HEX(0xb95c2c)

static const uint32_t TINTS[5] = {0xdde3c3, 0xeed9c4, 0xece2ba, 0xd9dfc9, 0xe6dfc6};

static inline uint16_t mix(uint16_t a, uint16_t b, int t /* 0..256 */)
{
    if (t <= 0) return a;
    if (t >= 256) return b;
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
    int br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)(((ar + ((br - ar) * t >> 8)) << 11) | ((ag + ((bg - ag) * t >> 8)) << 5) | (ab + ((bb - ab) * t >> 8)));
}

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
/* linear interpolation over zoom stops, like a MapLibre "interpolate" */
static float zi(float z, float z0, float v0, float z1, float v1)
{
    if (z <= z0) return v0;
    if (z >= z1) return v1;
    return v0 + (v1 - v0) * (z - z0) / (z1 - z0);
}

float globe_radius(float zoom)
{
    return 512.0f * powf(2.0f, zoom) / (2.0f * (float)M_PI);
}

/* ---- fast trig for the per-pixel pass ---- */

static inline float fast_atan2f(float y, float x)
{
    float ax = fabsf(x), ay = fabsf(y);
    float mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx == 0) return 0;
    float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    return y < 0 ? -r : r;
}

/* ---- projection ---- */

typedef struct {
    float R, sp0, cp0, sl0, cl0;
    double lat0, lng0;
    float cap_deg;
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
    float reach = 260.0f / p->R;
    p->cap_deg = reach >= 1.0f ? 90.0f : asinf(reach) / DEG + 1.0f;
}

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

static float proj_pt(const proj_t *p, double lat, double lng, float *x, float *y)
{
    double la = lat * (M_PI / 180), dl = (lng - p->lng0) * (M_PI / 180), la0 = p->lat0 * (M_PI / 180);
    double cp = cos(la), sdl = sin(dl), hs = sin(dl / 2);
    double px = p->R * cp * sdl;
    double py = p->R * (sin(la - la0) + sin(la0) * cp * 2 * hs * hs);
    double cosc = sin(la0) * sin(la) + cos(la0) * cp * cos(dl);
    *x = (float)(CX + px);
    *y = (float)(CY - py);
    return (float)cosc;
}

/* ---- vertex tables ---- */

typedef struct { float sp, cp, sl, cl; } trig_t;
typedef struct { const globe_layer_t *layer; trig_t *t; } table_t;
#define NTAB 6
static table_t s_tab[NTAB];
static uint32_t s_max_poly_pts;

static trig_t *table_for(const globe_layer_t *L)
{
    for (int i = 0; i < NTAB; i++) if (s_tab[i].layer == L) return s_tab[i].t;
    int slot = 0;
    while (slot < NTAB && s_tab[slot].layer) slot++;
    if (slot == NTAB) return NULL;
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
static uint8_t *s_front;
static uint32_t s_cap;

static bool scratch(uint32_t n)
{
    if (n <= s_cap) return true;
    free(s_edges); free(s_px); free(s_py); free(s_front);
    s_edges = GLOBE_ALLOC(n * sizeof(edge_t));
    s_px = GLOBE_ALLOC(n * sizeof(float));
    s_py = GLOBE_ALLOC(n * sizeof(float));
    s_front = GLOBE_ALLOC(n);
    s_cap = (s_edges && s_px && s_py && s_front) ? n : 0;
    return s_cap != 0;
}

static int edge_cmp(const void *a, const void *b)
{
    return ((const edge_t *)a)->y0 - ((const edge_t *)b)->y0;
}

/* Project polygon j into s_px/s_py/s_front. False if nothing of it can show. */
static bool project_poly(const proj_t *p, const globe_layer_t *L, const trig_t *T, uint32_t j)
{
    uint32_t a = L->rings[L->polys[j]], b = L->rings[L->polys[j + 1]];
    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
    bool any = false;
    for (uint32_t i = a; i < b; i++) {
        float x, y;
        bool f = proj_tab(p, T[i].sp, T[i].cp, T[i].sl, T[i].cl, &x, &y) >= 0;
        any |= f;
        s_px[i - a] = x; s_py[i - a] = y; s_front[i - a] = f;
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
        if (y < miny) miny = y;
        if (y > maxy) maxy = y;
    }
    return any && maxx >= -8 && minx < GLOBE_W + 8 && maxy >= -8 && miny < GLOBE_H + 8;
}

/* Fill the projected polygon j (s_px/s_py must hold it). Clobbers s_px/s_py. */
static void fill_projected(uint16_t *fb, const globe_layer_t *L, uint32_t j, uint16_t color, int alpha)
{
    uint32_t r0 = L->polys[j], r1 = L->polys[j + 1], a = L->rings[r0];
    int ne = 0;
    for (uint32_t r = r0; r < r1; r++) {
        uint32_t s = L->rings[r] - a, e = L->rings[r + 1] - a;
        for (uint32_t i = s; i < e; i++) {
            uint32_t k = (i + 1 < e) ? i + 1 : s;
            float x0 = s_px[i], y0 = s_py[i], x1 = s_px[k], y1 = s_py[k];
            if (y0 == y1) continue;
            if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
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
        for (int i = 1; i < nx; i++) {
            float v = s_py[i]; int k = i - 1;
            while (k >= 0 && s_py[k] > v) { s_py[k + 1] = s_py[k]; k--; }
            s_py[k + 1] = v;
        }
        uint16_t *row = fb + y * GLOBE_W;
        for (int i = 0; i + 1 < nx; i += 2) {
            int x0 = (int)ceilf(s_py[i] - 0.5f), x1 = (int)ceilf(s_py[i + 1] - 0.5f) - 1;
            if (x0 < 0) x0 = 0;
            if (x1 > GLOBE_W - 1) x1 = GLOBE_W - 1;
            if (alpha >= 256) for (int x = x0; x <= x1; x++) row[x] = color;
            else for (int x = x0; x <= x1; x++) row[x] = mix(row[x], color, alpha);
        }
    }
}

/* ---- anti-aliased lines (Wu), with opacity and width ---- */

static inline void blend_px(uint16_t *fb, int x, int y, uint16_t c, int a)
{
    if ((unsigned)x < GLOBE_W && (unsigned)y < GLOBE_H && a > 0) fb[y * GLOBE_W + x] = mix(fb[y * GLOBE_W + x], c, a);
}

static bool clip(float *x0, float *y0, float *x1, float *y1)
{
    float t0 = 0, t1 = 1, dx = *x1 - *x0, dy = *y1 - *y0;
    float P[4] = {-dx, dx, -dy, dy}, Qv[4] = {*x0 + 2, GLOBE_W + 1 - *x0, *y0 + 2, GLOBE_H + 1 - *y0};
    for (int i = 0; i < 4; i++) {
        if (P[i] == 0) { if (Qv[i] < 0) return false; continue; }
        float r = Qv[i] / P[i];
        if (P[i] < 0) { if (r > t1) return false; if (r > t0) t0 = r; }
        else { if (r < t0) return false; if (r < t1) t1 = r; }
    }
    float ox = *x0, oy = *y0;
    *x0 = ox + t0 * dx; *y0 = oy + t0 * dy;
    *x1 = ox + t1 * dx; *y1 = oy + t1 * dy;
    return true;
}

/* A line of width w (>= 1) and opacity a (0..256): Wu's coverage across the line. */
static void aa_line(uint16_t *fb, float x0, float y0, float x1, float y1, uint16_t c, int a, float w)
{
    if (a <= 0 || !clip(&x0, &y0, &x1, &y1)) return;
    bool steep = fabsf(y1 - y0) > fabsf(x1 - x0);
    if (steep) { float t = x0; x0 = y0; y0 = t; t = x1; x1 = y1; y1 = t; }
    if (x0 > x1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    float dx = x1 - x0, g = dx == 0 ? 0 : (y1 - y0) / dx;
    float half = w * 0.5f * sqrtf(1 + g * g);       /* vertical half-thickness */
    int xs = (int)floorf(x0 + 0.5f), xe = (int)floorf(x1 + 0.5f);
    float y = y0 + g * (xs + 0.5f - x0);
    for (int x = xs; x <= xe; x++, y += g) {
        float top = y - half, bot = y + half;
        int yt = (int)floorf(top), yb = (int)floorf(bot);
        for (int yy = yt; yy <= yb; yy++) {
            float cov = fminf(bot, yy + 1.0f) - fmaxf(top, (float)yy);
            if (cov <= 0) continue;
            int aa = (int)(a * fminf(cov, 1.0f));
            if (steep) blend_px(fb, yy, x, c, aa); else blend_px(fb, x, yy, c, aa);
        }
    }
}

/* ---- rings, discs ---- */

static void aa_circle(uint16_t *fb, float cx, float cy, float r, float w, uint16_t c, int a)
{
    float ro = r + w * 0.5f + 1, ri = r - w * 0.5f - 1;
    int y0 = (int)fmaxf(0, floorf(cy - ro)), y1 = (int)fminf(GLOBE_H - 1, ceilf(cy + ro));
    for (int yy = y0; yy <= y1; yy++) {
        float dy = yy + 0.5f - cy, dy2 = dy * dy;
        if (dy2 > ro * ro) continue;
        float xo = sqrtf(ro * ro - dy2), xi = (ri > 0 && dy2 < ri * ri) ? sqrtf(ri * ri - dy2) : -1;
        /* two spans: left and right of the hole (or one, across the top and bottom) */
        for (int side = 0; side < 2; side++) {
            float a0 = side ? cx + (xi > 0 ? xi : -xo) : cx - xo, a1 = side ? cx + xo : cx - (xi > 0 ? xi : -xo);
            if (!side && xi <= 0) a1 = cx + xo;
            if (side && xi <= 0) break;
            int xs = (int)fmaxf(0, floorf(a0)), xe = (int)fminf(GLOBE_W - 1, ceilf(a1));
            for (int xx = xs; xx <= xe; xx++) {
                float dx = xx + 0.5f - cx, d = sqrtf(dx * dx + dy2);
                float cov = clampf(w * 0.5f + 0.5f - fabsf(d - r), 0, 1);
                if (cov > 0) fb[yy * GLOBE_W + xx] = mix(fb[yy * GLOBE_W + xx], c, (int)(a * cov));
            }
        }
    }
}

static void aa_disc(uint16_t *fb, float cx, float cy, float r, uint16_t c, int a)
{
    int r1 = (int)ceilf(r + 1);
    for (int y = -r1; y <= r1; y++) {
        int yy = (int)cy + y;
        if ((unsigned)yy >= GLOBE_H) continue;
        for (int x = -r1; x <= r1; x++) {
            int xx = (int)cx + x;
            if ((unsigned)xx >= GLOBE_W) continue;
            float dx = xx + 0.5f - cx, dy = yy + 0.5f - cy;
            float cov = clampf(r + 0.5f - sqrtf(dx * dx + dy * dy), 0, 1);
            if (cov > 0) fb[yy * GLOBE_W + xx] = mix(fb[yy * GLOBE_W + xx], c, (int)(a * cov));
        }
    }
}

/* soft glow: opacity falls off to the edge, like circle-blur 1 */
static void glow(uint16_t *fb, float cx, float cy, float r, uint16_t c, int a)
{
    int r1 = (int)ceilf(r);
    for (int y = -r1; y <= r1; y++)
        for (int x = -r1; x <= r1; x++) {
            float d = sqrtf((float)(x * x + y * y)) / r;
            if (d < 1) blend_px(fb, (int)cx + x, (int)cy + y, c, (int)(a * (1 - d)));
        }
}

/* ---- text: anti-aliased digits ---- */

static inline int glyph(char ch)
{
    return ch == '+' ? 10 : ch == 'k' ? 11 : (ch >= '0' && ch <= '9') ? ch - '0' : -1;
}

static int text_width(const globe_font_t *f, const char *s)
{
    int w = 0;
    for (; *s; s++) {
        int g = glyph(*s);
        if (g >= 0) w += f->w[g] + 1;
    }
    return w > 0 ? w - 1 : 0;
}

static void text(uint16_t *fb, const globe_font_t *f, int cx, int cy, const char *s, uint16_t c)
{
    int x = cx - text_width(f, s) / 2, y = cy - f->h / 2;
    for (; *s; s++) {
        int g = glyph(*s);
        if (g < 0) continue;
        const uint8_t *b = f->bits + f->off[g];
        for (int r = 0; r < f->h; r++)
            for (int k = 0; k < f->w[g]; k++) {
                int v = b[r * f->w[g] + k];
                if (v) blend_px(fb, x + k, y + r, c, v + (v >> 7));
            }
        x += f->w[g] + 1;
    }
}

/* ---- layers ---- */

typedef struct {
    const proj_t *p;
    float zoom;
} ctx_t;

/* The sea's engraving: staggered rows of shallow scallops (mn-pat-water). */
static uint8_t s_wave_dk[32][24], s_wave_lt[32][24];
static bool s_waves_ready;

static void make_waves(void)
{
    /* quadratic scallop from (x, y) to (x + 16, y), control (x + 8, y - 5), stroked */
    for (int row = 0; row < 2; row++) {
        int y = 10 + row * 16, off = row ? 12 : 0;
        for (int rep = -1; rep <= 1; rep++) {
            float x = (float)(off + rep * 24);
            for (int i = 0; i <= 64; i++) {
                float t = i / 64.0f, u = 1 - t;
                float px = u * u * x + 2 * u * t * (x + 8) + t * t * (x + 16);
                float py = u * u * y + 2 * u * t * (y - 5) + t * t * y;
                float lx = u * u * (x + 2) + 2 * u * t * (x + 8) + t * t * (x + 14);
                float ly = u * u * (y + 1.5f) + 2 * u * t * (y - 2.5f) + t * t * (y + 1.5f);
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int ix = (int)floorf(px) + dx, iy = (int)floorf(py) + dy;
                        float d = hypotf(ix + 0.5f - px, iy + 0.5f - py);
                        int v = (int)(clampf(0.55f + 0.5f - d, 0, 1) * 72);    /* 0.4 opacity on the phone; lighter on the small screen */
                        int wx = ((ix % 24) + 24) % 24, wy = ((iy % 32) + 32) % 32;
                        if (v > s_wave_dk[wy][wx]) s_wave_dk[wy][wx] = (uint8_t)v;
                        ix = (int)floorf(lx) + dx; iy = (int)floorf(ly) + dy;
                        d = hypotf(ix + 0.5f - lx, iy + 0.5f - ly);
                        v = (int)(clampf(0.4f + 0.5f - d, 0, 1) * 64);         /* 0.25 opacity, 0.8 px */
                        wx = ((ix % 24) + 24) % 24; wy = ((iy % 32) + 32) % 32;
                        if (v > s_wave_lt[wy][wx]) s_wave_lt[wy][wx] = (uint8_t)v;
                    }
            }
        }
    }
    s_waves_ready = true;
}

/* the colour at screen (x, y): the 24 x 32 pattern drawn at 3/4 scale, so it repeats every 32 x 42.67 px */
static inline uint16_t sea_at(int x, int y)
{
    int wy = (y * 3 / 4) % 32, wx = (x * 3 / 4) % 24;
    return mix(mix(C_SEA, C_WAVE_DK, s_wave_dk[wy][wx]), C_WAVE_LT, s_wave_lt[wy][wx]);
}

static void sea(uint16_t *fb, const proj_t *p, float zoom, int ya, int yb)
{
    float R = p->R;
    /* the scallops are drawn at the tile's scale on the phone; on the small round screen they read best at about 0.75 */
    for (int y = ya; y < yb; y++) {
        float Y = CY - y - 0.5f;
        if (fabsf(Y) > R + 1) continue;
        float xr = R >= 400 ? 1e9f : sqrtf(fmaxf(0, (R + 1) * (R + 1) - Y * Y));
        int x0 = (int)fmaxf(0, floorf(CX - xr)), x1 = (int)fminf(GLOBE_W - 1, ceilf(CX + xr));
        uint16_t *row = fb + y * GLOBE_W;
        /* one row of the pattern, 32 px wide (24 cells at 3/4 scale) */
        uint16_t prow[32];
        for (int k = 0; k < 32; k++) prow[k] = sea_at(k, y);
        for (int x = x0; x <= x1; x++) {
            float cov = 1;
            if (R < 400) {
                float dx = x + 0.5f - CX;
                cov = clampf(R + 0.5f - sqrtf(dx * dx + Y * Y), 0, 1);
                if (cov <= 0) continue;
            }
            uint16_t c = prow[x & 31];
            row[x] = cov >= 1 ? c : mix(row[x], c, (int)(cov * 256));
        }
    }
    (void)zoom;
}

/* Land: polygons of a layer, filled; countries carry their tint wash. */
static void land(uint16_t *fb, const ctx_t *cx, const globe_layer_t *L, uint16_t base, float tint_op, float band_op)
{
    const trig_t *T = table_for(L);
    if (!T || !scratch(s_max_poly_pts)) return;
    for (uint32_t j = 0; j < L->npolys; j++) {
        if (!poly_visible(cx->p, L, j) || !project_poly(cx->p, L, T, j)) continue;
        uint32_t a = L->rings[L->polys[j]];
        /* the soft coastal band under the land: wide, faint, blurred (mn-coast-band) */
        if (band_op > 0) {
            for (uint32_t r = L->polys[j]; r < L->polys[j + 1]; r++) {
                uint32_t s = L->rings[r] - a, e = L->rings[r + 1] - a;
                for (uint32_t i = s; i < e; i++) {
                    uint32_t k = i + 1 < e ? i + 1 : s;
                    uint32_t gi = i + a;
                    if (!s_front[i] || !s_front[k]) continue;
                    if (L->border && (L->border[gi >> 3] >> (gi & 7) & 1)) continue;
                    aa_line(fb, s_px[i], s_py[i], s_px[k], s_py[k], C_COASTBAND, (int)(band_op * 0.45f * 256), 4.5f);
                }
            }
        }
        uint16_t col = base;
        if (L->tint && tint_op > 0) {
            uint8_t t = L->tint[j] < 5 ? L->tint[j] : 4;
            col = mix(base, HEX(TINTS[t]), (int)(tint_op * 256));
        }
        fill_projected(fb, L, j, col, 256);
    }
}

/* Ink along a layer's edges: coast, and for countries the borders with their sketched twin. */
static void ink(uint16_t *fb, const ctx_t *cx, const globe_layer_t *L, uint16_t coast, float coast_op, float coast_w, float border_op, float sketch_op)
{
    const trig_t *T = table_for(L);
    if (!T || !scratch(s_max_poly_pts)) return;
    for (uint32_t j = 0; j < L->npolys; j++) {
        if (!poly_visible(cx->p, L, j) || !project_poly(cx->p, L, T, j)) continue;
        uint32_t a = L->rings[L->polys[j]];
        for (uint32_t r = L->polys[j]; r < L->polys[j + 1]; r++) {
            uint32_t s = L->rings[r] - a, e = L->rings[r + 1] - a;
            for (uint32_t i = s; i < e; i++) {
                uint32_t k = i + 1 < e ? i + 1 : s, gi = i + a, gk = k + a;
                if (!s_front[i] || !s_front[k]) continue;
                /* skip Natural Earth's cut edges along the antimeridian and the south pole */
                int16_t ln0 = L->pts[2 * gi + 1], ln1 = L->pts[2 * gk + 1], la0 = L->pts[2 * gi], la1 = L->pts[2 * gk];
                if ((abs(ln0) >= 32390 && abs(ln1) >= 32390) || (la0 <= -16180 && la1 <= -16180)) continue;
                bool border = L->border && (L->border[gi >> 3] >> (gi & 7) & 1);
                if (border) {
                    /* each shared edge is drawn twice (once per country); draw it from one side only */
                    if (gi > gk) continue;
                    if (border_op > 0) aa_line(fb, s_px[i], s_py[i], s_px[k], s_py[k], C_BORDER, (int)(border_op * 256), 1.0f);
                    if (sketch_op > 0) aa_line(fb, s_px[i] + 1.3f, s_py[i] + 1.3f, s_px[k] + 1.3f, s_py[k] + 1.3f, C_SKETCH, (int)(sketch_op * 256), 0.8f);
                } else if (coast_op > 0) {
                    aa_line(fb, s_px[i], s_py[i], s_px[k], s_py[k], coast, (int)(coast_op * 256), coast_w);
                }
            }
        }
    }
}

/* ---- relief, night, limb, grain: one pass over the disk ---- */

static const uint8_t *s_relief;
void globe_set_relief(const uint8_t *relief) { s_relief = relief; }

static const uint8_t *s_clouds;
static int s_cw, s_ch;
void globe_set_clouds(const uint8_t *mask, int w, int h) { s_clouds = mask; s_cw = w; s_ch = h; }

/* bilinear cloud cover at a mask position (u across, v down, in cells), 0..255 */
static inline float cloud_at(float u, float v)
{
    int x0 = (int)floorf(u), y0 = (int)floorf(v);
    float tx = u - x0, ty = v - y0;
    int x1 = x0 + 1, y1 = y0 + 1;
    x0 = ((x0 % s_cw) + s_cw) % s_cw; x1 = ((x1 % s_cw) + s_cw) % s_cw;
    if (y0 < 0) y0 = 0;
    if (y1 < 0) y1 = 0;
    if (y0 >= s_ch) y0 = s_ch - 1;
    if (y1 >= s_ch) y1 = s_ch - 1;
    const uint8_t *r0 = s_clouds + y0 * s_cw, *r1 = s_clouds + y1 * s_cw;
    return (r0[x0] * (1 - tx) + r0[x1] * tx) * (1 - ty) + (r1[x0] * (1 - tx) + r1[x1] * tx) * ty;
}

static inline int relief_at(int x, int y)
{
    x &= 2047;
    if (y < 0) y = 0;
    if (y > 1023) y = 1023;
    uint8_t b = s_relief[y * 1024 + (x >> 1)];
    int v = (x & 1) ? b >> 4 : b & 15;
    return v < 8 ? v : 8 - v;   /* -7 .. 7 */
}

static uint8_t s_grain[64][64];
static bool s_grain_ready;

static void make_grain(void)
{
    uint32_t seed = 0x9e3779b9u;
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            seed = seed * 1664525u + 1013904223u;
            s_grain[y][x] = (uint8_t)(seed >> 24);
        }
    s_grain_ready = true;
}

/* Sun direction in the view's frame: x east, y north, z towards the viewer. */
static void to_view(const proj_t *p, float lat, float lng, float *vx, float *vy, float *vz)
{
    float cs = cosf(lat * DEG), wx = cs * cosf(lng * DEG), wy = cs * sinf(lng * DEG), wz = sinf(lat * DEG);
    *vx = -p->sl0 * wx + p->cl0 * wy;
    *vy = -p->sp0 * p->cl0 * wx - p->sp0 * p->sl0 * wy + p->cp0 * wz;
    *vz = p->cp0 * p->cl0 * wx + p->cp0 * p->sl0 * wy + p->sp0 * wz;
}

/* fifteen bands from 6 degrees of sun down to -22, each 0.034 of #2c2a40 (paintNight) */
static float s_band_sin[15];
static int s_band_alpha[16];

static void make_bands(void)
{
    for (int i = 0; i < 15; i++) s_band_sin[i] = sinf((6 - 2 * i) * DEG);
    for (int n = 0; n <= 15; n++) s_band_alpha[n] = (int)((1 - powf(1 - 0.034f, (float)n)) * 256);
}

static void surface(uint16_t *fb, const proj_t *p, const globe_scene_t *s, float zoom, int ya, int yb)
{
    float R = p->R, inv = 1.0f / R;
    float night_fade = s->night ? zi(zoom, 5, 1, 7.5f, 0) : 0;
    float rel = (s_relief && !s->draft) ? zi(zoom, 2, 1.0f, 8, 0.55f) * zi(zoom, 7, 1, 9.5f, 0) : 0;
    bool limb = R < 600;
    /* clouds: 0.8 to zoom 4.6, gone by 6 (cloudOpacity); the shadow is the deck shifted a few pixels from the light */
    float cloud_op = s_clouds ? (zoom <= 4.6f ? 0.8f : zi(zoom, 4.6f, 0.8f, 6, 0)) : 0;
    float sh_du = 0, sh_dv = 0;
    if (cloud_op > 0) {
        float cells_per_rad_u = s_cw / (2 * (float)M_PI), cells_per_rad_v = s_ch / (float)M_PI;
        sh_du = -4.0f / R * cells_per_rad_u;   /* the shadow falls down-right: sample up-left */
        sh_dv = -4.0f / R * cells_per_rad_v;
    }
    float sx = 0, sy = 0, sz = 0;
    if (night_fade > 0) to_view(p, s->sun_lat, s->sun_lng, &sx, &sy, &sz);
    /* basis of the view frame in world coordinates (for lat/lng per pixel) */
    float ex = -p->sl0, ey = p->cl0;
    float nx = -p->sp0 * p->cl0, ny = -p->sp0 * p->sl0, nz = p->cp0;
    float ux = p->cp0 * p->cl0, uy = p->cp0 * p->sl0, uz = p->sp0;
    /* .orb: radial-gradient(circle at 40% 36%, transparent 60%, rgba(96,74,40,.07) 82%, rgba(88,66,34,.16) 98%), farthest corner */
    float ocx = -0.2f, ocy = 0.28f, orad = 1.754f;
    int hl_a = (int)(rel * 0.55f * 256 / 7), sh_a = (int)(rel * 0.6f * 256 / 7);
    for (int y = ya; y < yb; y++) {
        float Yn = (CY - y - 0.5f) * inv;
        if (Yn * Yn >= 1) continue;
        float xr = sqrtf(1 - Yn * Yn) * R;
        int x0 = (int)fmaxf(0, ceilf(CX - xr - 0.5f)), x1 = (int)fminf(GLOBE_W - 1, floorf(CX + xr - 0.5f));
        uint16_t *row = fb + y * GLOBE_W;
        for (int x = x0; x <= x1; x++) {
            float X = (x + 0.5f - CX) * inv;
            float z2 = 1 - X * X - Yn * Yn;
            if (z2 <= 0) continue;
            float Z = sqrtf(z2);
            uint16_t c = row[x];
            float lat = 0, lng = 0;
            if (rel > 0 || cloud_op > 0) {
                float wx = X * ex + Yn * nx + Z * ux, wy = X * ey + Yn * ny + Z * uy, wz = Yn * nz + Z * uz;
                lat = fast_atan2f(wz, sqrtf(wx * wx + wy * wy));
                lng = fast_atan2f(wy, wx);
            }
            if (rel > 0) {
                float fx = (lng * (1 / (2 * (float)M_PI)) + 0.5f) * 2048 - 0.5f, fy = (0.5f - lat * (1 / (float)M_PI)) * 1024 - 0.5f;
                int ix = (int)floorf(fx), iy = (int)floorf(fy);
                float tx = fx - ix, ty = fy - iy;
                float v = (relief_at(ix, iy) * (1 - tx) + relief_at(ix + 1, iy) * tx) * (1 - ty)
                        + (relief_at(ix, iy + 1) * (1 - tx) + relief_at(ix + 1, iy + 1) * tx) * ty;
                if (v > 0.05f) c = mix(c, C_HILITE, (int)(v * hl_a));
                else if (v < -0.05f) c = mix(c, C_SHADOW, (int)(-v * sh_a));
            }
            if (cloud_op > 0) {
                float u = (lng * (1 / (2 * (float)M_PI)) + 0.5f) * s_cw - 0.5f, v = (0.5f - lat * (1 / (float)M_PI)) * s_ch - 0.5f;
                float cov = cloud_at(u, v);
                if (!s->draft) {
                    float sh = cloud_at(u + sh_du, v + sh_dv);
                    if (sh > cov) c = mix(c, C_CLOUDSHADOW, (int)((sh - cov) * cloud_op * 0.55f));
                }
                if (cov > 2) c = mix(c, C_CLOUD, (int)(cov * cloud_op));
            }
            if (night_fade > 0) {
                float alt = X * sx + Yn * sy + Z * sz;
                int n = 0;
                while (n < 15 && alt < s_band_sin[n]) n++;
                if (n) c = mix(c, C_NIGHT, (int)(s_band_alpha[n] * night_fade));
            }
            if (limb) {
                float dx = X - ocx, dy = Yn - ocy, t = sqrtf(dx * dx + dy * dy) / orad;
                if (t > 0.6f) {
                    float a = t < 0.82f ? (t - 0.6f) / 0.22f * 0.07f : 0.07f + (fminf(t, 0.98f) - 0.82f) / 0.16f * 0.09f;
                    c = mix(c, C_LIMB, (int)(a * 256));
                }
            }
            row[x] = c;
        }
    }
}

/* paper tooth over everything (the .grain overlay), skipped while moving */
static void grain(uint16_t *fb, int ya, int yb)
{
    for (int y = ya; y < yb; y++) {
        uint16_t *row = fb + y * GLOBE_W;
        const uint8_t *g = s_grain[y & 63];
        for (int x = 0; x < GLOBE_W; x++) {
            int v = g[x & 63];
            if (v < 40) row[x] = mix(row[x], 0x0000, 10);
            else if (v > 225) row[x] = mix(row[x], 0xFFFF, 14);
        }
    }
}

/* ---- graticule ---- */

static void polyline_geo(uint16_t *fb, const proj_t *p, double la0, double ln0, double la1, double ln1, int steps, uint16_t c, int a, float w)
{
    float px = 0, py = 0;
    bool pf = false;
    for (int i = 0; i <= steps; i++) {
        double t = (double)i / steps;
        float x, y;
        bool f = proj_pt(p, la0 + (la1 - la0) * t, ln0 + (ln1 - ln0) * t, &x, &y) >= 0;
        if (i && f && pf) aa_line(fb, px, py, x, y, c, a, w);
        px = x; py = y; pf = f;
    }
}

static void graticule(uint16_t *fb, const proj_t *p, float z)
{
    if (z >= 10) return;
    float major_a = zi(z, 6, 0.3f, 10, 0), minor_a = z < 4.5f ? zi(z, 3, 0, 4.5f, 0.22f) : zi(z, 8, 0.2f, 10, 0);
    float named_a = zi(z, 6, 0.43f, 10, 0);
    float wmaj = zi(z, 1, 0.7f, 6, 0.9f), wnamed = zi(z, 1, 1.0f, 6, 1.4f);
    double span = p->cap_deg >= 60 ? 180 : p->cap_deg * 1.5;
    double lo = p->lat0 - span, hi = p->lat0 + span;
    if (lo < -85) lo = -85;
    if (hi > 85) hi = 85;
    int steps = 90;
    for (int ln = -180; ln < 180; ln += 10) {
        bool minor = ln % 30 != 0;
        float a = minor ? minor_a : major_a;
        if (a <= 0.01f) continue;
        if (span < 180) {
            double d = fmod(ln - p->lng0 + 540.0, 360.0) - 180.0;
            if (fabs(d) > span / fmax(0.1, cos(fmin(85, fabs(p->lat0) + span) * M_PI / 180))) continue;
        }
        polyline_geo(fb, p, lo, ln, hi, ln, steps, C_GRID, (int)(a * 256), minor ? 0.6f : wmaj);
    }
    double half_all = 180;
    for (int la = -80; la <= 80; la += 10) {
        if (la == 0 || la < lo || la > hi) continue;
        bool minor = la % 30 != 0;
        float a = minor ? minor_a : major_a;
        if (a <= 0.01f) continue;
        double half = span >= 180 ? half_all : fmin(180, span / fmax(0.1, cos(fmin(85, fabs((double)la)) * M_PI / 180)));
        polyline_geo(fb, p, la, p->lng0 - half, la, p->lng0 + half, 180, C_GRID, (int)(a * 256), minor ? 0.6f : wmaj);
    }
    static const double NAMED[5] = {0, 23.4368, -23.4368, 66.5622, -66.5622};
    for (int i = 0; i < 5; i++) {
        double la = NAMED[i];
        if (la < lo || la > hi) continue;
        double half = span >= 180 ? half_all : fmin(180, span / fmax(0.1, cos(fmin(85, fabs(la)) * M_PI / 180)));
        polyline_geo(fb, p, la, p->lng0 - half, la, p->lng0 + half, 180, C_GRIDNAMED, (int)(named_a * 256), wnamed);
    }
}

/* ---- night: the city lamps ---- */

static void lamps(uint16_t *fb, const proj_t *p, const globe_scene_t *s, float zoom)
{
    float fade = zi(zoom, 5, 1, 7.5f, 0);
    if (!s->night || fade <= 0) return;
    float sx, sy, sz;
    to_view(p, s->sun_lat, s->sun_lng, &sx, &sy, &sz);
    float inv = 1.0f / p->R;
    for (uint32_t i = 0; i < globe_cities.n; i++) {
        const int16_t *c = &globe_cities.pts[3 * i];
        float x, y;
        if (proj_pt(p, c[0] / Q, c[1] / Q, &x, &y) < 0.05f) continue;
        if (x < 2 || y < 2 || x >= GLOBE_W - 2 || y >= GLOBE_H - 2) continue;
        float X = (x - CX) * inv, Yn = (CY - y) * inv, z2 = 1 - X * X - Yn * Yn;
        float alt = X * sx + Yn * sy + (z2 > 0 ? sqrtf(z2) : 0) * sz;
        float dark = clampf((-alt - 0.02f) / 0.2f, 0, 1);   /* lamps come on through dusk */
        if (dark <= 0) continue;
        float r = c[2] == 3 ? 1.6f : c[2] == 2 ? 1.2f : 0.8f;
        glow(fb, x, y, r * 3, C_LAMP, (int)(70 * dark * fade));
        aa_disc(fb, x, y, r * 0.7f, C_LAMP, (int)(230 * dark * fade));
    }
}

/* ---- the spyglass: a brass ring on the screen's edge, turning with the zoom ---- */

#define LENS_R   157.0f          /* the glass: the map shows inside this */
#define RING_OUT 180.0f
#define RING_TURN_PER_ZOOM 36.0f /* degrees the ring turns per zoom level (about 13 a knob click) */

#define C_BRASS     HEX(0xb08d57)
#define C_BRASS_LT  HEX(0xe6cf98)
#define C_BRASS_DK  HEX(0x6e5128)
#define C_ENGRAVE   HEX(0x4a3620)

static uint16_t *s_brass;       /* the shaded ring, computed once (PSRAM) */

static void make_brass(void)
{
    s_brass = GLOBE_ALLOC(GLOBE_W * GLOBE_H * sizeof(uint16_t));
    if (!s_brass) return;
    for (int y = 0; y < GLOBE_H; y++)
        for (int x = 0; x < GLOBE_W; x++) {
            float dx = x + 0.5f - CX, dy = y + 0.5f - CY, d = sqrtf(dx * dx + dy * dy);
            if (d < LENS_R - 1) { s_brass[y * GLOBE_W + x] = 0; continue; }
            /* a rolled bevel across the band, lit from the upper left */
            float t = clampf((d - LENS_R) / (RING_OUT - LENS_R), 0, 1);
            float bevel = sinf(t * (float)M_PI);                        /* 0 at the edges, 1 mid-band */
            float light = (-dx * 0.62f - dy * 0.78f) / fmaxf(d, 1);      /* -1 .. 1 */
            float v = 0.35f + 0.45f * bevel + 0.25f * light * (0.4f + bevel);
            uint16_t c = v >= 0.5f ? mix(C_BRASS, C_BRASS_LT, (int)((v - 0.5f) * 2 * 256)) : mix(C_BRASS_DK, C_BRASS, (int)(v * 2 * 256));
            if (c == 0) c = 1;
            s_brass[y * GLOBE_W + x] = c;
        }
}

static void brass_rows(uint16_t *fb, int ya, int yb)
{
    if (s_brass) {
        for (int y = ya; y < yb; y++) {
            float dy = y + 0.5f - CY;
            if (fabsf(dy) < LENS_R - 2) {
                /* only the two arcs of this row outside the glass */
                int xi = (int)floorf(sqrtf((LENS_R - 2) * (LENS_R - 2) - dy * dy));
                uint16_t *row = fb + y * GLOBE_W;
                const uint16_t *br = s_brass + y * GLOBE_W;
                for (int x = 0; x < CX - xi; x++) if (br[x]) row[x] = br[x];
                for (int x = CX + xi; x < GLOBE_W; x++) if (br[x]) row[x] = br[x];
            } else {
                for (int x = 0; x < GLOBE_W; x++) if (s_brass[y * GLOBE_W + x]) fb[y * GLOBE_W + x] = s_brass[y * GLOBE_W + x];
            }
        }
    }
}

static void spyglass(uint16_t *fb, float zoom)
{
    /* the rim of the glass: a dark seat and a bright lip */
    aa_circle(fb, CX, CY, LENS_R - 0.5f, 2.0f, C_ENGRAVE, 230);
    aa_circle(fb, CX, CY, LENS_R + 2.0f, 1.0f, C_BRASS_LT, 160);
    aa_circle(fb, CX, CY, 174.5f, 0.9f, C_ENGRAVE, 150);
    aa_circle(fb, CX, CY, 175.4f, 0.8f, C_BRASS_LT, 110);
    /* the engraved scale, turning with the zoom: a tick every 2 degrees, long every 10, longest every 30 */
    float rot = zoom * RING_TURN_PER_ZOOM;
    for (int d = 0; d < 360; d += 2) {
        float a = (d + rot) * DEG, sn = sinf(a), cs = cosf(a);
        float r0 = LENS_R + 4, r1 = LENS_R + (d % 30 == 0 ? 15 : d % 10 == 0 ? 11 : 7);
        float w = d % 10 == 0 ? 1.2f : 0.8f;
        aa_line(fb, CX + sn * r0, CY - cs * r0, CX + sn * r1, CY - cs * r1, C_ENGRAVE, d % 10 == 0 ? 220 : 160, w);
        /* the cut's lit edge, half a pixel over */
        aa_line(fb, CX + sn * r0 + 0.7f, CY - cs * r0 + 0.5f, CX + sn * r1 + 0.7f, CY - cs * r1 + 0.5f, C_BRASS_LT, 90, 0.6f);
    }
}

/* ---- pins: clustered into coins, like the app's (clusterRadius 46) ---- */

#define CELL 40
#define GRID ((GLOBE_W + CELL - 1) / CELL)

typedef struct { float sx, sy; double slat, slng; uint16_t n, fav; int32_t first; } cell_t;

static void pins(uint16_t *fb, const proj_t *p, const globe_scene_t *s, globe_hits_t *hits, float zoom)
{
    static cell_t cells[GRID * GRID];
    memset(cells, 0, sizeof cells);
    float sel_x = -1, sel_y = -1;
    for (int i = 0; i < s->npins; i++) {
        float x, y;
        if (proj_pt(p, s->pins[i].lat, s->pins[i].lng, &x, &y) < 0) continue;
        float ex = x - CX, ey = y - CY;
        if (ex * ex + ey * ey > 152.0f * 152.0f) continue;   /* under the brass */
        if (i == s->selected) { sel_x = x; sel_y = y; }
        cell_t *c = &cells[(int)(y / CELL) * GRID + (int)(x / CELL)];
        if (!c->n) c->first = i;
        c->n++;
        c->fav += s->pins[i].fav;
        c->sx += x; c->sy += y;
        c->slat += s->pins[i].lat; c->slng += s->pins[i].lng;
    }
    /* merge coins that would overlap, biggest first, like the app's radius clustering */
    for (int pass = 0; pass < 3; pass++) {
        bool merged = false;
        for (int a = 0; a < GRID * GRID; a++) {
            cell_t *A = &cells[a];
            if (!A->n) continue;
            for (int b = a + 1; b < GRID * GRID; b++) {
                cell_t *B = &cells[b];
                if (!B->n) continue;
                float dx = A->sx / A->n - B->sx / B->n, dy = A->sy / A->n - B->sy / B->n;
                float ra = A->n > 1 ? 16 : 6, rb = B->n > 1 ? 16 : 6;
                if (dx * dx + dy * dy >= (ra + rb) * (ra + rb)) continue;
                if (B->n > A->n) { cell_t t = *A; *A = *B; *B = t; }
                A->n += B->n; A->fav += B->fav; A->sx += B->sx; A->sy += B->sy; A->slat += B->slat; A->slng += B->slng;
                B->n = 0;
                merged = true;
            }
        }
        if (!merged) break;
    }
    if (hits) hits->n = 0;
    float dot_r = zoom < 8 ? zi(zoom, 2, 2.2f, 8, 3.4f) : zi(zoom, 8, 3.4f, 14, 5.5f);
    float glow_r = zoom < 8 ? zi(zoom, 2, 4, 8, 8) : zi(zoom, 8, 8, 14, 17);
    for (int k = 0; k < GRID * GRID; k++) {
        cell_t *c = &cells[k];
        if (!c->n) continue;
        float x = c->sx / c->n, y = c->sy / c->n, r;
        if (c->n == 1) {
            r = dot_r + 0.4f;
            glow(fb, x, y, glow_r, C_SELECT, 60);
            aa_disc(fb, x, y, dot_r + 0.8f, C_PINRIM, 256);
            aa_disc(fb, x, y, dot_r, s->pins[c->first].fav ? C_FAV : C_WTG, 256);
        } else {
            /* cSize: 2 -> 9, 25 -> 12, 150 -> 15, 600 -> 18 (phone px; the knob's pixels are about the same size) */
            float n = c->n;
            r = n < 25 ? 9 + (n - 2) / 23 * 3 : n < 150 ? 12 + (n - 25) / 125 * 3 : n < 600 ? 15 + (n - 150) / 450 * 3 : 18;
            float ratio = (float)c->fav / c->n;
            uint16_t col = ratio < 0.5f ? mix(C_WTG, C_BRONZE, (int)(ratio * 2 * 256)) : mix(C_BRONZE, C_FAV, (int)((ratio - 0.5f) * 2 * 256));
            aa_circle(fb, x, y, r + 3.5f, 0.9f, col, 128);                 /* the outer ring */
            aa_disc(fb, x, y, r + 1.6f, C_PAPER, 218);                     /* the cream stroke */
            aa_disc(fb, x, y, r, col, 238);
            char buf[8];
            if (c->n > 999) { int k = c->n / 1000; int o = 0; if (k >= 10) buf[o++] = (char)('0' + k / 10 % 10); buf[o++] = (char)('0' + k % 10); buf[o++] = 'k'; buf[o] = 0; }
            else { int v = c->n, j = 0; char t[4]; while (v) { t[j++] = (char)('0' + v % 10); v /= 10; } int o = 0; while (j) buf[o++] = t[--j]; buf[o] = 0; }
            text(fb, r >= 14 ? &globe_font_large : &globe_font_small, (int)lroundf(x), (int)lroundf(y), buf, C_COINTEXT);
        }
        if (hits && hits->n < GLOBE_MAX_HITS) {
            globe_hit_t *h = &hits->hit[hits->n++];
            h->x = (int16_t)lroundf(x); h->y = (int16_t)lroundf(y); h->r = (int16_t)ceilf(r); h->count = c->n;
            h->pin = c->n == 1 ? c->first : -1;
            h->lat = (float)(c->slat / c->n); h->lng = (float)(c->slng / c->n);
        }
    }
    if (sel_x >= 0) {
        aa_circle(fb, sel_x, sel_y, dot_r + 5, 2, C_SELECT, 256);
        aa_circle(fb, sel_x, sel_y, dot_r + 9, 1, C_SELECT, 120);
    }
}

/* ---- the sight: an engraved reticle at the true centre, from region zoom ---- */

static void sight(uint16_t *fb, float zoom)
{
    float op = zi(zoom, 3, 0, 4.5f, 1);
    if (op <= 0) return;
    int a = (int)(op * 0.85f * 256);
    aa_circle(fb, CX, CY, 11, 1.2f, C_INK, a);
    aa_circle(fb, CX, CY, 2.2f, 1.0f, C_INK, a);
    for (int i = 0; i < 4; i++) {
        float s = (i == 1) - (i == 3), c = (i == 0) - (i == 2);
        aa_line(fb, CX + s * 6, CY - c * 6, CX + s * 19, CY - c * 19, C_INK, a, 1.0f);
    }
    for (int i = 0; i < 12; i++) {       /* the dashed outer circle */
        float a0 = (i * 30 + 5) * DEG, a1 = (i * 30 + 20) * DEG;
        aa_line(fb, CX + 16 * sinf(a0), CY - 16 * cosf(a0), CX + 16 * sinf(a1), CY - 16 * cosf(a1), C_INK, a / 2, 0.8f);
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

/* ---- splitting the per-pixel passes across cores ---- */

static globe_runner_t s_runner;
void globe_set_runner(globe_runner_t runner) { s_runner = runner; }

typedef struct {
    uint16_t *fb;
    const proj_t *p;
    const globe_scene_t *s;
    float z;
    int phase;
} pass_t;

static void pass_rows(void *arg, int ya, int yb)
{
    pass_t *a = arg;
    switch (a->phase) {
    case 0:
        for (int i = ya * GLOBE_W; i < yb * GLOBE_W; i++) a->fb[i] = C_PAPER;
        sea(a->fb, a->p, a->z, ya, yb);
        break;
    case 1:
        surface(a->fb, a->p, a->s, a->z, ya, yb);
        if (!a->s->draft) grain(a->fb, ya, yb);
        break;
    case 2:
        brass_rows(a->fb, ya, yb);
        break;
    }
}

static void run_rows(pass_t *a, int phase)
{
    a->phase = phase;
    if (s_runner) s_runner(pass_rows, a);
    else pass_rows(a, 0, GLOBE_H);
}

void globe_render(uint16_t *fb, const globe_view_t *v, const globe_scene_t *s, globe_hits_t *hits)
{
    proj_t p;
    proj_init(&p, v);
    ctx_t cx = {&p, v->zoom};
    float z = v->zoom;
    /* one-time tables, before any pass can run on two cores */
    if (!s_waves_ready) make_waves();
    if (!s_grain_ready) { make_grain(); make_bands(); }
    if (!s_brass) make_brass();
    pass_t pa = {fb, &p, s, z, 0};

    run_rows(&pa, 0);   /* paper and the engraved sea */

    /* land: the country washes to 6.5 (mn-tints), then plain land at 1:50m */
    if (z < 6.5f) {
        land(fb, &cx, &globe_countries, C_LAND, zi(z, 4.5f, 0.6f, 6.5f, 0), s->draft ? 0 : zi(z, 4.5f, 1, 6.5f, 0));
    } else {
        land(fb, &cx, &globe_land50, C_LAND, 0, 0);
    }
    land(fb, &cx, z >= 2.5f ? &globe_lakes50 : &globe_lakes110, C_SEA, 0, 0);

    run_rows(&pa, 1);   /* relief, clouds, night, limb, grain */
    graticule(fb, &p, z);

    /* ink: coast and borders, faint at orbit, firmer as you approach */
    float border_op = z < 5 ? zi(z, 1, 0.4f, 5, 0.6f) : zi(z, 5, 0.6f, 8, 0.85f);
    float sketch_op = s->draft ? 0 : zi(z, 1, 0.2f, 6, 0.35f);
    if (z < 6.5f) {
        float coast_op = zi(z, 4.5f, 0.55f, 6.5f, 0.4f);
        ink(fb, &cx, &globe_countries, C_COASTINK, coast_op, 0.9f, border_op * zi(z, 9, 1, 10, 0), sketch_op);
    } else {
        ink(fb, &cx, &globe_land50, C_WATEREDGE, 0.8f, 1.0f, 0, 0);
        ink(fb, &cx, &globe_countries, C_WATEREDGE, 0, 0, border_op * zi(z, 9, 1, 10.5f, 0), sketch_op * zi(z, 9, 1, 10.5f, 0));
    }
    ink(fb, &cx, z >= 2.5f ? &globe_lakes50 : &globe_lakes110, C_WATEREDGE, 0.6f, 0.8f, 0, 0);

    lamps(fb, &p, s, z);
    pins(fb, &p, s, hits, z);
    sight(fb, z);
    run_rows(&pa, 2);   /* the brass */
    spyglass(fb, z);
}

/* ---- the sun ---- */

void globe_subsolar(int64_t t, float *lat, float *lng)
{
    double days = (double)t / 86400.0;
    double n = days - 10957.5;
    double L = fmod(280.460 + 0.9856474 * n, 360.0);
    double g = fmod(357.528 + 0.9856003 * n, 360.0) * M_PI / 180;
    double lam = (L + 1.915 * sin(g) + 0.020 * sin(2 * g)) * M_PI / 180;
    double eps = (23.439 - 0.0000004 * n) * M_PI / 180;
    double dec = asin(sin(eps) * sin(lam));
    double ra = atan2(cos(eps) * sin(lam), cos(lam)) * 180 / M_PI;
    double gmst = fmod(280.46061837 + 360.98564736629 * n, 360.0);
    double lon = fmod(ra - gmst + 540.0, 360.0) - 180.0;
    *lat = (float)(dec * 180 / M_PI);
    *lng = (float)lon;
}
