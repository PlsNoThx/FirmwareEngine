/*
 * globe.c - see globe.h.
 *
 * A frame, in the phone's layer order (beta.js), each with the phone's own
 * colours and opacities:
 *   paper, the sea disk with its engraved scallops, the soft coastal band,
 *   land (country tints to zoom 6.5, plain land after), lakes, then one pass
 *   per pixel for relief, the stippled clouds and their shadow, banded night
 *   and the limb tone (and paper grain),
 *   the graticule and its named lines, coast ink and sketched borders, city
 *   lamps, coins and pins, the sight, and the engraved ring of the spyglass.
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
#define C_CLOUDSHADOW HEX(0x46341c)   /* rgb(70,52,28), the shadow canvas */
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

/* ---- strokes along polygon edges, thinned for the small screen ----
 * At 360 px a 1:110m coast has several vertices per pixel at orbit zoom. Drawn edge by edge,
 * every joint is blended twice and the line turns into a dark, lumpy cord. So the walk joins
 * runs of edges of the same kind into segments at least MIN_SEG long, and polygons smaller
 * than a few pixels get no ink at all (the fill alone reads better than a blot). */

#define MIN_SEG  1.8f   /* px */
#define MIN_POLY 3.0f   /* px across, below which a polygon gets no ink */

enum { E_SKIP, E_COAST, E_BORDER };

static inline int edge_kind(const globe_layer_t *L, uint32_t i, uint32_t k, uint32_t a)
{
    if (!s_front[i] || !s_front[k]) return E_SKIP;
    uint32_t gi = i + a, gk = k + a;
    /* Natural Earth's cut edges along the antimeridian and the south pole */
    int16_t ln0 = L->pts[2 * gi + 1], ln1 = L->pts[2 * gk + 1], la0 = L->pts[2 * gi], la1 = L->pts[2 * gk];
    if ((abs(ln0) >= 32390 && abs(ln1) >= 32390) || (la0 <= -16180 && la1 <= -16180)) return E_SKIP;
    if (L->border && (L->border[gi >> 3] >> (gi & 7) & 1)) {
        if (L->dup && (L->dup[gi >> 3] >> (gi & 7) & 1)) return E_SKIP;
        return E_BORDER;
    }
    return E_COAST;
}

typedef struct {
    uint16_t coast; int coast_a; float coast_w;
    int border_a; float border_w;
    int sketch_a;
} stroke_t;

static inline void stroke_seg(uint16_t *fb, int kind, const stroke_t *st, float x0, float y0, float x1, float y1)
{
    if (kind == E_COAST) {
        if (st->coast_a > 0) aa_line(fb, x0, y0, x1, y1, st->coast, st->coast_a, st->coast_w);
    } else if (kind == E_BORDER) {
        if (st->border_a > 0) aa_line(fb, x0, y0, x1, y1, C_BORDER, st->border_a, st->border_w);
        if (st->sketch_a > 0) aa_line(fb, x0 + 1.0f, y0 + 1.0f, x1 + 1.0f, y1 + 1.0f, C_SKETCH, st->sketch_a, 0.7f);
    }
}

/* Stroke polygon j (already projected into s_px/s_py/s_front). */
static void stroke_poly(uint16_t *fb, const globe_layer_t *L, uint32_t j, const stroke_t *st)
{
    uint32_t a = L->rings[L->polys[j]];
    uint32_t n = L->rings[L->polys[j + 1]] - a;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (uint32_t i = 0; i < n; i++) {
        if (!s_front[i]) continue;
        x0 = fminf(x0, s_px[i]); x1 = fmaxf(x1, s_px[i]); y0 = fminf(y0, s_py[i]); y1 = fmaxf(y1, s_py[i]);
    }
    if (x1 - x0 < MIN_POLY && y1 - y0 < MIN_POLY) return;
    for (uint32_t r = L->polys[j]; r < L->polys[j + 1]; r++) {
        uint32_t s = L->rings[r] - a, e = L->rings[r + 1] - a;
        if (e - s < 2) continue;
        uint32_t anchor = s;
        int run = edge_kind(L, s, s + 1 < e ? s + 1 : s, a);
        for (uint32_t i = s; i < e; i++) {
            uint32_t k = i + 1 < e ? i + 1 : s;
            int kind = edge_kind(L, i, k, a);
            if (kind != run) {
                if (anchor != i && run != E_SKIP) stroke_seg(fb, run, st, s_px[anchor], s_py[anchor], s_px[i], s_py[i]);
                anchor = i;
                run = kind;
            }
            float dx = s_px[k] - s_px[anchor], dy = s_py[k] - s_py[anchor];
            if (k == s || dx * dx + dy * dy >= MIN_SEG * MIN_SEG) {
                if (run != E_SKIP) stroke_seg(fb, run, st, s_px[anchor], s_py[anchor], s_px[k], s_py[k]);
                anchor = k;
            }
        }
    }
}

