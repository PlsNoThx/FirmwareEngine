/*
 * globe.h - the knob's own globe: an orthographic Earth drawn into an RGB565
 * framebuffer, in Muninn's chart colours.
 *
 * Plain C with no LVGL or ESP-IDF calls, so it also builds on a desktop for
 * previews (tools/preview.c). Land and lakes are Natural Earth (public
 * domain), baked into world_data.c by tools/bake_world.py; 1:110m for the whole
 * planet, 1:50m from zoom 2.5. The pins are Muninn's own open-data points
 * (place_display), never Google coordinates.
 *
 * Zoom follows MapLibre's numbers (a 512 px world at zoom 0), so the knob
 * and the phone agree on what "zoom 9" means.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GLOBE_W 360
#define GLOBE_H 360
#define GLOBE_MIN_ZOOM 0.9f
#define GLOBE_MAX_ZOOM 16.0f

typedef struct {
    const int16_t *pts;      /* lat, lng pairs, 180 steps per degree */
    const uint32_t *rings;   /* ring i is pts[rings[i] .. rings[i+1]) (in points) */
    const uint32_t *polys;   /* polygon j is rings[polys[j] .. polys[j+1]): outer ring, then holes */
    const int16_t *bbox;     /* per polygon: lat min, lat max, lng min, lng max (same steps) */
    uint32_t npolys;
} globe_layer_t;

typedef struct {
    const int16_t *pts;      /* lat, lng, size (1..3) */
    uint32_t n;
} globe_cities_t;

extern const globe_layer_t globe_land110, globe_land50, globe_lakes110, globe_lakes50;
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
} globe_scene_t;

/* Globe radius in pixels at a zoom. */
float globe_radius(float zoom);

/* Draw the whole frame. hits may be NULL. */
void globe_render(uint16_t *fb, const globe_view_t *v, const globe_scene_t *s, globe_hits_t *hits);

/* Where the sun is overhead at a Unix time (seconds, UTC). */
void globe_subsolar(int64_t unix_seconds, float *lat, float *lng);

/* Move the view by a drag of dx, dy pixels (finger right = globe follows the finger). */
void globe_pan(globe_view_t *v, float dx, float dy);

#ifdef __cplusplus
}
#endif
