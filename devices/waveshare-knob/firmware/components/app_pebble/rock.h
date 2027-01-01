/*
 * rock.h - the rock of Pebble: a lumpy random shape that rolls along the ground
 * and wears down into a perfect sphere, drawn into an RGB565 buffer. Plain C,
 * so test/test_rock.c and the screenshots run on a computer.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ROCK_FREQ   6            /* each edge of an icosahedron cut in six */
#define ROCK_VERTS  (10 * ROCK_FREQ * ROCK_FREQ + 2)
#define ROCK_FACES  (20 * ROCK_FREQ * ROCK_FREQ)
#define ROCK_W      264          /* picture size, px */
#define ROCK_H      264
#define ROCK_TURN   30           /* knob detents in one full turn; the rock turns with it */
#define ROCK_FULL   1000000u     /* `worn` of a perfect sphere */
#define ROCK_CHIPS  28
#define ROCK_NOISE  64           /* side of the noise volume the stones are cut from */

typedef enum {
    ROCK_MARBLE,
    ROCK_SANDSTONE,
    ROCK_OBSIDIAN,
    ROCK_DALMATIAN,
    ROCK_CATSEYE,
    ROCK_WIREFRAME,
    ROCK_LOOKS,
} rock_look_t;

typedef struct { float x, y, vx, vy, life; } rock_chip_t;
typedef struct { int16_t x0, y0, x1, y1; } rock_rect_t;  /* inclusive */

/* What is worth keeping between visits; the rest is rebuilt from the seed. */
typedef struct {
    uint32_t seed;
    uint32_t worn;
    uint8_t look;
    float m[9];                  /* how the rock is turned: object to screen */
    uint16_t r[ROCK_VERTS];      /* radius of each vertex, 1.0 = 20000 */
} rock_save_t;

typedef struct {
    /* mesh */
    float base[ROCK_VERTS][3];   /* the even sphere */
    float dir[ROCK_VERTS][3];    /* nudged differently for every rock */
    uint16_t face[ROCK_FACES][3];
    uint16_t near[ROCK_VERTS][6];
    uint8_t nnear[ROCK_VERTS];
    /* rock */
    uint32_t seed, rng;
    int look;
    uint32_t worn;               /* 0 .. ROCK_FULL */
    float r[ROCK_VERTS], r0[ROCK_VERTS];
    float m[9];
    int grain[3];                /* which piece of the stone this rock is cut from */
    /* motion */
    float pending;               /* radians still to roll */
    float travel;                /* px rolled, moves the gravel */
    float sway;                  /* radians rolled in all: steers the tumble */
    rock_chip_t chip[ROCK_CHIPS];
    /* drawing */
    float pos[ROCK_VERTS][3], nrm[ROCK_VERTS][3];
    uint8_t noise[ROCK_NOISE * ROCK_NOISE * ROCK_NOISE];
    rock_rect_t shown;           /* what the last picture drew on */
    uint16_t z[ROCK_W * ROCK_H];
} rock_t;

void rock_init(rock_t *k, uint32_t seed);               /* build mesh and noise, roll a rock */
void rock_new(rock_t *k, uint32_t seed);                /* a fresh rough rock, same look */
void rock_turn(rock_t *k, int detents);                 /* roll and wear */
bool rock_animate(rock_t *k, float frames);             /* move on by frames of 1/30 s; false when at rest */
/* Draw into a ROCK_W x ROCK_H picture that holds the last one drawn (or zeros).
 * step 2 shades one pixel in four, for when the rock is moving. Returns the part
 * of the picture that changed. */
rock_rect_t rock_draw(rock_t *k, uint16_t *px, int step);
float rock_roundness(const rock_t *k);                  /* 0 rough .. 1 sphere */
const char *rock_look_name(int look);
int rock_turns(int look);                               /* full knob turns from rough to sphere */
void rock_save(const rock_t *k, rock_save_t *s);
bool rock_load(rock_t *k, const rock_save_t *s);        /* after rock_init() */
