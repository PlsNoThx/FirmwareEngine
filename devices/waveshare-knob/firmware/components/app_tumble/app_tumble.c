/*
 * app_tumble - a falling-block puzzle for the knob. Turn the knob to move, tap
 * to rotate, hold a finger on the screen to drop faster, swipe down to leave. The well is one object that
 * draws itself, so it costs next to no memory.
 */
#include <math.h>
#include <stdio.h>
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "knob_app.h"
#include "knob_ui.h"
#include "nvs.h"
#include "tumble.h"

#define ACCENT 0xFFFFFF
#define CELL   18

static tumble_t s_game;
static lv_obj_t *s_well, *s_msg, *s_score, *s_hi, *s_next;
#define NEXT_CELL 16
#define SIDE_X    126   /* centre of the space either side of the well */
static lv_timer_t *s_timer, *s_hold;
#define HOLD_MS 250          /* a finger down this long is a hold, not a tap */
#define FAST_MS 50           /* per step while held */
static uint32_t s_hold_score; /* at touch down: a landing changes it */
static bool s_held;          /* this touch dropped something: not a tap */
static uint32_t s_best;

/* The fallen blocks are windows onto one big picture: long barcode shards
 * fanning up from below the well, like the favicon. Falling blocks are wire. */
#define ART_W (TUMBLE_W * CELL)
#define ART_H (TUMBLE_H * CELL)
static uint16_t *s_art;                                 /* PSRAM */
static lv_image_dsc_t s_cell[TUMBLE_H][TUMBLE_W];

static void make_art(void)
{
    /* bar and gap widths, like a printed barcode: 1 is ink */
    static const char BARS[] = "111000101111001000110101111100100111001010001111101100001011";
    static const float edge[] = {-0.72f, -0.47f, -0.27f, -0.08f, 0.10f, 0.25f, 0.45f, 0.72f};   /* radians from upright */
    static const float tilt[] = {1.57f, 0.55f, 0.0f, 1.05f, 1.57f, -0.6f, 0.25f, -1.1f, 1.3f};  /* bar direction */
    for (int y = 0; y < ART_H; y++) {
        for (int x = 0; x < ART_W; x++) {
            float dx = x - ART_W * 0.46f, dy = ART_H + 40 - y;
            float a = atan2f(dx, dy), r = sqrtf(dx * dx + dy * dy);
            int k = 0;
            while (k < 8 && a > edge[k]) k++;
            float seam = 9;
            for (int i = 0; i < 8; i++) seam = fminf(seam, fabsf(a - edge[i]) * r);
            bool ink;
            if (seam < 1.5f) ink = false;                /* white edge of a shard */
            else if (seam < 3.5f) ink = true;            /* its shadow */
            else {
                float t = tilt[k] + edge[k < 8 ? k : 7];
                int u = (int)floorf((x * cosf(t) + y * sinf(t)) / 2.0f);
                int len = (int)sizeof BARS - 1;
                ink = BARS[((u + k * 17) % len + len) % len] == '1';
            }
            s_art[y * ART_W + x] = ink ? 0x0000 : 0xFFFF;
        }
    }
    for (int y = 0; y < TUMBLE_H; y++)
        for (int x = 0; x < TUMBLE_W; x++)
            s_cell[y][x] = (lv_image_dsc_t){
                .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                           .w = CELL, .h = CELL, .stride = ART_W * 2},
                .data_size = ART_W * 2 * CELL,
                .data = (const uint8_t *)(s_art + y * CELL * ART_W + x * CELL),
            };
}

static void line(lv_layer_t *layer, int x1, int y1, int x2, int y2)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_white();
    lv_area_t a = {x1, y1, x2, y2};
    lv_draw_rect(layer, &d, &a);
}

static bool filled(int x, int y)
{
    return x >= 0 && x < TUMBLE_W && y >= 0 && y < TUMBLE_H && s_game.well[y][x];
}