/* Land: polygons of a layer, filled; countries carry their tint wash. */
static void land(uint16_t *fb, const ctx_t *cx, const globe_layer_t *L, uint16_t base, float tint_op, float band_op)
{
    const trig_t *T = table_for(L);
    if (!T || !scratch(s_max_poly_pts)) return;
    /* the soft coastal band under the land: wide, faint (mn-coast-band); seaward half shows */
    stroke_t band = {C_COASTBAND, (int)(band_op * 0.32f * 256), 4.0f, 0, 0, 0};
    for (uint32_t j = 0; j < L->npolys; j++) {
        if (!poly_visible(cx->p, L, j) || !project_poly(cx->p, L, T, j)) continue;
        if (band.coast_a > 0) stroke_poly(fb, L, j, &band);
        uint16_t col = base;
        if (L->tint && tint_op > 0) {
            uint8_t t = L->tint[j] < 5 ? L->tint[j] : 4;
            col = mix(base, HEX(TINTS[t]), (int)(tint_op * 256));
        }
        fill_projected(fb, L, j, col, 256);
    }
}

/* Ink along a layer's edges: coast, and for countries the borders (and their faint sketched twin). */
static void ink(uint16_t *fb, const ctx_t *cx, const globe_layer_t *L, uint16_t coast, float coast_op, float coast_w, float border_op, float sketch_op)
{
    const trig_t *T = table_for(L);
    if (!T || !scratch(s_max_poly_pts)) return;
    stroke_t st = {coast, (int)(coast_op * 256), coast_w, (int)(border_op * 256), 0.8f, (int)(sketch_op * 256)};
    for (uint32_t j = 0; j < L->npolys; j++) {
        if (!poly_visible(cx->p, L, j) || !project_poly(cx->p, L, T, j)) continue;
        stroke_poly(fb, L, j, &st);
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
    /* eased between cells: magnified at regional zoom, straight bilinear shows the mask's facets */
    tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty);
    int x1 = x0 + 1, y1 = y0 + 1;
    x0 = ((x0 % s_cw) + s_cw) % s_cw; x1 = ((x1 % s_cw) + s_cw) % s_cw;
    if (y0 < 0) y0 = 0;
    if (y1 < 0) y1 = 0;
    if (y0 >= s_ch) y0 = s_ch - 1;
    if (y1 >= s_ch) y1 = s_ch - 1;
    const uint8_t *r0 = s_clouds + y0 * s_cw, *r1 = s_clouds + y1 * s_cw;
    return (r0[x0] * (1 - tx) + r0[x1] * tx) * (1 - ty) + (r1[x0] * (1 - tx) + r1[x1] * tx) * ty;
}

/* ---- the clouds, stippled like the phone's (beta.js GL_FIELD / GL_DRAW / GL_SHADOW) ----
 * The deck is a grid of round dots at a fixed screen pitch. Each dot reads the cloud mask at its
 * centre: thin cloud makes small dots, thick cloud larger overlapping ones in three cream washes,
 * a sepia dot marks the deck's outer edge, and the shadow is the dots' coverage, smoothed,
 * offset away from the sun and tinted sepia. The phone's pitch is 2.6 CSS px; a knob pixel is
 * about 0.77 of one, so 3.2 here. */

#define CLOUD_PITCH 3.2f
#define CLOUD_M     (CLOUD_PITCH * 12)                 /* margin past the screen, for the shadow's reach */
#define CLOUD_G     ((int)((GLOBE_W + 2 * CLOUD_M) / CLOUD_PITCH) + 2)
#define CT1 58
#define CT2 110
#define CT3 180
/* Every other row of dots sits half a pitch over, as an engraver's stipple does. The phone's
   square grid is fine at three device pixels to the CSS pixel; at one, its deck edges step. */
