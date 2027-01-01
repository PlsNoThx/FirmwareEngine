/*
 * lock.c - combination lock, shown when Settings > Lock asks for it.
 *
 * The rim is split into 6 or 12 zones, each a few knob clicks wide (Settings >
 * Lock), so the lit zone moves slowly. Turn to the first zone of the code,
 * reverse direction (that enters it), turn to the second, reverse again, turn to
 * the third and stop. A tap enters the lit zone at any point. Turning back less
 * than one zone's worth does nothing.
 *
 * The same dial sets a new code from Settings (enter it twice). There is no
 * default code: until one is set, nothing locks.
 *
 * This keeps casual hands out; it is not security. Anyone with a USB cable
 * can reflash the knob or read its flash.
 */
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"

#include "knob_internal.h"
#include "knob_fonts.h"

extern const lv_image_dsc_t knob_wallpaper;   /* wallpaper_img.c */

static const char *TAG = "knob_lock";

#define MAX_ZONES     12
#define CODE_LEN      3
#define FINAL_PAUSE_MS 1500
#define MAX_TRIES     5
#define COOLDOWN_MS   30000

typedef enum { MODE_UNLOCK, MODE_SET_FIRST, MODE_SET_CONFIRM } lock_mode_t;

/* As stored: how many zones the code was set on, then the zones, 0 = top. */
typedef struct {
    uint8_t zones;
    uint8_t zone[CODE_LEN];
} code_t;

static struct {
    bool active;
    lock_mode_t mode;
    lv_obj_t *overlay, *arcs[MAX_ZONES], *dots[CODE_LEN], *hint, *center;
    int zones;
    int pos;                    /* lit zone, 0 = top */
    int per_zone;               /* knob clicks to move one zone */
    int acc;                    /* clicks towards the next zone, signed */
    int dir;                    /* last turn direction: +1, -1, 0 */
    int moved;                  /* zones moved since the last entry */
    int64_t last_turn_ms;
    uint8_t entered[CODE_LEN];
    int n_entered;
    uint8_t first_try[CODE_LEN];    /* set mode: the first of the two entries */
    int wrong;
    int64_t cooldown_until_ms;
    void (*done)(void);         /* set mode: tell Settings it's over */
} L;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

/* ---------------- stored code ---------------- */
static bool load_code(code_t *out)
{
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READONLY, &h) != ESP_OK) return false;
    size_t n = sizeof *out;
    esp_err_t err = nvs_get_blob(h, "zcode", out, &n);
    nvs_close(h);
    return err == ESP_OK && n == sizeof *out && (out->zones == 6 || out->zones == 12);
}

static void save_code(const uint8_t zone[CODE_LEN])
{
    code_t c = {.zones = (uint8_t)L.zones};
    memcpy(c.zone, zone, CODE_LEN);
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "zcode", &c, sizeof c);
        nvs_commit(h);
        nvs_close(h);
    }
}

bool knob_lock_has_code(void)
{
    code_t c;
    return load_code(&c);
}

int knob_lock_zones(void)
{
    code_t c;
    return load_code(&c) ? c.zones : knob_lock_zones_pref();
}