static void draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(s_well, &o);
    for (int y = 0; y < TUMBLE_H; y++) {
        for (int x = 0; x < TUMBLE_W; x++) {
            if (!filled(x, y)) continue;
            lv_area_t a = {o.x1 + x * CELL, o.y1 + y * CELL, o.x1 + x * CELL + CELL - 1, o.y1 + y * CELL + CELL - 1};
            lv_draw_image_dsc_t d;
            lv_draw_image_dsc_init(&d);
            d.src = &s_cell[y][x];
            lv_draw_image(layer, &d, &a);
            /* a rim only around the whole pile, none between blocks */
            if (!filled(x - 1, y)) line(layer, a.x1, a.y1, a.x1, a.y2);
            if (!filled(x + 1, y)) line(layer, a.x2, a.y1, a.x2, a.y2);
            if (!filled(x, y - 1)) line(layer, a.x1, a.y1, a.x2, a.y1);
            if (!filled(x, y + 1)) line(layer, a.x1, a.y2, a.x2, a.y2);
        }
    }
    if (s_game.over) return;
    /* the shadow lines: in each of the piece's columns, from under it all the
     * way down to the pile, or the floor */
    for (int i = 0; i < s_game.n; i++) {
        int cx = s_game.x + s_game.at[i].x, cy = s_game.y + s_game.at[i].y;
        bool lowest = true;   /* one line per column */
        for (int j = 0; j < s_game.n; j++)
            if (s_game.at[j].x == s_game.at[i].x && s_game.at[j].y > s_game.at[i].y) lowest = false;
        if (!lowest) continue;
        int floor = cy + 1;
        while (floor < TUMBLE_H && !s_game.well[floor][cx]) floor++;
        int px = o.x1 + cx * CELL + CELL / 2, end = o.y1 + floor * CELL - 1;
        for (int y = o.y1 + (cy + 1) * CELL + 2; y <= end; y += 7)
            line(layer, px, y, px, y + 3 < end ? y + 3 : end);
    }
    for (int i = 0; i < s_game.n; i++) {
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_opa = LV_OPA_TRANSP;
        d.border_color = lv_color_white();
        d.border_width = 2;
        int x = o.x1 + (s_game.x + s_game.at[i].x) * CELL, y = o.y1 + (s_game.y + s_game.at[i].y) * CELL;
        lv_area_t a = {x + 1, y + 1, x + CELL - 2, y + CELL - 2};
        lv_draw_rect(layer, &d, &a);
    }
}

static void draw_next(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(s_next, &o);
    const tumble_pt_t *at = TUMBLE_SHAPES[s_game.next].at;
    int n = TUMBLE_SHAPES[s_game.next].n, w = 0, h = 0;
    for (int i = 0; i < n; i++) {
        if (at[i].x + 1 > w) w = at[i].x + 1;
        if (at[i].y + 1 > h) h = at[i].y + 1;
    }
    int x0 = o.x1 + (lv_area_get_width(&o) - w * NEXT_CELL) / 2;
    int y0 = o.y1 + (lv_area_get_height(&o) - h * NEXT_CELL) / 2;
    for (int i = 0; i < n; i++) {
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_opa = LV_OPA_TRANSP;
        d.border_color = lv_color_white();
        d.border_width = 2;
        int x = x0 + at[i].x * NEXT_CELL, y = y0 + at[i].y * NEXT_CELL;
        lv_area_t a = {x + 1, y + 1, x + NEXT_CELL - 2, y + NEXT_CELL - 2};
        lv_draw_rect(layer, &d, &a);
    }
}

/* A small grey heading over a side panel. */
static void side_label(lv_obj_t *root, const char *text, int x, int y)
{
    lv_obj_t *l = knob_ui_text(root, text, false, y);
    lv_obj_set_style_text_color(l, lv_color_hex(0x909090), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, x, y);
}

