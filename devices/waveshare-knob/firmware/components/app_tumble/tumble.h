/*
 * tumble.h - the rules of Tumble: small clusters of pebbles drop into a well,
 * and a full row clears. Plain C, so test/test_tumble.c runs on a computer.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define TUMBLE_W 8
#define TUMBLE_H 14
#define TUMBLE_CELLS 4   /* most pebbles in a cluster */
#define TUMBLE_KINDS 7

typedef struct { int8_t x, y; } tumble_pt_t;

/* Clusters of two to four pebbles. */
static const struct { uint8_t n; tumble_pt_t at[TUMBLE_CELLS]; } TUMBLE_SHAPES[TUMBLE_KINDS] = {
    {2, {{0, 0}, {1, 0}}},                      /* pair */
    {3, {{0, 0}, {1, 0}, {2, 0}}},              /* reed */
    {3, {{0, 0}, {0, 1}, {1, 1}}},              /* elbow */
    {3, {{0, 0}, {1, 1}, {2, 2}}},              /* stair */
    {4, {{0, 0}, {2, 0}, {1, 1}, {1, 0}}},      /* anvil */
    {3, {{0, 0}, {2, 0}, {1, 1}}},              /* wing */
    {4, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}},      /* slab */
};

typedef struct {
    uint8_t well[TUMBLE_H][TUMBLE_W];   /* 0 empty, else kind + 1 */
    tumble_pt_t at[TUMBLE_CELLS];       /* the falling cluster, relative to x, y */
    uint8_t n, kind, next;
    int8_t x, y;
    uint32_t score, rows, seed;
    bool over;
} tumble_t;

static inline bool tumble_fits(const tumble_t *g, const tumble_pt_t *at, int x, int y)
{
    for (int i = 0; i < g->n; i++) {
        int cx = x + at[i].x, cy = y + at[i].y;
        if (cx < 0 || cx >= TUMBLE_W || cy < 0 || cy >= TUMBLE_H || g->well[cy][cx]) return false;
    }
    return true;
}

static inline uint8_t tumble_roll(tumble_t *g)
{
    g->seed = g->seed * 1103515245u + 12345u;
    return (uint8_t)((g->seed >> 16) % TUMBLE_KINDS);
}

static inline void tumble_spawn(tumble_t *g)
{
    g->kind = g->next;
    g->next = tumble_roll(g);
    g->n = TUMBLE_SHAPES[g->kind].n;
    memcpy(g->at, TUMBLE_SHAPES[g->kind].at, sizeof g->at);
    g->x = TUMBLE_W / 2 - 1;
    g->y = 0;
    if (!tumble_fits(g, g->at, g->x, g->y)) g->over = true;
}

static inline void tumble_start(tumble_t *g, uint32_t seed)
{
    memset(g, 0, sizeof *g);
    g->seed = seed;
    g->next = tumble_roll(g);
    tumble_spawn(g);
}

static inline bool tumble_move(tumble_t *g, int dx)
{
    if (g->over || !tumble_fits(g, g->at, g->x + dx, g->y)) return false;
    g->x += (int8_t)dx;
    return true;
}

/* Quarter turn, dir 1 clockwise or -1; nudges away from a wall if needed. */
static inline bool tumble_turn(tumble_t *g, int dir)
{
    if (g->over) return false;
    tumble_pt_t r[TUMBLE_CELLS] = {0};
    int minx = 127, miny = 127;
    for (int i = 0; i < g->n; i++) {
        r[i].x = (int8_t)(-dir * g->at[i].y);
        r[i].y = (int8_t)(dir * g->at[i].x);
        if (r[i].x < minx) minx = r[i].x;
        if (r[i].y < miny) miny = r[i].y;
    }
    for (int i = 0; i < g->n; i++) { r[i].x -= (int8_t)minx; r[i].y -= (int8_t)miny; }
    static const int8_t nudge[] = {0, -1, 1, -2};
    for (int k = 0; k < 4; k++) {
        if (tumble_fits(g, r, g->x + nudge[k], g->y)) {
            g->x += nudge[k];
            memcpy(g->at, r, sizeof r);
            return true;
        }
    }
    return false;
}

static inline void tumble_land(tumble_t *g)
{
    for (int i = 0; i < g->n; i++) g->well[g->y + g->at[i].y][g->x + g->at[i].x] = (uint8_t)(g->kind + 1);
    int cleared = 0;
    for (int y = TUMBLE_H - 1; y >= 0; y--) {
        bool full = true;
        for (int x = 0; x < TUMBLE_W; x++) full = full && g->well[y][x];
        if (!full) continue;
        memmove(g->well[1], g->well[0], (size_t)y * TUMBLE_W);
        memset(g->well[0], 0, TUMBLE_W);
        cleared++;
        y++;   /* look at this row again */
    }
    g->rows += (uint32_t)cleared;
    g->score += (uint32_t)(cleared * cleared * 10) + 1;
    tumble_spawn(g);
}

/* One step down. Returns true if the cluster landed. */
static inline bool tumble_step(tumble_t *g)
{
    if (g->over) return false;
    if (tumble_fits(g, g->at, g->x, g->y + 1)) { g->y++; return false; }
    tumble_land(g);
    return true;
}

static inline void tumble_drop(tumble_t *g)
{
    while (!g->over && !tumble_step(g)) {}
}

/* Milliseconds per step: a little faster every four rows. */
static inline uint32_t tumble_pace(const tumble_t *g)
{
    uint32_t faster = g->rows / 4 * 60;
    return faster > 520 ? 180 : 700 - faster;
}
