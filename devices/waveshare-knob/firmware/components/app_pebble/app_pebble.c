/*
 * app_pebble - roll a rough rock until it is a perfect sphere. Turn to roll,
 * tap or swipe sideways for another stone, hold for a new rock, swipe down to
 * leave. A part-worn rock is kept between visits.
 */
#include <stdio.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "knob_app.h"
#include "knob_ui.h"
#include "nvs.h"
#include "rock.h"

#define TICKS 60

/* The rock and its picture live in PSRAM, only while the app is open. */
static rock_t *s_rock;
static uint16_t *s_px;
static lv_obj_t *s_canvas, *s_dial, *s_name, *s_hint;
static lv_timer_t *s_timer;
static bool s_dirty;

/* The clock is mixed in so rocks differ even with the radios (the RNG's noise source) off. */
static uint32_t new_seed(void) { return esp_random() ^ (uint32_t)esp_timer_get_time() * 2654435761u; }

static void labels(void)
{
    int pct = (int)(rock_roundness(s_rock) * 100);
    lv_label_set_text(s_name, rock_look_name(s_rock->look));
    if (pct >= 100) lv_label_set_text(s_hint, "perfect");
    else if (pct == 0) lv_label_set_text(s_hint, "");
    else lv_label_set_text_fmt(s_hint, "%d%%", pct);
    knob_ui_dial_light(s_dial, 0, (int)((uint64_t)s_rock->worn * TICKS / ROCK_FULL) - 1);
}

static void frame(lv_timer_t *t)
{
    bool moving = rock_animate(s_rock);
    if (!moving && !s_dirty) return;
    s_dirty = moving;           /* one more picture after it comes to rest */
    rock_draw(s_rock, s_px);
    lv_obj_invalidate(s_canvas);
}

static void save(void)
{
    rock_save_t *v = heap_caps_malloc(sizeof *v, MALLOC_CAP_SPIRAM);
    nvs_handle_t h;
    if (v && nvs_open("pebble", NVS_READWRITE, &h) == ESP_OK) {
        rock_save(s_rock, v);
        nvs_set_blob(h, "rock", v, sizeof *v);
        nvs_commit(h);
        nvs_close(h);
    }
    free(v);
}

static void load(void)
{
    rock_save_t *v = heap_caps_malloc(sizeof *v, MALLOC_CAP_SPIRAM);
    size_t n = sizeof *v;
    nvs_handle_t h;
    if (v && nvs_open("pebble", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, "rock", v, &n) == ESP_OK && n == sizeof *v) {
            /* Only a rock part-way worn comes back; otherwise you pick up a new one. */
            if (v->worn > 0 && v->worn < ROCK_FULL) rock_load(s_rock, v);
            else if (v->look < ROCK_LOOKS) s_rock->look = v->look;
        }
        nvs_close(h);
    }
    free(v);
}

static void enter(lv_obj_t *root)
{
    s_rock = heap_caps_calloc(1, sizeof *s_rock, MALLOC_CAP_SPIRAM);
    s_px = heap_caps_malloc(ROCK_W * ROCK_H * sizeof *s_px, MALLOC_CAP_SPIRAM);
    if (!s_rock || !s_px) {
        knob_ui_text(root, "Not enough memory", false, 0);
        return;
    }
    rock_init(s_rock, new_seed());
    load();

    s_canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(s_canvas, s_px, ROCK_W, ROCK_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_center(s_canvas);
    s_dial = knob_ui_dial(root, 360, TICKS, 5);          /* fills as the rock rounds */
    s_name = knob_ui_hint(root, "", -140);
    s_hint = knob_ui_hint(root, "", 138);

    rock_draw(s_rock, s_px);
    labels();
    s_dirty = false;
    s_timer = lv_timer_create(frame, 33, NULL);
}

static bool input(const knob_input_t *in)
{
    if (!s_timer) return false;
    switch (in->kind) {
    case KNOB_IN_ROTATE: {
        bool rough = s_rock->worn < ROCK_FULL;
        rock_turn(s_rock, in->delta);
        if (rough && s_rock->worn >= ROCK_FULL) knob_haptic_buzz();   /* done */
        else knob_haptic_click();
        break;
    }
    case KNOB_IN_TAP:
        s_rock->look = (s_rock->look + 1) % ROCK_LOOKS;
        knob_haptic_click();
        break;
    case KNOB_IN_SWIPE_LEFT:
    case KNOB_IN_SWIPE_RIGHT:
        s_rock->look = (s_rock->look + (in->kind == KNOB_IN_SWIPE_LEFT ? 1 : ROCK_LOOKS - 1)) % ROCK_LOOKS;
        knob_haptic_click();
        break;
    case KNOB_IN_LONG_PRESS:
        rock_new(s_rock, new_seed());
        knob_haptic_buzz();
        break;
    default:
        return false;            /* swipe down: launcher goes home */
    }
    s_dirty = true;
    labels();
    return true;
}

static void leave(void)
{
    if (s_timer) {
        save();
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
    /* The launcher deletes the screen after this; the canvas must let go first. */
    if (s_canvas) {
        lv_obj_delete(s_canvas);
        s_canvas = NULL;
    }
    free(s_px);
    free(s_rock);
    s_px = NULL;
    s_rock = NULL;
}

const knob_app_t app_pebble = {
    .id = "pebble",
    .name = "Pebble",
    .icon = LV_SYMBOL_LOOP,
    .accent_rgb = 0xB8A890,
    .enter = enter,
    .input = input,
    .leave = leave,
};
