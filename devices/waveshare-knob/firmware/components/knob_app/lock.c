/*
 * lock.c - combination lock shown once at boot.
 *
 * Works like a padlock dial: numbers 0-39 round the edge, a marker at the top.
 * Turn to the first number, reverse direction (that enters it), turn to the
 * second, reverse again, turn to the third and stop (or tap). A tap enters the
 * number under the marker at any point. Turning clockwise moves the dial
 * clockwise, so the numbers under the marker count down, as on a real lock.
 *
 * The same dial sets a new combination from Settings (enter it twice).
 *
 * This keeps casual hands out; it is not security. Anyone with a USB cable
 * can reflash the knob or read its flash.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"

#include "knob_internal.h"

static const char *TAG = "knob_lock";

#define NUMS          40
#define DEG_PER_NUM   (360 / NUMS)
#define COMBO_LEN     3
#define FINAL_PAUSE_MS 1500
#define MAX_TRIES     5
#define COOLDOWN_MS   30000
#define ACCENT        0xF5D76E

typedef enum { MODE_UNLOCK, MODE_SET_FIRST, MODE_SET_CONFIRM } lock_mode_t;

static struct {
    bool active;
    lock_mode_t mode;
    lv_obj_t *overlay, *scale, *num, *slots, *hint, *center;
    int pos;                    /* unbounded dial position; number = pos mod 40 */
    int32_t shown_x10;          /* animated rotation, tenths of a degree */
    int dir;                    /* last turn direction: +1, -1, 0 */
    int moved;                  /* detents since the last entry */
    int64_t last_turn_ms;
    uint8_t entered[COMBO_LEN];
    int n_entered;
    uint8_t first_try[COMBO_LEN];   /* set mode: the first of the two entries */
    int wrong;
    int64_t cooldown_until_ms;
} L;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static int current_number(void) { return ((L.pos % NUMS) + NUMS) % NUMS; }

/* ---------------- stored combination ---------------- */
static bool load_combo(uint8_t out[COMBO_LEN])
{
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READONLY, &h) == ESP_OK) {
        size_t n = COMBO_LEN;
        esp_err_t err = nvs_get_blob(h, "combo", out, &n);
        nvs_close(h);
        if (err == ESP_OK && n == COMBO_LEN) return true;
    }
    /* Build default, e.g. "10-20-30" */
    const char *s = CONFIG_KNOB_LOCK_DEFAULT_COMBO;
    for (int i = 0; i < COMBO_LEN; i++) {
        out[i] = (uint8_t)(strtol(s, (char **)&s, 10) % NUMS);
        while (*s == '-' || *s == ' ') s++;
    }
    return false;
}

static void save_combo(const uint8_t c[COMBO_LEN])
{
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "combo", c, COMBO_LEN);
        nvs_commit(h);
        nvs_close(h);
    }
}

/* ---------------- drawing ---------------- */
static void set_rotation_x10(void *var, int32_t v)
{
    L.shown_x10 = v;
    int32_t deg = (2700 - v) / 10;   /* number 0 at the top (270 deg) */
    deg %= 360;
    if (deg < 0) deg += 360;
    lv_scale_set_rotation(L.scale, deg);
}

static void animate_dial(void)
{
    int32_t target = L.pos * DEG_PER_NUM * 10;
    lv_anim_delete(&L.shown_x10, set_rotation_x10);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &L.shown_x10);
    lv_anim_set_exec_cb(&a, set_rotation_x10);
    lv_anim_set_values(&a, L.shown_x10, target);
    lv_anim_set_duration(&a, 120);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void show_state(void)
{
    lv_label_set_text_fmt(L.num, "%d", current_number());
    char buf[48] = "";
    for (int i = 0; i < COMBO_LEN; i++) {
        char part[12];
        if (i < L.n_entered) snprintf(part, sizeof part, "%s%02d", i ? "  " : "", L.entered[i]);
        else snprintf(part, sizeof part, "%s__", i ? "  " : "");
        strlcat(buf, part, sizeof buf);
    }
    lv_label_set_text(L.slots, buf);

    const char *hint;
    if (now_ms() < L.cooldown_until_ms) hint = "Too many tries. Wait a moment.";
    else if (L.mode == MODE_SET_FIRST) hint = "New combination";
    else if (L.mode == MODE_SET_CONFIRM) hint = "Once more to confirm";
    else if (L.n_entered == 0) hint = "Turn, then reverse to enter";
    else if (L.n_entered == COMBO_LEN - 1) hint = "Last number: stop or tap";
    else hint = "Reverse to enter";
    lv_label_set_text(L.hint, hint);
}

