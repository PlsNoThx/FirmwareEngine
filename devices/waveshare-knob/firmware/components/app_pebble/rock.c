/* rock.c - see rock.h. The sphere a rock wears down to has radius 1. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "rock.h"

#define PI_F      3.14159265f
#define SPHERE_PX 88.0f                  /* radius of the finished sphere */
#define REACH_PX  118.0f                 /* a rough rock's longest point is drawn no farther out */
#define GROUND    234.0f                 /* picture row the rock rolls on */
#define CX        (ROCK_W / 2.0f)
#define STEP      (2 * PI_F / ROCK_TURN) /* roll per detent */
#define BAND_X0   28                     /* the strip of ground: shadow and gravel */
#define BAND_X1   235
#define BAND_Y0   ((int)GROUND - 8)
#define BAND_Y1   ((int)GROUND + 24)
#define CONTACT   0.18f                  /* how high above the ground still gets ground down */
#define SMOOTH    0.025f                 /* nothing sticks out farther (2 px): call it a sphere */

/* ---- numbers ---- */

static uint32_t next(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

static float frand(uint32_t *s) { return (float)(next(s) >> 8) * (1.0f / 16777216.0f); }

static uint32_t hash3(int x, int y, int z, uint32_t seed)
{
    uint32_t h = seed ^ (uint32_t)x * 374761393u ^ (uint32_t)y * 668265263u ^ (uint32_t)z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float smooth(float t) { return t * t * (3 - 2 * t); }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Smooth noise in 0..1; wraps every `period` units (0 = never). */
static float vnoise(float x, float y, float z, uint32_t seed, int period)
{
    int xi = (int)floorf(x), yi = (int)floorf(y), zi = (int)floorf(z);
    float fx = smooth(x - xi), fy = smooth(y - yi), fz = smooth(z - zi);
    float c[8];
    for (int i = 0; i < 8; i++) {
        int a = xi + (i & 1), b = yi + ((i >> 1) & 1), d = zi + (i >> 2);
        if (period) {
            a = ((a % period) + period) % period;
            b = ((b % period) + period) % period;
            d = ((d % period) + period) % period;
        }
        c[i] = (hash3(a, b, d, seed) & 0xffff) / 65535.0f;
    }
    return lerpf(lerpf(lerpf(c[0], c[1], fx), lerpf(c[2], c[3], fx), fy),
                 lerpf(lerpf(c[4], c[5], fx), lerpf(c[6], c[7], fx), fy), fz);
}

static void normalize(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l < 1e-9f) return;
    v[0] /= l; v[1] /= l; v[2] /= l;
}

static void apply(const float *m, const float *v, float *out)
{
    for (int i = 0; i < 3; i++) out[i] = m[3 * i] * v[0] + m[3 * i + 1] * v[1] + m[3 * i + 2] * v[2];
}

/* ---- mesh ---- */

/* The vertex at this spot on the sphere, adding it if it is new. */
static int vertex(rock_t *k, const float *at, int *nv)
{
    float v[3] = {at[0], at[1], at[2]};
    normalize(v);
    for (int i = *nv - 1; i >= 0; i--) {
        float dx = k->base[i][0] - v[0], dy = k->base[i][1] - v[1], dz = k->base[i][2] - v[2];
        if (dx * dx + dy * dy + dz * dz < 1e-5f) return i;
    }
    memcpy(k->base[*nv], v, sizeof v);
    return (*nv)++;
}

static void join(rock_t *k, int a, int b)
{
    for (int i = 0; i < k->nnear[a]; i++)
        if (k->near[a][i] == b) return;
    k->near[a][k->nnear[a]++] = (uint16_t)b;
}

static void build_mesh(rock_t *k)
{
    static const uint8_t F[20][3] = {
        {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
        {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8},
        {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
    const float t = 1.6180340f;
    const float V[12][3] = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                            {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    int nv = 0, nf = 0;
    for (int f = 0; f < 20; f++) {
        /* a triangular grid over the face; row i has i + 1 points */
        int above[ROCK_FREQ + 1], row[ROCK_FREQ + 1];
        for (int i = 0; i <= ROCK_FREQ; i++) {
            for (int j = 0; j <= i; j++) {
                float at[3];
                for (int c = 0; c < 3; c++)
                    at[c] = V[F[f][0]][c] * (ROCK_FREQ - i) + V[F[f][1]][c] * (i - j) + V[F[f][2]][c] * j;
                row[j] = vertex(k, at, &nv);
            }
            for (int j = 0; j < i; j++) {
                k->face[nf][0] = (uint16_t)above[j];
                k->face[nf][1] = (uint16_t)row[j];
                k->face[nf++][2] = (uint16_t)row[j + 1];
                if (j + 1 < i) {
                    k->face[nf][0] = (uint16_t)above[j];
                    k->face[nf][1] = (uint16_t)row[j + 1];
                    k->face[nf++][2] = (uint16_t)above[j + 1];
                }
            }
            memcpy(above, row, sizeof row);
        }
    }
    memset(k->nnear, 0, sizeof k->nnear);
    for (int i = 0; i < ROCK_FACES; i++)
        for (int j = 0; j < 3; j++) {
            join(k, k->face[i][j], k->face[i][(j + 1) % 3]);
            join(k, k->face[i][(j + 1) % 3], k->face[i][j]);
        }
}

static void build_noise(rock_t *k)
{
    for (int z = 0; z < ROCK_NOISE; z++)
        for (int y = 0; y < ROCK_NOISE; y++)
            for (int x = 0; x < ROCK_NOISE; x++) {
                float a = vnoise(x / 8.0f, y / 8.0f, z / 8.0f, 11, ROCK_NOISE / 8);
                float b = vnoise(x / 4.0f, y / 4.0f, z / 4.0f, 23, ROCK_NOISE / 4);
                k->noise[(z * ROCK_NOISE + y) * ROCK_NOISE + x] = (uint8_t)clampf((a * 0.66f + b * 0.34f - 0.5f) * 340 + 128, 0, 255);
            }
}

/* ---- the rock ---- */

static void spin(float *m, int axis, float a)
{
    int p = (axis + 1) % 3, q = (axis + 2) % 3;
    float c = cosf(a), s = sinf(a);
    for (int col = 0; col < 3; col++) {
        float u = m[3 * p + col], v = m[3 * q + col];
        m[3 * p + col] = c * u - s * v;
        m[3 * q + col] = s * u + c * v;
    }
}

static void random_dir(uint32_t *s, float *v)
{
    float z = 2 * frand(s) - 1, a = 2 * PI_F * frand(s), q = sqrtf(1 - z * z);
    v[0] = q * cosf(a);
    v[1] = q * sinf(a);
    v[2] = z;
}

void rock_new(rock_t *k, uint32_t seed)
{
    uint32_t s = seed;
    for (int i = 0; i < 4; i++) next(&s);    /* small seeds start out alike */
    k->seed = seed;
    k->worn = 0;
    k->pending = k->travel = k->sway = 0;
    memset(k->chip, 0, sizeof k->chip);
    for (int i = 0; i < 3; i++) k->grain[i] = (int)(next(&s) & 2047);

    /* Nudge the mesh about, so no two rocks share the same facets. */
    for (int i = 0; i < ROCK_VERTS; i++) {
        for (int j = 0; j < 3; j++) k->dir[i][j] = k->base[i][j] + (frand(&s) - 0.5f) * 0.12f;
        normalize(k->dir[i]);
    }

    /* Anything from a squat lump to a flat slab or a long shard. */
    float stretch[3];
    stretch[0] = 1.0f + 0.8f * frand(&s);
    stretch[1] = 0.65f + 0.45f * frand(&s);
    stretch[2] = 0.45f + 0.5f * frand(&s);

    int cuts = 6 + (int)(next(&s) % 10);                  /* flat broken faces */
    float cut[18][4];
    for (int c = 0; c < cuts; c++) {
        random_dir(&s, cut[c]);
        cut[c][3] = 0.42f + 0.55f * frand(&s);
        for (int j = 0; j < 3; j++) cut[c][3] *= 0.5f + 0.5f * stretch[j];
        cut[c][3] *= 1.15f;
    }
    int bites = 3 + (int)(next(&s) % 4);                  /* chunks knocked out */
    float bite[6][5];
    for (int b = 0; b < bites; b++) {
        random_dir(&s, bite[b]);
        bite[b][3] = 0.72f + 0.2f * frand(&s);            /* cosine of its half-width */
        bite[b][4] = 0.18f + 0.3f * frand(&s);            /* depth */
    }
    float lumpy = 0.9f + 0.9f * frand(&s), craggy = 0.2f + 0.35f * frand(&s);

    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < ROCK_VERTS; i++) {
        const float *d = k->dir[i];
        float r = 1 / sqrtf(d[0] * d[0] / (stretch[0] * stretch[0]) + d[1] * d[1] / (stretch[1] * stretch[1]) +
                            d[2] * d[2] / (stretch[2] * stretch[2]));
        r *= 1 + lumpy * (vnoise(d[0] * 1.6f + 9, d[1] * 1.6f + 9, d[2] * 1.6f + 9, seed, 0) - 0.5f);
        for (int c = 0; c < cuts; c++) {
            float dot = d[0] * cut[c][0] + d[1] * cut[c][1] + d[2] * cut[c][2];
            if (dot * r > cut[c][3]) r = cut[c][3] / dot;
        }
        for (int b = 0; b < bites; b++) {
            float dot = d[0] * bite[b][0] + d[1] * bite[b][1] + d[2] * bite[b][2];
            if (dot > bite[b][3]) r -= bite[b][4] * sqrtf((dot - bite[b][3]) / (1 - bite[b][3]));
        }
        /* sharp ridges, then grit */
        float ridge = 1 - fabsf(2 * vnoise(d[0] * 3.3f + 9, d[1] * 3.3f + 9, d[2] * 3.3f + 9, seed + 1, 0) - 1);
        r *= 1 + craggy * (ridge * ridge - 0.4f);
        r *= 1 + 0.12f * (frand(&s) - 0.5f);
        if (frand(&s) > 0.955f) r *= 1.2f;                 /* the odd jutting point */
        if (r < 0.15f) r = 0.15f;
        k->r[i] = r;
        if (r < lo) lo = r;
        if (r > hi) hi = r;
    }
    float reach = 1.35f + 0.45f * frand(&s);               /* how far it sticks out past the sphere */
    for (int i = 0; i < ROCK_VERTS; i++) k->r[i] = k->r0[i] = 1 + (k->r[i] - lo) / (hi - lo) * reach;

    memset(k->m, 0, sizeof k->m);
    k->m[0] = k->m[4] = k->m[8] = 1;
    spin(k->m, 0, 2 * PI_F * frand(&s));
    spin(k->m, 1, 2 * PI_F * frand(&s));
    spin(k->m, 2, 2 * PI_F * frand(&s));
}

void rock_init(rock_t *k, uint32_t seed)
{
    build_mesh(k);
    build_noise(k);
    k->look = ROCK_MARBLE;
    rock_new(k, seed);
}

float rock_roundness(const rock_t *k) { return clampf((float)k->worn / ROCK_FULL, 0, 1); }

/* The harder the stone, the slower it wears. The figures go as twice the Mohs
 * hardness (marble 3, obsidian 5.5, dalmatian 7, cat's eye / chrysoberyl 8.5),
 * except sandstone, whose loosely held grains rub off fastest; wireframe is the
 * control. They set the pace of wear, not a count: a rock is done when it is
 * round, typically after rather more turns than this. */
int rock_turns(int look)
{
    static const uint8_t turns[ROCK_LOOKS] = {6, 5, 11, 14, 17, 10};
    return look >= 0 && look < ROCK_LOOKS ? turns[look] : 10;
}

/* Pixels per unit: the rough rock is drawn small enough to fit, and grows into view as it wears. */
static float scale_of(const rock_t *k)
{
    float far = 1;
    for (int i = 0; i < ROCK_VERTS; i++)
        if (k->r[i] > far) far = k->r[i];
    return fminf(SPHERE_PX, REACH_PX / far);
}

/* How far below its centre the rock reaches. */
static float support(const rock_t *k)
{
    float low = 0;
    for (int i = 0; i < ROCK_VERTS; i++) {
        float y = (k->m[3] * k->dir[i][0] + k->m[4] * k->dir[i][1] + k->m[5] * k->dir[i][2]) * k->r[i];
        if (-y > low) low = -y;
    }
    return low;
}

static void chip(rock_t *k, int dir)
{
    for (int i = 0; i < ROCK_CHIPS; i++) {
        rock_chip_t *c = &k->chip[i];
        if (c->life > 0) continue;
        c->x = CX + (frand(&k->rng) - 0.5f) * 44;
        c->y = GROUND - 2;
        c->vx = -dir * (1 + 4 * frand(&k->rng));
        c->vy = -1.5f - 4 * frand(&k->rng);
        c->life = (float)(8 + next(&k->rng) % 10);
        return;
    }
}

/* How far the worst bump still sticks out past the sphere. */
static float bump(const float *r)
{
    float most = 0;
    for (int i = 0; i < ROCK_VERTS; i++)
        if (r[i] - 1 > most) most = r[i] - 1;
    return most;
}

/* One detent's worth of grinding. Only what touches the ground is worn, so the
 * rock gets round no faster than it is rolled over its bumps. */
static void wear(rock_t *k, int dir)
{
    if (k->worn >= ROCK_FULL) return;
    float pace = 23.0f / rock_turns(k->look);               /* soft stone loses more per click */
    float low = support(k), ground_off = 0;
    for (int i = 0; i < ROCK_VERTS; i++) {
        float y = (k->m[3] * k->dir[i][0] + k->m[4] * k->dir[i][1] + k->m[5] * k->dir[i][2]) * k->r[i];
        float w = clampf((-y - (low - CONTACT)) / CONTACT, 0, 1);
        if (w <= 0) continue;
        float mean = 0;
        for (int n = 0; n < k->nnear[i]; n++) mean += k->r[k->near[i][n]];
        mean /= k->nnear[i];
        float r = k->r[i];
        float off = (r - 1) * 0.05f + 0.025f;                /* a share, plus a little so it finishes */
        if (r > mean) off += (r - mean) * 0.025f;            /* sharp points go first */
        r -= fminf(off * w * pace, fmaxf(0.045f, (r - 1) * 0.25f));   /* no bump vanishes in one click */
        if (r < 1) r = 1;
        ground_off += k->r[i] - r;
        k->r[i] = r;
    }
    int n = (int)(ground_off * 12) + 1;
    for (int i = 0; i < n && i < 4; i++) chip(k, dir);

    /* Progress is read off the shape. The square root keeps it moving evenly
     * with the rolling, as the last bumps are the slowest to go. */
    float left = bump(k->r);
    if (left < SMOOTH) {
        for (int i = 0; i < ROCK_VERTS; i++) k->r[i] = 1;
        k->worn = ROCK_FULL;
        return;
    }
    float first = bump(k->r0);
    float done = (1 - sqrtf(left / first)) / (1 - sqrtf(SMOOTH / first));
    uint32_t worn = (uint32_t)(clampf(done, 0, 0.99f) * ROCK_FULL);
    if (worn > k->worn) k->worn = worn;
    if (!k->worn) k->worn = 1;                              /* touched, so worth keeping */
}

/* Keep rounding errors from skewing the matrix. */
static void square(float *m)
{
    normalize(m);
    float d = m[0] * m[3] + m[1] * m[4] + m[2] * m[5];
    for (int i = 0; i < 3; i++) m[3 + i] -= d * m[i];
    normalize(m + 3);
    m[6] = m[1] * m[5] - m[2] * m[4];
    m[7] = m[2] * m[3] - m[0] * m[5];
    m[8] = m[0] * m[4] - m[1] * m[3];
}

void rock_turn(rock_t *k, int detents)
{
    int dir = detents > 0 ? 1 : -1;
    for (int i = 0; i < detents * dir; i++) {
        wear(k, dir);
        k->pending += dir * STEP;
    }
    k->pending = clampf(k->pending, -6 * STEP, 6 * STEP);   /* don't lag behind a fast spin */
}

bool rock_animate(rock_t *k, float frames)
{
    bool moving = false;
    if (k->pending != 0) {
        float a = k->pending * (1 - powf(0.55f, frames));
        if (fabsf(k->pending) < 0.02f) a = k->pending;
        k->pending -= a;
        k->sway += fabsf(a);
        spin(k->m, 2, -a);                                  /* roll sideways */
        /* ...while its heading wanders at random, so every side gets its turn underneath */
        spin(k->m, 1, a * 3 * (vnoise(k->sway * 0.5f, 0.5f, 0.5f, k->seed, 0) - 0.5f));
        spin(k->m, 0, a * 3 * (vnoise(k->sway * 0.5f, 0.5f, 0.5f, k->seed + 1, 0) - 0.5f));
        square(k->m);
        k->travel -= a * scale_of(k);                       /* the ground slides past, the other way */
        moving = true;
    }
    for (int i = 0; i < ROCK_CHIPS; i++) {
        rock_chip_t *c = &k->chip[i];
        if (c->life <= 0) continue;
        c->x += c->vx * frames;
        c->y += c->vy * frames;
        c->vy += 0.7f * frames;
        if (c->y > GROUND + 6) { c->y = GROUND + 6; c->vy *= -0.4f; c->vx *= 0.6f; }
        c->life -= frames;
        moving = true;
    }
    return moving;
}

void rock_save(const rock_t *k, rock_save_t *s)
{
    memset(s, 0, sizeof *s);
    s->seed = k->seed;
    s->worn = k->worn;
    s->look = (uint8_t)k->look;
    memcpy(s->m, k->m, sizeof s->m);
    for (int i = 0; i < ROCK_VERTS; i++) s->r[i] = (uint16_t)lroundf(k->r[i] * 20000);
}

bool rock_load(rock_t *k, const rock_save_t *s)
{
    if (s->look >= ROCK_LOOKS || s->worn > ROCK_FULL) return false;
    rock_new(k, s->seed);
    k->worn = s->worn;
    k->look = s->look;
    memcpy(k->m, s->m, sizeof k->m);
    for (int i = 0; i < ROCK_VERTS; i++) k->r[i] = s->r[i] / 20000.0f;
    return true;
}

/* ---- stones ---- */

const char *rock_look_name(int look)
{
    static const char *const names[ROCK_LOOKS] = {
        "marble", "sandstone", "obsidian", "dalmatian", "cat's eye", "wireframe"};
    return look >= 0 && look < ROCK_LOOKS ? names[look] : "";
}

typedef struct { uint8_t r, g, b; } rgb_t;

static inline rgb_t mix(rgb_t a, rgb_t b, int t)   /* t = 0..256 */
{
    if (t < 0) t = 0;
    if (t > 256) t = 256;
    return (rgb_t){(uint8_t)(a.r + (((b.r - a.r) * t) >> 8)), (uint8_t)(a.g + (((b.g - a.g) * t) >> 8)),
                   (uint8_t)(a.b + (((b.b - a.b) * t) >> 8))};
}

static inline int vol(const rock_t *k, int x, int y, int z)
{
    const int M = ROCK_NOISE - 1;
    return k->noise[((z & M) * ROCK_NOISE + (y & M)) * ROCK_NOISE + (x & M)];
}

/* The colour inside the stone at a point (256 = one sphere radius). */
static rgb_t stone(const rock_t *k, int x, int y, int z)
{
    int u = x >> 3, v = y >> 3, w = z >> 3;               /* 32 noise texels per radius */
    int big = vol(k, u, v, w);
#define FINE vol(k, u * 3 + 17, v * 3 + 5, w * 3 + 29)
    switch (k->look) {
    case ROCK_MARBLE: {
        int slow = vol(k, u >> 1, v >> 1, w >> 1);
        int t = (x + y / 2 + (slow - 128) * 2 + (big - 128) / 3) & 255;
        int vein = t < 128 ? 128 - t : t - 128;                    /* 0 on a vein */
        rgb_t c = mix((rgb_t){214, 214, 218}, (rgb_t){244, 241, 234}, big);
        if (vein < 30) c = mix((rgb_t){92, 98, 112}, c, vein * 7 + 40);
        int hair = (y - z / 2 + (slow - 128) * 3 - (big - 128) / 4 + 90) & 255;
        if (hair > 118 && hair < 132) c = mix(c, (rgb_t){150, 140, 128}, 150);
        return c;
    }
    case ROCK_SANDSTONE: {
        static const rgb_t band[8] = {{201, 142, 90}, {226, 180, 122}, {168, 100, 66}, {214, 160, 104},
                                      {236, 200, 146}, {186, 118, 76}, {220, 170, 112}, {150, 86, 60}};
        int h = y * 3 + (big - 128) + 4096;
        rgb_t c = mix(band[(h >> 6) & 7], band[((h >> 6) + 1) & 7], ((h & 63) - 48) * 16);
        return mix(c, (rgb_t){118, 72, 50}, (vol(k, x >> 1, y >> 1, z >> 1) - 170) * 3);   /* grain */
    }
    case ROCK_OBSIDIAN: {
        rgb_t c = mix((rgb_t){34, 32, 44}, (rgb_t){78, 52, 104}, (big - 110) * 3);
        int t = (y - x / 2 + (big - 128) * 2) & 255;
        if (t < 20) c = mix(c, (rgb_t){128, 114, 150}, (10 - (t < 10 ? 10 - t : t - 10)) * 20);
        return c;
    }
    case ROCK_DALMATIAN: {   /* cream jasper, black spots, a few rusty ones */
        rgb_t c = mix((rgb_t){198, 184, 158}, (rgb_t){232, 224, 204}, (big - 70) * 2);
        c = mix(c, (rgb_t){168, 150, 128}, (FINE - 170) * 4);
        int spot = vol(k, x >> 2, y >> 2, z >> 2);
        int rust = vol(k, (x >> 2) + 27, (y >> 2) + 43, (z >> 2) + 11);
        if (rust > 198) c = mix(c, (rgb_t){150, 92, 56}, (rust - 198) * 32);
        if (spot > 188) c = mix(c, (rgb_t){30, 28, 28}, (spot - 188) * 40);
        return c;
    }
    default: {   /* cat's eye: honey, with fine fibres that carry the slit of light */
        rgb_t c = mix((rgb_t){92, 62, 16}, (rgb_t){172, 128, 40}, (big - 60) * 2);
        int fibre = vol(k, x >> 5, y >> 1, z >> 1);
        return mix(c, (rgb_t){206, 170, 72}, (fibre - 150) * 3);
    }
    }
}

/* ---- drawing ---- */

static inline uint16_t pack(int r, int g, int b)
{
    r = r > 255 ? 255 : r < 0 ? 0 : r;
    g = g > 255 ? 255 : g < 0 ? 0 : g;
    b = b > 255 ? 255 : b < 0 ? 0 : b;
    return (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

static void dot(uint16_t *px, int x, int y, int size, uint16_t c)
{
    for (int j = y; j < y + size; j++)
        for (int i = x; i < x + size; i++)
            if (i >= 0 && i < ROCK_W && j >= 0 && j < ROCK_H) px[j * ROCK_W + i] = c;
}

static void line(uint16_t *px, float x0, float y0, float x1, float y1, uint16_t c)
{
    float dx = x1 - x0, dy = y1 - y0;
    int n = (int)fmaxf(fabsf(dx), fabsf(dy)) + 1;
    for (int i = 0; i <= n; i++) dot(px, (int)(x0 + dx * i / n), (int)(y0 + dy * i / n), 1, c);
}

static void ground(const rock_t *k, uint16_t *px, float low, float scale)
{
    float wide = 30 + low * scale * 0.62f;
    for (int y = -11; y <= 11; y++)                          /* shadow */
        for (int x = (int)-wide; x <= (int)wide; x++) {
            float d = (x * x) / (wide * wide) + (y * y) / 121.0f;
            if (d >= 1) continue;
            int v = (int)((1 - d) * 58);
            dot(px, (int)CX + x, (int)GROUND + 3 + y, 1, pack(v, v, v + 4));
        }
    for (int i = 0; i < 46; i++) {                           /* gravel, moving with the roll */
        uint32_t h = hash3(i, 5, 9, 77);
        float x = fmodf((float)(h % 520) + k->travel, 520);
        if (x < 0) x += 520;
        x -= 130;
        int y = (int)GROUND + 4 + (int)((h >> 10) % 18);
        int v = 40 + (int)((h >> 18) % 70);
        if (x < BAND_X0 + 2 || x > BAND_X1 - 4) continue;
        dot(px, (int)x, y, 1 + (int)((h >> 26) % 3), pack(v, v, v));
    }
}

/* What is blended across a triangle: depth, place in the stone, light, gloss, slit. */
enum { A_Z, A_U, A_V, A_W, A_LIT, A_GLOSS, A_EYE, ATTRS };
typedef struct { float x, y, a[ATTRS]; } corner_t;

/* 20.12. The limit is above any value a corner can have, so it only bites on the
 * gradients of hair-thin slivers, and leaves room to add a few steps in 32 bits. */
static inline int32_t fixed(float v)
{
    return (int32_t)(clampf(v, -100000, 100000) * 4096);
}

/* Fill one triangle, row by row, with integer steps along each row. With step 2
 * the corners are at half size and each sample covers 2 x 2 pixels. */
static void triangle(rock_t *k, uint16_t *px, const corner_t *co, int step, int power)
{
    const corner_t *a = &co[0], *b = &co[1], *c = &co[2];
    float area = (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x);
    if (area >= -0.01f) return;                              /* facing away (screen y is down) */
    const int w = ROCK_W / step, h = ROCK_H / step;
    float top = fminf(a->y, fminf(b->y, c->y)), bottom = fmaxf(a->y, fmaxf(b->y, c->y));
    int y0 = (int)ceilf(top - 0.51f), y1 = (int)floorf(bottom - 0.49f);
    if (y0 < 0) y0 = 0;
    if (y1 > h - 1) y1 = h - 1;
    if (y0 > y1) return;

    /* each edge limits a row from the left or the right */
    float at[3], slope[3];
    int side[3];
    for (int e = 0; e < 3; e++) {
        const corner_t *p = &co[e], *q = &co[(e + 1) % 3];
        float dy = q->y - p->y;
        side[e] = dy < -1e-4f ? 1 : dy > 1e-4f ? -1 : 0;     /* 1: a right edge, -1: a left edge */
        slope[e] = side[e] ? (q->x - p->x) / dy : 0;
        at[e] = p->x - p->y * slope[e];
    }
    float gx[ATTRS], gy[ATTRS], inv = 1 / area;
    int32_t dx[ATTRS];
    for (int i = 0; i < ATTRS; i++) {
        float ab = b->a[i] - a->a[i], ac = c->a[i] - a->a[i];
        gx[i] = (ab * (c->y - a->y) - ac * (b->y - a->y)) * inv;
        gy[i] = (ac * (b->x - a->x) - ab * (c->x - a->x)) * inv;
        dx[i] = fixed(gx[i]);
    }
    for (int y = y0; y <= y1; y++) {
        float py = y + 0.5f, left = 0, right = (float)w;
        for (int e = 0; e < 3; e++) {
            if (!side[e]) continue;
            float x = at[e] + slope[e] * py;
            if (side[e] > 0) { if (x < right) right = x; }
            else if (x > left) left = x;
        }
        int x0 = (int)ceilf(left - 0.52f), x1 = (int)floorf(right - 0.48f);
        if (x0 < 0) x0 = 0;
        if (x1 > w - 1) x1 = w - 1;
        if (x0 > x1) continue;
        float ox = x0 + 0.5f - a->x, oy = py - a->y;
        int32_t v[ATTRS];
        for (int i = 0; i < ATTRS; i++) v[i] = fixed(a->a[i] + gx[i] * ox + gy[i] * oy);
        uint16_t *z = &k->z[y * w + x0];
        for (int x = x0; x <= x1; x++, z++) {
            int32_t depth = v[A_Z] >> 12;
            if (depth > *z) {
                *z = (uint16_t)(depth > 65535 ? 65535 : depth);
                rgb_t s = stone(k, v[A_U] >> 12, v[A_V] >> 12, v[A_W] >> 12);
                int lit = v[A_LIT] >> 12, gloss = v[A_GLOSS] >> 12;
                int r = ((s.r * lit) >> 8) + gloss, g = ((s.g * lit) >> 8) + gloss, bl = ((s.b * lit) >> 8) + gloss;
                if (power) {                                 /* cat's eye: a soft glow, a hot core */
                    int off = abs(v[A_EYE] >> 2);            /* 1024 = 1.0 */
                    if (off < 287) {
                        int glow = (287 - off) * 256 / 287, core = off < 82 ? (82 - off) * 256 / 82 : 0;
                        int soft = (glow * glow) >> 8;
                        r += ((110 * soft + 150 * core) * power) >> 16;
                        g += ((100 * soft + 150 * core) * power) >> 16;
                        bl += ((45 * soft + 105 * core) * power) >> 16;
                    }
                }
                uint16_t col = pack(r, g, bl);
                uint16_t *out = &px[y * step * ROCK_W + x * step];
                out[0] = col;
                if (step == 2) out[1] = out[ROCK_W] = out[ROCK_W + 1] = col;
            }
            for (int i = 0; i < ATTRS; i++) v[i] += dx[i];
        }
    }
}

static void widen(rock_rect_t *r, int x0, int y0, int x1, int y1)
{
    if (x0 < r->x0) r->x0 = (int16_t)(x0 < 0 ? 0 : x0);
    if (y0 < r->y0) r->y0 = (int16_t)(y0 < 0 ? 0 : y0);
    if (x1 > r->x1) r->x1 = (int16_t)(x1 > ROCK_W - 1 ? ROCK_W - 1 : x1);
    if (y1 > r->y1) r->y1 = (int16_t)(y1 > ROCK_H - 1 ? ROCK_H - 1 : y1);
}

static void face_normal(const float *a, const float *b, const float *c, float *n)
{
    float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    n[0] = u[1] * v[2] - u[2] * v[1];
    n[1] = u[2] * v[0] - u[0] * v[2];
    n[2] = u[0] * v[1] - u[1] * v[0];
}

rock_rect_t rock_draw(rock_t *k, uint16_t *px, int step)
{
    static const float sun[3] = {-0.48f, 0.62f, 0.62f};      /* up, left, in front */
    static const float half[3] = {-0.266f, 0.344f, 0.900f};  /* between the sun and the eye */
    /* shine of the rough stone and of the polished sphere, per look */
    static const uint8_t SHINE[ROCK_LOOKS][2] = {{50, 190}, {0, 45}, {150, 235}, {35, 160}, {40, 110}, {0, 0}};

    float round = rock_roundness(k);
    float low = support(k);
    float scale = scale_of(k);
    float cy = GROUND - low * scale;

    float turned[3];
    for (int i = 0; i < ROCK_VERTS; i++) {
        apply(k->m, k->dir[i], turned);
        for (int j = 0; j < 3; j++) k->pos[i][j] = turned[j] * k->r[i];
        k->nrm[i][0] = k->nrm[i][1] = k->nrm[i][2] = 0;
    }
    float n[3];
    for (int f = 0; f < ROCK_FACES; f++) {
        const uint16_t *v = k->face[f];
        face_normal(k->pos[v[0]], k->pos[v[1]], k->pos[v[2]], n);
        for (int j = 0; j < 3; j++)
            for (int c = 0; c < 3; c++) k->nrm[v[j]][c] += n[c];
    }
    for (int i = 0; i < ROCK_VERTS; i++) normalize(k->nrm[i]);

    /* What this picture covers: the ground, the rock, any flying chips. Wipe that
     * and whatever the last one covered, and nothing else. */
    rock_rect_t now = {BAND_X0, BAND_Y0, BAND_X1, BAND_Y1};
    for (int i = 0; i < ROCK_VERTS; i++) {
        int x = (int)(CX + k->pos[i][0] * scale), y = (int)(cy - k->pos[i][1] * scale);
        widen(&now, x - 2, y - 2, x + 3, y + 3);
    }
    for (int i = 0; i < ROCK_CHIPS; i++) {
        const rock_chip_t *c = &k->chip[i];
        if (c->life > 0) widen(&now, (int)c->x - 1, (int)c->y - 1, (int)c->x + 3, (int)c->y + 3);
    }
    rock_rect_t dirty = now;
    widen(&dirty, k->shown.x0, k->shown.y0, k->shown.x1, k->shown.y1);
    k->shown = now;
    for (int y = dirty.y0; y <= dirty.y1; y++)
        memset(&px[y * ROCK_W + dirty.x0], 0, (size_t)(dirty.x1 - dirty.x0 + 1) * sizeof *px);
    if (k->look == ROCK_WIREFRAME) step = 1;                  /* lines are cheap */
    for (int y = now.y0 / step; y <= now.y1 / step; y++)
        memset(&k->z[y * (ROCK_W / step) + now.x0 / step], 0, (size_t)(now.x1 / step - now.x0 / step + 1) * sizeof *k->z);
    ground(k, px, low, scale);

    if (k->look == ROCK_WIREFRAME) {
        /* Each edge belongs to two faces; draw it when a front face walks it upwards. */
        for (int f = 0; f < ROCK_FACES; f++) {
            const uint16_t *v = k->face[f];
            face_normal(k->pos[v[0]], k->pos[v[1]], k->pos[v[2]], n);
            bool front = n[2] > 0;
            for (int j = 0; j < 3; j++) {
                int a = v[j], b = v[(j + 1) % 3];
                if (a > b) continue;
                float z = (k->pos[a][2] + k->pos[b][2]) * 0.5f;
                int g;
                if (z > 0) g = front ? (int)(110 + 145 * clampf(z, 0, 1)) : 0;
                else g = !front ? 48 : 0;                     /* the far side, faintly */
                if (!g) continue;
                line(px, CX + k->pos[a][0] * scale, cy - k->pos[a][1] * scale,
                     CX + k->pos[b][0] * scale, cy - k->pos[b][1] * scale,
                     pack(g * 9 / 20, g, g * 9 / 10));
            }
        }
    } else {
        float soften = round * round;                           /* crisp facets early, smooth later */
        float shine = lerpf(SHINE[k->look][0], SHINE[k->look][1], round * round);
        corner_t co[3];
        float half_size = 1.0f / step;
        int power = k->look == ROCK_CATSEYE ? (int)((0.55f + 0.45f * round) * 256) : 0;
        /* cat's eye: the slit stands nearly upright and sways as the stone rolls */
        float tilt = 0.45f * sinf(k->sway * 0.6f) + 0.18f, fx = cosf(tilt), fy = sinf(tilt);
        for (int f = 0; f < ROCK_FACES; f++) {
            const uint16_t *v = k->face[f];
            face_normal(k->pos[v[0]], k->pos[v[1]], k->pos[v[2]], n);
            normalize(n);
            for (int j = 0; j < 3; j++) {
                int i = v[j];
                float m[3];
                for (int c = 0; c < 3; c++) m[c] = lerpf(n[c], k->nrm[i][c], soften);
                normalize(m);
                float d = m[0] * sun[0] + m[1] * sun[1] + m[2] * sun[2];
                float h = m[0] * half[0] + m[1] * half[1] + m[2] * half[2];
                float rim = 1 - clampf(m[2], 0, 1);
                if (h < 0) h = 0;
                float h8 = h * h; h8 *= h8; h8 *= h8;
                co[j] = (corner_t){
                    .x = (CX + k->pos[i][0] * scale) * half_size,
                    .y = (cy - k->pos[i][1] * scale) * half_size,
                    .a = {
                        (k->pos[i][2] + 2.8f) * 11500,
                        k->dir[i][0] * k->r[i] * 256 + k->grain[0],
                        k->dir[i][1] * k->r[i] * 256 + k->grain[1],
                        k->dir[i][2] * k->r[i] * 256 + k->grain[2],
                        62 + 226 * clampf(d, 0, 1) + 26 * rim * rim,
                        shine * h8 * h8 + (k->look == ROCK_OBSIDIAN ? 70 * rim * rim : 0),   /* glassy edge */
                        m[0] * fx + m[1] * fy + 0.2f,
                    },
                };
            }
            triangle(k, px, co, step, power);
        }
    }

    for (int i = 0; i < ROCK_CHIPS; i++) {
        const rock_chip_t *c = &k->chip[i];
        if (c->life <= 0) continue;
        uint16_t col = pack(190, 178, 160);
        if (k->look == ROCK_WIREFRAME) col = pack(115, 255, 230);
        else {
            rgb_t s = stone(k, i * 37, i * 91, i * 53);
            col = pack(s.r + 20, s.g + 20, s.b + 20);
        }
        dot(px, (int)c->x, (int)c->y, c->life > 6 ? 3 : 2, col);
    }
    return dirty;
}
