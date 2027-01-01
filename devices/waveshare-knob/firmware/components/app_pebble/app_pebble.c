/*
 * app_pebble - roll a rough rock until it is a perfect sphere. Turn to roll,
 * tap or swipe sideways for another stone, hold for a new rock, swipe down to
 * leave. A part-worn rock is kept between visits.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
static bool s_dirty;          /* needs a picture */
static bool s_coarse;         /* the one showing was drawn at half detail */
static int64_t s_last_us, s_moved_us;
static uint32_t s_n[2], s_us[2];   /* pictures drawn and time spent: full, half */
static int s_lit;

/* Draw, and tell the screen about only the part that changed. */
static void picture(int step)
{
    int64_t t0 = esp_timer_get_time();
    rock_rect_t r = rock_draw(s_rock, s_px, step);
    s_n[step - 1]++;
    s_us[step - 1] += (uint32_t)(esp_timer_get_time() - t0);
    s_coarse = step > 1 && s_rock->look != ROCK_WIREFRAME;
    lv_area_t at;
    lv_obj_get_coords(s_canvas, &at);
    lv_area_t a = {at.x1 + r.x0, at.y1 + r.y0, at.x1 + r.x1, at.y1 + r.y1};
    lv_obj_invalidate_area(s_canvas, &a);
}

/* The clock is mixed in so rocks differ even with the radios (the RNG's noise source) off. */
static uint32_t new_seed(void) { return esp_random() ^ (uint32_t)esp_timer_get_time() * 2654435761u; }

static void labels(void)
{
    int pct = (int)(rock_roundness(s_rock) * 100);
    if (strcmp(lv_label_get_text(s_name), rock_look_name(s_rock->look)))
        lv_label_set_text(s_name, rock_look_name(s_rock->look));
    if (pct >= 100) lv_label_set_text(s_hint, "perfect");
    else if (pct == 0) lv_label_set_text(s_hint, "");
    else lv_label_set_text_fmt(s_hint, "%d%%", pct);
    int lit = (int)((uint64_t)s_rock->worn * TICKS / ROCK_FULL);
    if (lit != s_lit) {          /* relighting redraws the whole screen, so only when it changes */
        s_lit = lit;
        knob_ui_dial_light(s_dial, 0, lit - 1);
    }
}

static void frame(lv_timer_t *t)
{
    int64_t now = esp_timer_get_time();
    float frames = (now - s_last_us) / 33000.0f;
    s_last_us = now;
    if (rock_animate(s_rock, frames > 3 ? 3 : frames)) {
        s_moved_us = now;
        picture(2);                                  /* half detail while it moves: much faster */
    } else if (s_dirty || (s_coarse && now - s_moved_us > 150000)) {
        picture(1);                                  /* sharp once it has settled */
    }
    s_dirty = false;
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
    s_px = heap_caps_calloc(ROCK_W * ROCK_H, sizeof *s_px, MALLOC_CAP_SPIRAM);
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

    s_lit = -1;
    memset(s_n, 0, sizeof s_n);
    memset(s_us, 0, sizeof s_us);
    lv_obj_update_layout(s_canvas);
    picture(1);
    labels();
    s_dirty = false;
    s_last_us = esp_timer_get_time();
    s_timer = lv_timer_create(frame, 16, NULL);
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
        /* shown on knob.local, to see how fast it really draws */
        char note[96];
        snprintf(note, sizeof note, "Pebble drawing: full %u ms, moving %u ms",
                 (unsigned)(s_n[0] ? s_us[0] / s_n[0] / 1000 : 0), (unsigned)(s_n[1] ? s_us[1] / s_n[1] / 1000 : 0));
        knob_note_set(note);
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