static void save_best(void)
{
    if (s_game.score <= s_best) return;
    s_best = s_game.score;
    nvs_handle_t h;
    if (nvs_open("tumble", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, "best", s_best);
    nvs_commit(h);
    nvs_close(h);
}

static void refresh(void)
{
    lv_label_set_text_fmt(s_score, "%u", (unsigned)s_game.score);
    lv_label_set_text_fmt(s_hi, "%u", (unsigned)(s_game.score > s_best ? s_game.score : s_best));
    lv_obj_invalidate(s_next);
    if (s_game.over) {
        save_best();
        lv_label_set_text_fmt(s_msg, "Game over\ntap to play");
        lv_obj_remove_flag(s_msg, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_msg, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_invalidate(s_well);
}

static void fall(lv_timer_t *t)
{
    if (s_game.over) return;
    knob_activity();   /* keep the screen on while playing */
    if (tumble_step(&s_game) && s_game.over) knob_haptic_buzz();
    lv_timer_set_period(s_timer, tumble_pace(&s_game));
    refresh();
}

/* Holding hurries the falling piece only: after it lands, touch again. */
static void hurry(lv_timer_t *t)
{
    uint32_t ms = knob_touch_held_ms();
    if (!ms) return;
    if (ms < HOLD_MS) {
        s_hold_score = s_game.score;
        s_held = false;
        return;
    }
    s_held = true;
    if (s_game.over || s_game.score != s_hold_score) return;
    knob_activity();
    if (tumble_step(&s_game)) {
        if (s_game.over) knob_haptic_buzz();
        else knob_haptic_click();
        lv_timer_reset(s_timer);   /* a full step before the next one moves */
    }
    refresh();
}

static void enter(lv_obj_t *root)
{
    s_best = 0;
    nvs_handle_t h;
    if (nvs_open("tumble", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, "best", &s_best);
        nvs_close(h);
    }
    s_well = lv_obj_create(root);
    lv_obj_remove_style_all(s_well);
    lv_obj_remove_flag(s_well, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_well, TUMBLE_W * CELL, TUMBLE_H * CELL);
    lv_obj_center(s_well);
    lv_obj_set_style_bg_color(s_well, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_well, LV_OPA_COVER, 0);
    lv_obj_set_style_outline_width(s_well, 2, 0);
    lv_obj_set_style_outline_color(s_well, lv_color_hex(0x606060), 0);
    lv_obj_add_event_cb(s_well, draw, LV_EVENT_DRAW_MAIN_END, NULL);

    s_score = knob_ui_text(root, "", false, -148);
    side_label(root, "hi", -SIDE_X, -28);
    s_hi = knob_ui_text(root, "", false, 0);
    lv_obj_align(s_hi, LV_ALIGN_CENTER, -SIDE_X, 4);
    side_label(root, "next", SIDE_X, -28);
    s_next = lv_obj_create(root);
    lv_obj_remove_style_all(s_next);
    lv_obj_set_size(s_next, 3 * NEXT_CELL, 3 * NEXT_CELL);
    lv_obj_align(s_next, LV_ALIGN_CENTER, SIDE_X, 18);
    lv_obj_add_event_cb(s_next, draw_next, LV_EVENT_DRAW_MAIN_END, NULL);
    s_msg = knob_ui_text(root, "", false, 0);
    lv_obj_set_style_text_align(s_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(s_msg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_msg, LV_OPA_80, 0);
    lv_obj_set_style_pad_all(s_msg, 10, 0);

    if (!s_art) s_art = heap_caps_malloc(ART_W * ART_H * 2, MALLOC_CAP_SPIRAM);
    if (!s_art) {
        knob_ui_hint(root, "Not enough memory", 0);
        return;
    }
    make_art();
    tumble_start(&s_game, esp_random());
    s_timer = lv_timer_create(fall, tumble_pace(&s_game), NULL);
    s_held = false;
    s_hold = lv_timer_create(hurry, FAST_MS, NULL);
    refresh();
}

static bool input(const knob_input_t *in)
{
    if (!s_timer) return false;
    switch (in->kind) {
    case KNOB_IN_ROTATE: {
        int dir = in->delta > 0 ? 1 : -1;
        for (int i = 0; i < in->delta * dir; i++) {
            if (tumble_move(&s_game, dir)) knob_haptic_click();
        }
        break;
    }
    case KNOB_IN_TAP:
        if (s_held) {           /* the end of a short hold */
            s_held = false;
            return true;
        }
        if (s_game.over) tumble_start(&s_game, esp_random());
        else tumble_turn(&s_game, 1);
        knob_haptic_click();
        break;
    case KNOB_IN_LONG_PRESS:
        s_held = false;
        return true;                     /* holding is for dropping */
    default:
        return false;                    /* swipe down: launcher goes home */
    }
    refresh();
    return true;
}

static void leave(void)
{
    if (!s_timer) return;
    save_best();
    lv_timer_delete(s_timer);
    lv_timer_delete(s_hold);
    s_timer = s_hold = NULL;
}

const knob_app_t app_tumble = {
    .id = "tumble",
    .name = "Tumble",
    .icon = LV_SYMBOL_SHUFFLE,
    .needs = 0,
    .accent_rgb = ACCENT,
    .enter = enter,
    .input = input,
    .leave = leave,
};
