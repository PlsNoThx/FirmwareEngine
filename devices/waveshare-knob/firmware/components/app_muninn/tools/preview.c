/* Desktop preview of the knob globe: renders a few views to PPM files.
   cc -O2 -I. tools/preview.c globe.c world_data.c font_data.c -lm -o /tmp/globe_preview && /tmp/globe_preview /tmp/out data/relief.bin */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "globe.h"

static void save(const char *path, const uint16_t *fb)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6 %d %d 255\n", GLOBE_W, GLOBE_H);
    for (int i = 0; i < GLOBE_W * GLOBE_H; i++) {
        int dx = i % GLOBE_W - 180, dy = i / GLOBE_W - 180;
        unsigned char px[3] = {40, 40, 40};
        if (dx * dx + dy * dy <= 180 * 180) {   /* the round screen */
            uint16_t c = fb[i];
            px[0] = (unsigned char)((c >> 11) << 3); px[1] = (unsigned char)(((c >> 5) & 63) << 2); px[2] = (unsigned char)((c & 31) << 3);
        }
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    static uint16_t fb[GLOBE_W * GLOBE_H];
    static globe_pin_t pins[2000];
    int n = 0;
    struct { float lat, lng, spread; int count; } towns[] = {
        {36.16f, -86.78f, 0.08f, 400}, {27.77f, -82.64f, 0.1f, 500}, {40.73f, -73.99f, 0.05f, 200},
        {51.51f, -0.12f, 0.06f, 150}, {41.39f, 2.17f, 0.04f, 120}, {35.68f, 139.76f, 0.07f, 90}, {45.52f, -122.68f, 0.05f, 80},
    };
    srand(7);
    for (unsigned t = 0; t < sizeof towns / sizeof towns[0]; t++)
        for (int i = 0; i < towns[t].count && n < 2000; i++) {
            float a = (rand() / (float)RAND_MAX - 0.5f) * 2, b = (rand() / (float)RAND_MAX - 0.5f) * 2;
            pins[n].lat = towns[t].lat + a * towns[t].spread;
            pins[n].lng = towns[t].lng + b * towns[t].spread * 1.3f;
            pins[n].fav = rand() % 3 != 0;
            n++;
        }
    static uint8_t relief[1024 * 1024];
    FILE *rf = fopen(argc > 2 ? argv[2] : "data/relief.bin", "rb");
    if (rf && fread(relief, 1, sizeof relief, rf) == sizeof relief) globe_set_relief(relief);
    if (rf) fclose(rf);
    /* clouds: a raw 512 x 256 mask, if one is given (tools/cloud_mask.py makes one from /api/clouds) */
    static uint8_t clouds[512 * 256];
    FILE *cf = argc > 3 ? fopen(argv[3], "rb") : NULL;
    if (cf && fread(clouds, 1, sizeof clouds, cf) == sizeof clouds) globe_set_clouds(clouds, 512, 256);
    if (cf) fclose(cf);
    globe_scene_t s = {pins, n, 5, true, 0, 0, false};
    globe_subsolar(1765204320 /* 2025-12-08 14:32 UTC */, &s.sun_lat, &s.sun_lng);
    struct { const char *name; globe_view_t v; } views[] = {
        {"planet", {20, -75, 0.94f}}, {"atlantic", {35, -30, 1.8f}}, {"usa", {36, -90, 3.2f}},
        {"florida", {28, -82.5, 5.5f}}, {"stpete", {27.77, -82.64, 9.5f}}, {"europe", {48, 8, 3.6f}}, {"deep", {36.16, -86.78, 13.0f}},
    };
    globe_hits_t hits;
    for (unsigned i = 0; i < sizeof views / sizeof views[0]; i++) {
        clock_t c0 = clock();
        int reps = 5;
        for (int r = 0; r < reps; r++) globe_render(fb, &views[i].v, &s, &hits);
        double ms = (double)(clock() - c0) * 1000 / CLOCKS_PER_SEC / reps;
        char path[256];
        snprintf(path, sizeof path, "%s/%s.ppm", dir, views[i].name);
        save(path, fb);
        printf("%-9s zoom %.1f  %.2f ms  %d coins\n", views[i].name, views[i].v.zoom, ms, hits.n);
    }
    return 0;
}
