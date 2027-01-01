/* Pebble's rock, checked on a computer:
 *   cc -O2 -Wall -I../components/app_pebble test_rock.c ../components/app_pebble/rock.c -lm -o /tmp/test_rock && /tmp/test_rock */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rock.h"

static void spread(const rock_t *k, float *lo, float *hi)
{
    *lo = 1e9f; *hi = -1e9f;
    for (int i = 0; i < ROCK_VERTS; i++) {
        if (k->r[i] < *lo) *lo = k->r[i];
        if (k->r[i] > *hi) *hi = k->r[i];
    }
}

int main(void)
{
    rock_t *k = calloc(1, sizeof *k), *l = calloc(1, sizeof *l);
    uint16_t *px = malloc(ROCK_W * ROCK_H * sizeof *px);
    float lo, hi;
    for (uint32_t seed = 1; seed <= 20; seed++) {
        rock_init(k, seed * 7919);
        spread(k, &lo, &hi);
        assert(lo >= 0.999f && hi > 2.34f && hi < 2.81f);     /* rough to start */
        float before = hi;
        k->look = seed % ROCK_LOOKS;
        int clicks = 0;
        float last = rock_roundness(k), bumps = hi - 1;
        while (rock_roundness(k) < 1) {
            bumps = hi - 1;                                  /* as it was one click ago */
            rock_turn(k, seed & 1 ? 1 : -1);
            rock_animate(k, 1);
            if (clicks % 50 == 0) rock_draw(k, px, 1 + clicks / 50 % 2);
            spread(k, &lo, &hi);
            assert(lo >= 0.999f && hi <= before + 1e-5f);    /* only ever wears away */
            assert(rock_roundness(k) >= last);
            last = rock_roundness(k);
            before = hi;
            assert(++clicks < 40 * ROCK_TURN);                  /* it does finish */
        }
        assert(clicks > 5 * ROCK_TURN);                      /* and takes some rolling */
        assert(bumps < 0.08f);                               /* no leap to a sphere at the end */
        printf("seed %2u: %-9s %4d clicks (%.1f turns)\n", (unsigned)seed, rock_look_name(k->look), clicks,
               clicks / (float)ROCK_TURN);
        assert(fabsf(hi - 1) < 1e-4f && fabsf(lo - 1) < 1e-4f);   /* a perfect sphere */
        assert(rock_roundness(k) == 1);
    }
    rock_new(k, 3);                                          /* the ground moves against the roll */
    rock_turn(k, 1);
    rock_animate(k, 1);
    assert(k->travel < 0);
    for (int look = 0; look < ROCK_LOOKS; look++) { k->look = look; rock_draw(k, px, 1); rock_draw(k, px, 2); }

    /* Wiping only what changed must give the same picture as starting clean. */
    uint16_t *clean = calloc(ROCK_W * ROCK_H, sizeof *clean);
    memset(px, 0, ROCK_W * ROCK_H * sizeof *px);
    rock_new(k, 99);
    memset(&k->shown, 0, sizeof k->shown);
    for (int i = 0; i < 60; i++) {
        rock_turn(k, 1);
        rock_animate(k, 1);
        rock_draw(k, px, 1 + i % 2);
        memset(clean, 0, ROCK_W * ROCK_H * sizeof *clean);
        rock_draw(k, clean, 1 + i % 2);
        assert(!memcmp(px, clean, ROCK_W * ROCK_H * sizeof *px));
    }

    rock_new(k, 5);
    for (int i = 0; i < 90; i++) { rock_turn(k, 1); rock_animate(k, 1); }
    rock_save_t s;
    rock_save(k, &s);
    rock_init(l, 1);
    assert(rock_load(l, &s) && l->worn == k->worn);
    for (int i = 0; i < ROCK_VERTS; i++) assert(fabsf(l->r[i] - k->r[i]) < 1e-4f);
    puts("rock: all good");
    return 0;
}