#define DOT_X(gx, gy) (((gx) + 0.5f + 0.5f * ((gy) & 1)) * CLOUD_PITCH - CLOUD_M)
#define DOT_Y(gy)     (((gy) + 0.5f) * CLOUD_PITCH - CLOUD_M)

/* per dot: mask value, limb nearness (0..255), radius (px * 64), cast-shadow alpha (0..255) */
static uint8_t *s_cf, *s_cg, *s_cr, *s_cs;

static inline float cloud_radius(int F, int G)
{
    return CLOUD_PITCH * (0.5f + 0.55f * fminf(1.0f, (F - CT1) / (255.0f - CT1))) * (0.6f + 0.4f * G * (1 / 255.0f));
}

static inline float smooth01(float e0, float e1, float x)
{
    float t = clampf((x - e0) / (e1 - e0), 0, 1);
    return t * t * (3 - 2 * t);
}

/* the stipple seen through a blur is its coverage: dot area per pitch squared (GL_SHADOW) */
static inline float shadow_alpha(int F, int G)
{
    if (F < CT1 - 8) return 0;
    float r = cloud_radius(F > CT1 ? F : CT1, G), area = fminf(1, (float)M_PI * r * r / (CLOUD_PITCH * CLOUD_PITCH));
    return 1 - (1 - 0.58f * area * smooth01(CT1 - 7.6f, CT1 + 7.6f, F))
             * (1 - 0.70f * area * smooth01(CT2 - 7.6f, CT2 + 7.6f, F))
             * (1 - 0.86f * area * smooth01(CT3 - 7.6f, CT3 + 7.6f, F));
}

/* one dot's field value: the mask at its centre, and how far it sits inside the limb */
static void cloud_field_rows(const proj_t *p, int ga, int gb)
{
    float R = p->R, inv = 1.0f / R;
    float ex = -p->sl0, ey = p->cl0;
    float nx = -p->sp0 * p->cl0, ny = -p->sp0 * p->sl0, nz = p->cp0;
    float ux = p->cp0 * p->cl0, uy = p->cp0 * p->sl0, uz = p->sp0;
    for (int gy = ga; gy < gb; gy++) {
        float cy = DOT_Y(gy);
        for (int gx = 0; gx < CLOUD_G; gx++) {
            int i = gy * CLOUD_G + gx;
            float cx = DOT_X(gx, gy);
            float X = (cx - CX) * inv, Yn = (CY - cy) * inv, d2 = X * X + Yn * Yn;
            s_cf[i] = 0; s_cg[i] = 0; s_cr[i] = 0; s_cs[i] = 0;
            if (d2 >= 0.995f * 0.995f) continue;
            float Z = sqrtf(1 - d2);
            float wx = X * ex + Yn * nx + Z * ux, wy = X * ey + Yn * ny + Z * uy, wz = Yn * nz + Z * uz;
            float lat = fast_atan2f(wz, sqrtf(wx * wx + wy * wy)), lng = fast_atan2f(wy, wx);
            float u = (lng * (1 / (2 * (float)M_PI)) + 0.5f) * s_cw - 0.5f, v = (0.5f - lat * (1 / (float)M_PI)) * s_ch - 0.5f;
            int F = (int)cloud_at(u, v);
            int G = (int)(clampf((0.995f - sqrtf(d2)) / 0.08f, 0, 1) * 255);
            s_cf[i] = (uint8_t)F; s_cg[i] = (uint8_t)G;
            if (F >= CT1) s_cr[i] = (uint8_t)fminf(255, cloud_radius(F, G) * 64);
            /* the shadow's own limb fade, at the dot (GL_SHADOW's limb(q)) */
            float lq = clampf((0.995f - sqrtf(d2)) / 0.135f, 0, 1);
            s_cs[i] = (uint8_t)(shadow_alpha(F, G) * lq * 255);
        }
    }
}

static inline int cf_at(int gx, int gy)
{
    return ((unsigned)gx < (unsigned)CLOUD_G && (unsigned)gy < (unsigned)CLOUD_G) ? s_cf[gy * CLOUD_G + gx] : 0;
}

