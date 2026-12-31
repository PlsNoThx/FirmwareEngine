/*
 * globe.h - the knob's own globe: an orthographic Earth drawn into an RGB565
 * framebuffer, in Muninn's chart colours.
 *
 * It follows the phone's globe layer by layer (beta.js): an engraved sea,
 * country tints with coast ink and borders (Muninn's own world.geo.json),
 * relief from the same Terrarium elevation tiles, the stippled clouds and
 * their cast shadow, the ruled graticule, banded night with city lamps, the
 * limb tone, paper grain, coins and the sight, all inside the phone's
 * engraved spyglass ring on the screen's edge. Past zoom 6.5 the tints fade and Natural
 * Earth 1:50m land carries on.
 *
 * Plain C with no LVGL or ESP-IDF calls, so it also builds on a desktop for
 * previews (tools/preview.c). The pins are Muninn's own open-data points
 * (place_display), never Google coordinates.
 *
 * Zoom follows MapLibre's numbers (a 512 px world at zoom 0), so the knob
 * and the phone agree on what "zoom 9" means.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GLOBE_W 360
#define GLOBE_H 360
#define GLOBE_MIN_ZOOM 0.8f
#define GLOBE_MAX_ZOOM 16.0f

typedef struct {
    const int16_t *pts;      /* lat, lng pairs, 180 steps per degree */
    const uint32_t *rings;   /* ring i is pts[rings[i] .. rings[i+1]) (in points) */
    const uint32_t *polys;   /* polygon j is rings[polys[j] .. polys[j+1]): outer ring, then holes */
    const int16_t *bbox;     /* per polygon: lat min, lat max, lng min, lng max (same steps) */
    uint32_t npolys;
    const uint8_t *tint;     /* countries only: per polygon tint class (the phone's `t`), else NULL */
    const uint8_t *border;   /* countries only: bit per point, set when the edge to the next point is a border, else NULL */
    const uint8_t *dup;      /* countries only: set on the second copy of a shared border, which is not inked again */
} globe_layer_t;

typedef struct {
    const uint8_t *bits;     /* 8-bit coverage, glyph after glyph, each w x h */
    const uint16_t *off;     /* where each glyph starts in bits */
    const uint8_t *w;        /* glyph widths */
    uint8_t h, ascent;
} globe_font_t;             /* the digits 0-9, + and k */

extern const globe_font_t globe_font_small, globe_font_large;

typedef struct {
    const int16_t *pts;      /* lat, lng, size (1..3) */
    uint32_t n;
} globe_cities_t;

extern const globe_layer_t globe_countries, globe_land110, globe_land50, globe_lakes110, globe_lakes50;
extern const globe_cities_t globe_cities;

typedef struct {
    double lat, lng;         /* centre of the screen (the sight) */
    float zoom;              /* MapLibre zoom */
} globe_view_t;

typedef struct {
    float lat, lng;          /* display point (place_display) */
    uint8_t fav;             /* 1 favourite, 0 want-to-go */
} globe_pin_t;

/* What was drawn where, for taps: one entry per coin or pin. */
typedef struct {
    int16_t x, y, r;
    uint16_t count;
    int32_t pin;             /* the pin's index when count == 1, else -1 */
    float lat, lng;          /* the coin's centre on the Earth */
} globe_hit_t;

#define GLOBE_MAX_HITS 256
typedef struct {
    globe_hit_t hit[GLOBE_MAX_HITS];
    int n;
} globe_hits_t;

typedef struct {
    const globe_pin_t *pins;
    int npins;
    int selected;            /* pin index to ring, or -1 */
    bool night;              /* shade the night side and light the cities */
    float sun_lat, sun_lng;  /* subsolar point, from globe_subsolar() */
    bool draft;              /* while moving: skip relief, paper grain and the clouds' shadow */
} globe_scene_t;

/* Today's clouds: an 8-bit mask over latitude/longitude (w x h, row 0 at 90 N), built from
   Muninn's /api/clouds snapshot by globe_cloud_mask(). Until set, no clouds. */
void globe_set_clouds(const uint8_t *mask, int w, int h);
/* The phone's mask from one RGB888 pixel of NASA's true-colour snapshot (bright, unsaturated = cloud). */
static inline uint8_t globe_cloud_mask(uint8_t r, uint8_t g, uint8_t b)
{
    float L = 0.3f * r + 0.55f * g + 0.15f * b;
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    float a = (L > 130 ? (L - 130) / 90 : 0) * (mx - mn < 70 ? 1 - (mx - mn) / 70.0f : 0);
    float v = a * 250;
    return (uint8_t)(v > 255 ? 255 : v);
}

/* The relief texture (data/relief.bin, 2048 x 1024 cells at 4 bits). Until set, no relief. */
void globe_set_relief(const uint8_t *relief);

/* Globe radius in pixels at a zoom. */
float globe_radius(float zoom);

/* Draw the whole frame. hits may be NULL. */
void globe_render(uint16_t *fb, const globe_view_t *v, const globe_scene_t *s, globe_hits_t *hits);

/* Where the sun is overhead at a Unix time (seconds, UTC). */
void globe_subsolar(int64_t unix_seconds, float *lat, float *lng);

/* Optional: run fn(arg, ya, yb) over the rows 0..GLOBE_H, split however you like (e.g. half on
   each core), and return when all of it is done. Without a runner the passes run in one go. */
typedef void (*globe_rows_fn)(void *arg, int ya, int yb);
typedef void (*globe_runner_t)(globe_rows_fn fn, void *arg);
void globe_set_runner(globe_runner_t runner);

/* Move the view by a drag of dx, dy pixels (finger right = globe follows the finger). */
void globe_pan(globe_view_t *v, float dx, float dy);

#ifdef __cplusplus
}
#endif