/* ---------------- drawing ---------------- */
static void show_state(void)
{
    for (int i = 0; i < L.zones; i++) {
        bool lit = i == L.pos;
        lv_obj_set_style_arc_color(L.arcs[i], lv_color_hex(lit ? 0xFFFFFF : 0x2E2E2E), LV_PART_MAIN);
    }
    for (int i = 0; i < CODE_LEN; i++) {
        bool on = i < L.n_entered;
        lv_obj_set_style_bg_opa(L.dots[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    /* Words only when there's something unusual to say. */
    const char *hint = "";
    if (now_ms() < L.cooldown_until_ms) hint = "wait";
    else if (L.mode == MODE_SET_FIRST) hint = "new code";
    else if (L.mode == MODE_SET_CONFIRM) hint = "again";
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

    /* The wallpaper: Ian's favicon, centred. It is what shakes on a wrong code. */
    L.center = lv_image_create(L.overlay);
    lv_image_set_src(L.center, &knob_wallpaper);
    lv_obj_center(L.center);

    /* The zones: one arc each round the edge, the first centred at the top. */
    int step = 360 / L.zones;
    int gap = L.zones == 6 ? 6 : 5;
    for (int i = 0; i < L.zones; i++) {
        lv_obj_t *a = lv_arc_create(L.overlay);
        lv_obj_remove_style_all(a);
        lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(a, 344, 344);
        lv_obj_center(a);
        int mid = 270 + i * step;
        lv_arc_set_bg_angles(a, (mid - step / 2 + gap / 2) % 360, (mid + step / 2 - gap / 2) % 360);
        lv_obj_set_style_arc_width(a, 16, LV_PART_MAIN);
        L.arcs[i] = a;
    }

    /* Progress: three small rings that fill as numbers go in. */
    lv_obj_t *row = lv_obj_create(L.overlay);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, -44);
    for (int i = 0; i < CODE_LEN; i++) {
        lv_obj_t *d = lv_obj_create(row);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 8, 8);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(d, 1, 0);
        lv_obj_set_style_border_color(d, lv_color_hex(0x9A9A9A), 0);
        lv_obj_set_style_bg_color(d, lv_color_white(), 0);
        L.dots[i] = d;
    }

    L.hint = lv_label_create(L.overlay);
    lv_obj_set_style_text_font(L.hint, &knob_font_14, 0);
    lv_obj_set_style_text_color(L.hint, lv_color_hex(0x8A8A8A), 0);
    lv_obj_align(L.hint, LV_ALIGN_BOTTOM_MID, 0, -62);
}

static void open_lock(lock_mode_t mode, int zones)
{
    if (L.overlay) {   /* locking on top of an unfinished code change */
        lv_anim_delete(L.center, NULL);
        lv_obj_delete(L.overlay);
    }
    memset(&L, 0, sizeof L);
    L.active = true;
    L.mode = mode;
    L.zones = zones;
    L.per_zone = knob_lock_clicks_per_zone();
    build();
    show_state();
}

static void close_lock(void)
{
    lv_anim_delete(L.center, NULL);
    /* Fade the dial away to reveal what's underneath. */
    lv_obj_fade_out(L.overlay, 300, 0);
    lv_obj_delete_delayed(L.overlay, 320);
    L.overlay = NULL;
    L.active = false;
    if (L.done) L.done();
}

/* ---------------- logic ---------------- */
static void finish_entry(void)
{
    if (L.mode == MODE_UNLOCK) {
        code_t want;
        if (!load_code(&want) || !memcmp(want.zone, L.entered, CODE_LEN)) {
            ESP_LOGI(TAG, "unlocked");
            knob_haptic_buzz();
            close_lock();
            return;
        }
        ESP_LOGI(TAG, "wrong code");
        if (++L.wrong >= MAX_TRIES) {
            L.wrong = 0;
            L.cooldown_until_ms = now_ms() + COOLDOWN_MS;
        }
    } else if (L.mode == MODE_SET_FIRST) {
        memcpy(L.first_try, L.entered, CODE_LEN);
        L.mode = MODE_SET_CONFIRM;
        L.n_entered = 0;
        L.moved = 0;
        L.dir = 0;
        knob_haptic_click();
        show_state();
        return;
    } else {   /* MODE_SET_CONFIRM */
        if (!memcmp(L.first_try, L.entered, CODE_LEN)) {
            save_code(L.entered);
            ESP_LOGI(TAG, "new code saved");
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
    if (L.n_entered >= CODE_LEN) return;
    L.entered[L.n_entered++] = (uint8_t)L.pos;
    L.moved = 0;
    L.acc = 0;
    knob_haptic_effect(10);   /* double click: zone taken */
    show_state();
    if (L.n_entered == CODE_LEN) finish_entry();
}

/* One knob click. The lit zone moves once enough of them add up. */
static void turn_click(int sign)
{
    if (L.acc * sign < 0) L.acc = 0;   /* changed direction: start counting again */
    L.acc += sign;
    if (abs(L.acc) < L.per_zone) return;
    L.acc = 0;
    /* Reversing direction enters the zone you stopped on. */
    if (L.dir && sign != L.dir && L.moved > 0) enter_number();
    if (!L.active || now_ms() < L.cooldown_until_ms) return;
    L.dir = sign;
    L.moved++;
    L.pos = (L.pos + sign + L.zones) % L.zones;
    knob_haptic_click();
    show_state();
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
        L.last_turn_ms = now_ms();
        for (int i = abs(in->delta); i > 0 && L.active; i--) turn_click(sign);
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
    /* The last zone goes in when you stop turning. */
    if (L.n_entered == CODE_LEN - 1 && L.moved > 0 && now_ms() - L.last_turn_ms > FINAL_PAUSE_MS) {
        enter_number();
    }
    if (L.active && L.cooldown_until_ms && now_ms() >= L.cooldown_until_ms) {
        L.cooldown_until_ms = 0;
        show_state();
    }
}

static void engage(void)
{
    code_t c;
    if (L.active && L.mode == MODE_UNLOCK) return;   /* keep the count of wrong tries */
    if (load_code(&c)) open_lock(MODE_UNLOCK, c.zones);
}

void knob_lock_boot(void)
{
    bool woke = esp_reset_reason() == ESP_RST_DEEPSLEEP;
    if (woke ? knob_lock_after_sleep() : knob_lock_at_power_on()) engage();
}

void knob_lock_idle(uint32_t idle_s, bool screen_off)
{
    uint16_t after = knob_lock_idle_after();
    if (after == KNOB_LOCK_IDLE_NEVER) return;
    if (after == KNOB_LOCK_IDLE_SCREEN_OFF ? screen_off : idle_s >= after) engage();
}

void knob_lock_set_code(int zones, void (*done)(void))
{
    open_lock(MODE_SET_FIRST, zones);
    L.done = done;
}