/* the cloud layer's colour (premultiplied, 0..1) and alpha at a screen point */
static inline float cloud_px(float px, float py, float *r, float *g, float *b)
{
    int g0y = (int)floorf((py + CLOUD_M) / CLOUD_PITCH);
    float c1 = 0, c2 = 0, c3 = 0;
    for (int dy = -1; dy <= 1; dy++) {
        int gy = g0y + dy;
        if ((unsigned)gy >= (unsigned)CLOUD_G) continue;
        float ddy = py - DOT_Y(gy);
        int gxc = (int)floorf((px + CLOUD_M) / CLOUD_PITCH - 0.5f * (gy & 1));
        for (int dx = -1; dx <= 1; dx++) {
            int gx = gxc + dx;
            if ((unsigned)gx >= (unsigned)CLOUD_G) continue;
            int i = gy * CLOUD_G + gx, F = s_cf[i];
            if (F < CT1) continue;
            float rad = s_cr[i] * (1 / 64.0f), ddx = px - DOT_X(gx, gy);
            float d2 = ddx * ddx + ddy * ddy;
            if (d2 >= (rad + 0.5f) * (rad + 0.5f)) continue;
            float cv = clampf(rad - sqrtf(d2) + 0.5f, 0, 1);
            if (cv > c1) c1 = cv;
            if (F >= CT2 && cv > c2) c2 = cv;
            if (F >= CT3 && cv > c3) c3 = cv;
        }
    }
    float al = 0, cr = 0, cg = 0, cb = 0, k;
    if (c1 > 0) {
        k = 0.58f * c1; cr = 232 / 255.f * k; cg = 224 / 255.f * k; cb = 206 / 255.f * k; al = k;
        k = 0.70f * c2; cr = 245 / 255.f * k + cr * (1 - k); cg = 240 / 255.f * k + cg * (1 - k); cb = 228 / 255.f * k + cb * (1 - k); al = k + al * (1 - k);
        k = 0.86f * c3; cr = 252 / 255.f * k + cr * (1 - k); cg = 250 / 255.f * k + cg * (1 - k); cb = 243 / 255.f * k + cb * (1 - k); al = k + al * (1 - k);
    }
    /* the outer ring, dotted in sepia: a dot on the edge of the deck */
    int g0x = (int)floorf((px + CLOUD_M) / CLOUD_PITCH - 0.5f * (g0y & 1));
    int f0 = cf_at(g0x, g0y);
    if (f0 >= CT1 && (cf_at(g0x + 1, g0y) < CT1 || cf_at(g0x - 1, g0y) < CT1 || cf_at(g0x, g0y + 1) < CT1 || cf_at(g0x, g0y - 1) < CT1)) {
        float ddx = px - DOT_X(g0x, g0y), ddy = py - DOT_Y(g0y);
        float rr = CLOUD_PITCH * 0.22f * s_cg[g0y * CLOUD_G + g0x] * (1 / 255.0f);
        k = 0.42f * clampf(rr - sqrtf(ddx * ddx + ddy * ddy) + 0.5f, 0, 1);
        if (k > 0) { cr = 84 / 255.f * k + cr * (1 - k); cg = 64 / 255.f * k + cg * (1 - k); cb = 36 / 255.f * k + cb * (1 - k); al = k + al * (1 - k); }
    }
    *r = cr; *g = cg; *b = cb;
    return al;
}

