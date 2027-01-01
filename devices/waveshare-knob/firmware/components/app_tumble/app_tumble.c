/*
 * app_tumble - a falling-pebble puzzle for the knob. Turn to move, tap to
 * rotate, swipe down to drop, hold to leave. The well is one object that draws
 * itself, so it costs next to no memory.
 */
#include <stdio.h>
#include "esp_random.h"
#include "knob_app.h"
#include "knob_ui.h"
#include "nvs.h"
#include "tumble.h"

#define ACCENT 0x2EC4B6
#define CELL   18

static const uint32_t COLORS[TUMBLE_KINDS] = {0x2EC4B6, 0xFF9F1C, 0xE71D73, 0x8AC926, 0x9B5DE5, 0xF4E285, 0x5C9EAD};

static tumble_t s_game;
static lv_obj_t *s_well, *s_msg, *s_score;
static lv_timer_t *s_timer;
static uint32_t s_best;

static void pebble(lv_layer_t *layer, const lv_area_t *o, int x, int y, int kind)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(COLORS[kind]);
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = {o->x1 + x * CELL + 1, o->y1 + y * CELL + 1,
                   o->x1 + x * CELL + CELL - 2, o->y1 + y * CELL + CELL - 2};
    lv_draw_rect(layer, &d, &a);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(s_well, &o);
    for (int y = 0; y < TUMBLE_H; y++)
        for (int x = 0; x < TUMBLE_W; x++)
            if (s_game.well[y][x]) pebble(layer, &o, x, y, s_game.well[y][x] - 1);
    if (!s_game.over)
        for (int i = 0; i < s_game.n; i++)
            pebble(layer, &o, s_game.x + s_game.at[i].x, s_game.y + s_game.at[i].y, s_game.kind);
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
    if (s_game.over) {
        save_best();
        lv_label_set_text_fmt(s_msg, "Game over\nbest %u\ntap to play", (unsigned)s_best);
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
    lv_obj_set_style_bg_color(s_well, lv_color_hex(0x10151c), 0);
    lv_obj_set_style_bg_opa(s_well, LV_OPA_COVER, 0);
    lv_obj_set_style_outline_width(s_well, 2, 0);
    lv_obj_set_style_outline_color(s_well, lv_color_hex(0x2a3542), 0);
    lv_obj_add_event_cb(s_well, draw, LV_EVENT_DRAW_MAIN_END, NULL);

    s_score = knob_ui_text(root, "", false, -148);
    s_msg = knob_ui_text(root, "", false, 0);
    lv_obj_set_style_text_align(s_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(s_msg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_msg, LV_OPA_80, 0);
    lv_obj_set_style_pad_all(s_msg, 10, 0);

    tumble_start(&s_game, esp_random());
    s_timer = lv_timer_create(fall, tumble_pace(&s_game), NULL);
    refresh();
}

static bool input(const knob_input_t *in)
{
    switch (in->kind) {
    case KNOB_IN_ROTATE: {
        int dir = in->delta > 0 ? 1 : -1;
        for (int i = 0; i < in->delta * dir; i++) {
            if (tumble_move(&s_game, dir)) knob_haptic_click();
        }
        break;
    }
    case KNOB_IN_TAP:
        if (s_game.over) tumble_start(&s_game, esp_random());
        else tumble_turn(&s_game);
        knob_haptic_click();
        break;
    case KNOB_IN_SWIPE_DOWN:
        if (s_game.over) return false;   /* home */
        tumble_drop(&s_game);
        knob_haptic_click();
        break;
    default:
        return false;                    /* long press: launcher goes home */
    }
    refresh();
    return true;
}

static void leave(void)
{
    save_best();
    lv_timer_delete(s_timer);
    s_timer = NULL;
}

const knob_app_t app_tumble = {
    .id = "tumble",
    .name = "Tumble",
    .icon = LV_SYMBOL_SHUFFLE,
    .accent_rgb = ACCENT,
    .enter = enter,
    .input = input,
    .leave = leave,
};