static void shake_cb(void *obj, int32_t v) { lv_obj_set_style_translate_x(obj, v, 0); }

static void shake(void)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, L.center);
    lv_anim_set_exec_cb(&a, shake_cb);
    lv_anim_set_values(&a, -14, 14);
    lv_anim_set_duration(&a, 60);
    lv_anim_set_playback_duration(&a, 60);
    lv_anim_set_repeat_count(&a, 3);
    lv_anim_start(&a);
}

static void build(void)
{
    L.overlay = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(L.overlay);
    lv_obj_set_size(L.overlay, 360, 360);
    lv_obj_set_style_bg_color(L.overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(L.overlay, LV_OPA_COVER, 0);
    lv_obj_add_flag(L.overlay, LV_OBJ_FLAG_CLICKABLE);   /* swallow touches to whatever is underneath */
    lv_obj_remove_flag(L.overlay, LV_OBJ_FLAG_SCROLLABLE);

    /* The dial: 40 numbers, a label every 5. */
    L.scale = lv_scale_create(L.overlay);
    lv_obj_set_size(L.scale, 340, 340);
    lv_obj_center(L.scale);
    lv_scale_set_mode(L.scale, LV_SCALE_MODE_ROUND_INNER);
    lv_scale_set_range(L.scale, 0, NUMS);
    lv_scale_set_total_tick_count(L.scale, NUMS + 1);
    lv_scale_set_major_tick_every(L.scale, 5);
    lv_scale_set_angle_range(L.scale, 360);
    lv_scale_set_label_show(L.scale, true);
    static const char *labels[] = {"0", "5", "10", "15", "20", "25", "30", "35", "", NULL};
    lv_scale_set_text_src(L.scale, labels);
    lv_obj_set_style_text_font(L.scale, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(L.scale, lv_color_hex(0xD0D0D0), 0);
    lv_obj_set_style_length(L.scale, 8, LV_PART_ITEMS);
    lv_obj_set_style_length(L.scale, 18, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(L.scale, 2, LV_PART_ITEMS);
    lv_obj_set_style_line_width(L.scale, 4, LV_PART_INDICATOR);
    lv_obj_set_style_line_color(L.scale, lv_color_hex(0x707070), LV_PART_ITEMS);
    lv_obj_set_style_line_color(L.scale, lv_color_hex(0xE0E0E0), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(L.scale, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(L.scale, 4, 0);

    /* Marker at the top */
    lv_obj_t *mark = lv_label_create(L.overlay);
    lv_label_set_text(mark, LV_SYMBOL_DOWN);
    lv_obj_set_style_text_color(mark, lv_color_hex(ACCENT), 0);
    lv_obj_set_style_text_font(mark, &lv_font_montserrat_20, 0);
    lv_obj_align(mark, LV_ALIGN_TOP_MID, 0, 0);

    /* Centre: lock icon, current number, entered slots, hint */
    L.center = lv_obj_create(L.overlay);
    lv_obj_remove_style_all(L.center);
    lv_obj_set_size(L.center, 210, LV_SIZE_CONTENT);
    lv_obj_center(L.center);
    lv_obj_set_flex_flow(L.center, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(L.center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(L.center, 4, 0);

    lv_obj_t *icon = lv_label_create(L.center);
    lv_label_set_text(icon, LV_SYMBOL_EYE_CLOSE);
    lv_obj_set_style_text_color(icon, lv_color_hex(0x808080), 0);

    L.num = lv_label_create(L.center);
    lv_obj_set_style_text_font(L.num, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(L.num, lv_color_white(), 0);

    L.slots = lv_label_create(L.center);
    lv_obj_set_style_text_font(L.slots, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(L.slots, lv_color_hex(ACCENT), 0);

    L.hint = lv_label_create(L.center);
    lv_obj_set_width(L.hint, 200);
    lv_label_set_long_mode(L.hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(L.hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(L.hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(L.hint, lv_color_hex(0x909090), 0);
}

static void open_lock(lock_mode_t mode)
{
    memset(&L, 0, sizeof L);
    L.active = true;
    L.mode = mode;
    build();
    set_rotation_x10(NULL, 0);
    show_state();
}

static void close_lock(void)
{
    lv_anim_delete(&L.shown_x10, set_rotation_x10);
    lv_anim_delete(L.center, NULL);
    lv_obj_delete(L.overlay);
    L.overlay = NULL;
    L.active = false;
}

/* ---------------- logic ---------------- */
static void finish_entry(void)
{
    if (L.mode == MODE_UNLOCK) {
        uint8_t want[COMBO_LEN];
        load_combo(want);
        if (!memcmp(want, L.entered, COMBO_LEN)) {
            ESP_LOGI(TAG, "unlocked");
            knob_haptic_buzz();
            close_lock();
            return;
        }
        ESP_LOGI(TAG, "wrong combination");
        if (++L.wrong >= MAX_TRIES) {
            L.wrong = 0;
            L.cooldown_until_ms = now_ms() + COOLDOWN_MS;
        }
    } else if (L.mode == MODE_SET_FIRST) {
        memcpy(L.first_try, L.entered, COMBO_LEN);
        L.mode = MODE_SET_CONFIRM;
        L.n_entered = 0;
        L.moved = 0;
        L.dir = 0;
        knob_haptic_click();
        show_state();
        return;
    } else {   /* MODE_SET_CONFIRM */
        if (!memcmp(L.first_try, L.entered, COMBO_LEN)) {
            save_combo(L.entered);
            ESP_LOGI(TAG, "new combination saved");
            knob_haptic_buzz();
            close_lock();
            return;
        }
        L.mode = MODE_SET_FIRST;   /* didn't match: start over */
    }
    knob_haptic_effect(14);   /* strong buzz: wrong */
    shake();
    L.n_entered = 0;
    L.moved = 0;
    L.dir = 0;
    show_state();
}

static void enter_number(void)
{
    if (L.n_entered >= COMBO_LEN) return;
    L.entered[L.n_entered++] = (uint8_t)current_number();
    L.moved = 0;
    knob_haptic_effect(10);   /* double click: number taken */
    show_state();
    if (L.n_entered == COMBO_LEN) finish_entry();
}

bool knob_lock_active(void) { return L.active; }

void knob_lock_input(const knob_input_t *in)
{
    if (now_ms() < L.cooldown_until_ms) {
        show_state();
        return;
    }
    switch (in->kind) {
    case KNOB_IN_ROTATE: {
        int sign = in->delta > 0 ? 1 : -1;
        /* Reversing direction enters the number you stopped on. */
        if (L.dir && sign != L.dir && L.moved > 0) enter_number();
        if (!L.active) return;
        L.dir = sign;
        L.moved += abs(in->delta);
        L.pos -= in->delta;          /* clockwise turn: numbers at the top count down */
        L.last_turn_ms = now_ms();
        knob_haptic_click();
        animate_dial();
        show_state();
        break;
    }
    case KNOB_IN_TAP:
        enter_number();
        break;
    case KNOB_IN_LONG_PRESS:
    case KNOB_IN_SWIPE_DOWN:
        if (L.mode != MODE_UNLOCK) close_lock();   /* cancel changing the combination */
        break;
    default:
        break;
    }
}

void knob_lock_tick(void)
{
    if (!L.active) return;
    /* The last number goes in when you stop turning. */
    if (L.n_entered == COMBO_LEN - 1 && L.moved > 0 && now_ms() - L.last_turn_ms > FINAL_PAUSE_MS) {
        enter_number();
    }
    if (L.active && L.cooldown_until_ms && now_ms() >= L.cooldown_until_ms) {
        L.cooldown_until_ms = 0;
        show_state();
    }
}

void knob_lock_boot(void)
{
#if CONFIG_KNOB_LOCK
    open_lock(MODE_UNLOCK);
#endif
}

void knob_lock_change_combination(void)
{
    open_lock(MODE_SET_FIRST);
}