/* the cast shadow at a (shifted) screen point: the dots' shadow alpha, read smoothly, 0..1 */
static inline float cloud_shadow(float qx, float qy)
{
    float gy = (qy + CLOUD_M) / CLOUD_PITCH - 0.5f;
    int iy = (int)floorf(gy);
    if (iy < 0 || iy + 1 >= CLOUD_G) return 0;
    float ty = gy - iy, v[2];
    for (int k = 0; k < 2; k++) {
        int row = iy + k;
        float gx = (qx + CLOUD_M) / CLOUD_PITCH - 0.5f - 0.5f * (row & 1);
        int ix = (int)floorf(gx);
        if (ix < 0 || ix + 1 >= CLOUD_G) return 0;
        float tx = gx - ix;
        const uint8_t *c = s_cs + row * CLOUD_G + ix;
        v[k] = c[0] * (1 - tx) + c[1] * tx;
    }
    return (v[0] * (1 - ty) + v[1] * ty) * (1 / 255.0f);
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
    /* clouds: 0.8 to zoom 4.6, gone by 6 (cloudOpacity); the shadow layer runs at 0.55 of that */
    float cloud_op = (s_clouds && s_cf) ? (zoom <= 4.6f ? 0.8f : zi(zoom, 4.6f, 0.8f, 6, 0)) : 0;
    float sh_x = 0, sh_y = 0;
    if (cloud_op > 0) {
        /* away from the sun. The phone casts it 11% of the radius (at most 44 px); on the knob's
           small disc that throw reads as a second, dark deck, so it is about half that */
        float vx, vy, vz, off = fminf(R * 0.055f, 20);
        to_view(p, s->sun_lat, s->sun_lng, &vx, &vy, &vz);
        float n = sqrtf(vx * vx + vy * vy);
        if (n > 0.15f) { sh_x = -vx / n * off; sh_y = vy / n * off; }
        else { sh_x = 0.423f * off; sh_y = 0.906f * off; }   /* the phone's resting sun, azimuth 335 */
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
            if (rel > 0) {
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
                float px = x + 0.5f, py = y + 0.5f, d = sqrtf(X * X + Yn * Yn);
                if (!s->draft && d < 0.99f) {
                    /* softened over a few pixels, as the phone's half-density canvas is */
                    float qx = px - sh_x, qy = py - sh_y;
                    float sh = 0.25f * (cloud_shadow(qx - 1.6f, qy - 1.6f) + cloud_shadow(qx + 1.6f, qy - 1.6f)
                                      + cloud_shadow(qx - 1.6f, qy + 1.6f) + cloud_shadow(qx + 1.6f, qy + 1.6f));
                    float a = sh * 0.85f * cloud_op * 0.4f;
                    if (a > 0.004f) c = mix(c, C_CLOUDSHADOW, (int)(a * 256));
                }
                float cr, cg, cb, al = cloud_px(px, py, &cr, &cg, &cb);
                if (al > 0.004f) {
                    float m = clampf((0.995f - d) / 0.135f, 0, 1) * cloud_op;
                    if (m > 0) {
                        float br = ((c >> 11) & 31) / 31.0f, bg = ((c >> 5) & 63) / 63.0f, bb = (c & 31) / 31.0f;
                        br = br * (1 - al * m) + cr * m; bg = bg * (1 - al * m) + cg * m; bb = bb * (1 - al * m) + cb * m;
                        c = (uint16_t)(((int)(br * 31 + 0.5f) << 11) | ((int)(bg * 63 + 0.5f) << 5) | (int)(bb * 31 + 0.5f));
                    }
                }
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
            if (v < 28) row[x] = mix(row[x], 0x0000, 6);
            else if (v > 236) row[x] = mix(row[x], 0xFFFF, 8);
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

/* ---- the spyglass: the phone's engraved ring (drawRim), fixed on the screen's edge ----
 * Paper outside the glass, then three ruled circles and two engraved scales in the rim ink,
 * at the phone's offsets from the sphere's edge. The inner scale turns with the zoom one way,
 * the outer one the other way and faster, as the phone's rimspin and rimspin2 do. */

#define LENS_R   157.0f          /* the glass: the map shows inside this */
#define RING_TURN_PER_ZOOM 36.0f /* degrees the inner scale turns per zoom level (about 13 a knob click) */
#define C_RIMINK HEX(0x5a4429)   /* --rim */

static void paper_rows(uint16_t *fb, int ya, int yb)
{
    for (int y = ya; y < yb; y++) {
        float dy = y + 0.5f - CY;
        uint16_t *row = fb + y * GLOBE_W;
        float in = LENS_R - 1;
        int xi = fabsf(dy) < in ? (int)floorf(sqrtf(in * in - dy * dy)) : 0;
        for (int x = 0; x < GLOBE_W; x++) {
            if (xi && x == CX - xi) { x = CX + xi - 1; continue; }
            float dx = x + 0.5f - CX, d = sqrtf(dx * dx + dy * dy);
            float cov = clampf(d - LENS_R + 0.5f, 0, 1);
            if (cov >= 1) row[x] = C_PAPER;
            else if (cov > 0) row[x] = mix(row[x], C_PAPER, (int)(cov * 256));
        }
    }
}

static void ticks(uint16_t *fb, float rot, int step, float r0, float r1, int long_every, float long_r1, float w, int a)
{
    for (int d = 0; d < 360; d += step) {
        float t = (d + rot) * DEG, sn = sinf(t), cs = cosf(t);
        float rr = (long_every && d % long_every == 0) ? long_r1 : r1;
        aa_line(fb, CX + sn * r0, CY - cs * r0, CX + sn * rr, CY - cs * rr, C_RIMINK, a, w);
    }
}

static void spyglass(uint16_t *fb, float zoom)
{
    const float rs = LENS_R, k = 0.9f * 256;   /* the rim canvas sits at 0.9 */
    float rot = zoom * RING_TURN_PER_ZOOM;
    aa_circle(fb, CX, CY, rs + 1.5f, 1.6f, C_RIMINK, (int)(0.85f * k));
    ticks(fb, rot, 2, rs + 2.5f, rs + 7, 10, rs + 10.5f, 1.0f, (int)(0.6f * k));
    aa_circle(fb, CX, CY, rs + 11, 2.2f, C_RIMINK, (int)(0.75f * k));
    ticks(fb, -rot * 1.47f, 5, rs + 13, rs + 19, 0, 0, 0.9f, (int)(0.45f * k));
    aa_circle(fb, CX, CY, rs + 20, 1.0f, C_RIMINK, (int)(0.55f * k));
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
        if (ex * ex + ey * ey > 152.0f * 152.0f) continue;   /* under the ring */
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
            if (c->first == s->selected) { sel_x = x; sel_y = y; }   /* only a pin on its own shows as chosen */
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
        paper_rows(a->fb, ya, yb);
        break;
    case 3:   /* the cloud dots: screen rows map onto rows of the dot grid */
        cloud_field_rows(a->p, ya * CLOUD_G / GLOBE_H, yb * CLOUD_G / GLOBE_H);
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
    if (!s_cf && s_clouds) {
        s_cf = GLOBE_ALLOC(CLOUD_G * CLOUD_G);
        s_cg = GLOBE_ALLOC(CLOUD_G * CLOUD_G);
        s_cr = GLOBE_ALLOC(CLOUD_G * CLOUD_G);
        s_cs = GLOBE_ALLOC(CLOUD_G * CLOUD_G);
        if (!s_cf || !s_cg || !s_cr || !s_cs) { free(s_cf); free(s_cg); free(s_cr); free(s_cs); s_cf = s_cg = s_cr = s_cs = NULL; }
    }
    pass_t pa = {fb, &p, s, z, 0};

    run_rows(&pa, 0);   /* paper and the engraved sea */

    /* land: the country washes to 6.5 (mn-tints), then plain land at 1:50m */
    if (z < 6.5f) {
        land(fb, &cx, &globe_countries, C_LAND, zi(z, 4.5f, 0.6f, 6.5f, 0), s->draft ? 0 : zi(z, 4.5f, 1, 6.5f, 0));
    } else {
        land(fb, &cx, &globe_land50, C_LAND, 0, 0);
    }
    land(fb, &cx, z >= 2.5f ? &globe_lakes50 : &globe_lakes110, C_SEA, 0, 0);

    if (s_cf && z < 6) run_rows(&pa, 3);   /* the cloud dots, before the pass that draws them */
    run_rows(&pa, 1);   /* relief, clouds, night, limb, grain */
    graticule(fb, &p, z);

    /* ink: coast and borders, faint at orbit, firmer as you approach */
    float border_op = z < 5 ? zi(z, 1, 0.4f, 5, 0.6f) : zi(z, 5, 0.6f, 8, 0.85f);
    /* the sketched twin is a high-density touch: at 360 px it doubles the border into a smear,
       so it stays as a faint hairline only once the country is big on screen */
    float sketch_op = s->draft ? 0 : zi(z, 3.5f, 0, 6, 0.22f);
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
    run_rows(&pa, 2);   /* paper outside the glass */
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
