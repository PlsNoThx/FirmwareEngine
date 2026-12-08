/*
 * launcher.c - Knob OS home screen and app switching.
 *
 * Home is a ring of app icons around the edge of the round screen. Turning
 * the knob rotates the ring; the selected app sits at the top and its name
 * fills the middle. Tap to open. Inside an app, swipe down or long-press
 * (when the app doesn't use them) to come back.
 */
#include <math.h>
#include <string.h>
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "knob_internal.h"
#include "knob_os.h"
#include "knob_ui.h"

static const char *TAG = "knob_os";

#define SCREEN      360
#define CENTER      (SCREEN / 2)
#define RING_R      138
#define ICON_D      58
#define ICON_D_SEL  72
#define MAX_APPS    12
#define INPUT_QLEN  16

static const knob_app_t *const *s_apps;
static size_t s_count;
static const knob_app_t *s_current;      /* NULL = home */
static lv_obj_t *s_home, *s_app_root;
static lv_obj_t *s_icons[MAX_APPS];
static lv_obj_t *s_name, *s_status;
static int s_sel;                         /* unbounded; index = mod count */
static int32_t s_phase_x10;               /* ring rotation, tenths of a degree */
static bool s_going_home;
static int64_t s_last_activity_ms;
static bool s_dimmed, s_off;

/* ---------------- input queue (LVGL task only) ---------------- */
static knob_input_t s_q[INPUT_QLEN];
static uint8_t s_qh, s_qt;

bool knob_launcher_wants_drag(void)
{
    return s_current && (s_current->needs & KNOB_NEEDS_DRAG);
}

void knob_input_push(const knob_input_t *in)
{
    /* Coalesce drag moves that haven't been dispatched yet. */
    if (in->kind == KNOB_IN_DRAG && in->phase == KNOB_DRAG_MOVE && s_qt != s_qh) {
        knob_input_t *last = &s_q[(s_qh + INPUT_QLEN - 1) % INPUT_QLEN];
        if (last->kind == KNOB_IN_DRAG && last->phase == KNOB_DRAG_MOVE) {
            last->dx += in->dx;
            last->dy += in->dy;
            last->x = in->x;
            last->y = in->y;
            return;
        }
    }
    uint8_t next = (s_qh + 1) % INPUT_QLEN;
    if (next == s_qt) return;   /* full: drop */
    s_q[s_qh] = *in;
    s_qh = next;
}

bool knob_input_pop(knob_input_t *out)
{
    if (s_qt == s_qh) return false;
    *out = s_q[s_qt];
    s_qt = (s_qt + 1) % INPUT_QLEN;
    return true;
}

/* ---------------- shared UI helpers ---------------- */
lv_obj_t *knob_ui_title(lv_obj_t *root, const char *text, uint32_t accent_rgb)
{
    lv_obj_t *l = lv_label_create(root);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(accent_rgb), 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 34);
    return l;
}

void knob_ui_placeholder(lv_obj_t *root, const void *icon, const char *name,
                         const char *message, uint32_t accent_rgb)
{
    lv_obj_t *col = lv_obj_create(root);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, 260, LV_SIZE_CONTENT);
    lv_obj_center(col);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 10, 0);

    lv_obj_t *img = lv_image_create(col);
    lv_image_set_src(img, icon);
    lv_obj_set_style_text_font(img, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(img, lv_color_hex(accent_rgb), 0);

    lv_obj_t *t = lv_label_create(col);
    lv_label_set_text(t, name);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);

    lv_obj_t *m = lv_label_create(col);
    lv_label_set_text(m, message);
    lv_label_set_long_mode(m, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(m, 240);
    lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(m, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(m, lv_color_hex(0x9A9A9A), 0);
}

/* ---------------- home ring ---------------- */
static int sel_index(void)
{
    int n = (int)s_count;
    return ((s_sel % n) + n) % n;
}

static void layout_ring(void)
{
    if (!s_count) return;
    float step = 360.0f / s_count;
    int sel = sel_index();
    for (size_t i = 0; i < s_count; i++) {
        /* Selected app at the top (-90 deg); others follow clockwise. */
        float deg = -90.0f + i * step - s_phase_x10 / 10.0f;
        float rad = deg * (float)M_PI / 180.0f;
        int d = ((int)i == sel) ? ICON_D_SEL : ICON_D;
        lv_obj_set_size(s_icons[i], d, d);
        lv_obj_set_pos(s_icons[i], CENTER + (int)lroundf(RING_R * cosf(rad)) - d / 2,
                                   CENTER + (int)lroundf(RING_R * sinf(rad)) - d / 2);
    }
}

static void phase_anim_cb(void *var, int32_t v)
{
    s_phase_x10 = v;
    layout_ring();
}

static void update_selection(bool animate)
{
    int sel = sel_index();
    for (size_t i = 0; i < s_count; i++) {
        const knob_app_t *a = s_apps[i];
        bool on = (int)i == sel;
        lv_obj_set_style_bg_color(s_icons[i], on ? lv_color_hex(a->accent_rgb) : lv_color_hex(0x202020), 0);
        lv_obj_t *img = lv_obj_get_child(s_icons[i], 0);
        lv_obj_set_style_text_color(img, on ? lv_color_black() : lv_color_hex(a->accent_rgb), 0);
    }
    lv_label_set_text(s_name, s_apps[sel]->name);
    lv_obj_set_style_text_color(s_name, lv_color_hex(s_apps[sel]->accent_rgb), 0);

    int32_t target = (int32_t)lroundf(s_sel * 3600.0f / s_count);
    lv_anim_delete(&s_phase_x10, phase_anim_cb);
    if (!animate) {
        phase_anim_cb(&s_phase_x10, target);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &s_phase_x10);
    lv_anim_set_exec_cb(&a, phase_anim_cb);
    lv_anim_set_values(&a, s_phase_x10, target);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void update_status(void)
{
    char buf[48];
    int pct = knob_battery_percent();
    const char *bat = pct < 0 ? "" : pct > 80 ? LV_SYMBOL_BATTERY_FULL : pct > 55 ? LV_SYMBOL_BATTERY_3
                    : pct > 30 ? LV_SYMBOL_BATTERY_2 : pct > 10 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
    if (pct >= 0) snprintf(buf, sizeof buf, "%s %s %d%%", knob_wifi_is_connected() ? LV_SYMBOL_WIFI : "", bat, pct);
    else snprintf(buf, sizeof buf, "%s", knob_wifi_is_connected() ? LV_SYMBOL_WIFI : "");
    lv_label_set_text(s_status, buf);
}

static void build_home(lv_obj_t *scr)
{
    s_home = lv_obj_create(scr);
    lv_obj_remove_style_all(s_home);
    lv_obj_set_size(s_home, SCREEN, SCREEN);
    lv_obj_remove_flag(s_home, LV_OBJ_FLAG_SCROLLABLE);

    for (size_t i = 0; i < s_count; i++) {
        lv_obj_t *c = lv_obj_create(s_home);
        lv_obj_remove_style_all(c);
        lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *img = lv_image_create(c);
        lv_image_set_src(img, s_apps[i]->icon);
        lv_obj_set_style_text_font(img, &lv_font_montserrat_28, 0);
        lv_obj_center(img);
        s_icons[i] = c;
    }

    s_name = lv_label_create(s_home);
    lv_obj_set_style_text_font(s_name, &lv_font_montserrat_40, 0);
    lv_obj_align(s_name, LV_ALIGN_CENTER, 0, -6);

    lv_obj_t *hint = lv_label_create(s_home);
    lv_label_set_text(hint, "tap to open");
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x707070), 0);
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 34);

    s_status = lv_label_create(s_home);
    lv_obj_set_style_text_font(s_status, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_status, lv_color_hex(0xB0B0B0), 0);
    lv_obj_align(s_status, LV_ALIGN_CENTER, 0, 70);

    update_selection(false);
    update_status();
}

/* ---------------- switching ---------------- */
static void open_app(const knob_app_t *app)
{
    ESP_LOGI(TAG, "open %s", app->id);
    if (app->needs & KNOB_NEEDS_WIFI) knob_wifi_wait_connected(0);   /* start, don't block */
    lv_obj_add_flag(s_home, LV_OBJ_FLAG_HIDDEN);
    s_app_root = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_app_root);
    lv_obj_set_size(s_app_root, SCREEN, SCREEN);
    lv_obj_set_style_bg_color(s_app_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_app_root, LV_OPA_COVER, 0);
    s_current = app;
    app->enter(s_app_root);

    nvs_handle_t h;
    if (nvs_open("knob", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "last_app", app->id);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void close_app(void)
{
    if (!s_current) return;
    ESP_LOGI(TAG, "close %s", s_current->id);
    if (s_current->leave) s_current->leave();
    lv_obj_delete(s_app_root);
    s_app_root = NULL;
    s_current = NULL;
    lv_obj_remove_flag(s_home, LV_OBJ_FLAG_HIDDEN);
    update_status();
}

void knob_go_home(void)
{
    /* Deferred: the app may be calling us from inside its own input()/event. */
    s_going_home = true;
}

/* ---------------- dispatch ---------------- */
static void home_input(const knob_input_t *in)
{
    switch (in->kind) {
    case KNOB_IN_ROTATE:
        s_sel += in->delta;
        knob_haptic_click();
        update_selection(true);
        break;
    case KNOB_IN_SWIPE_LEFT:
        s_sel += 1;
        update_selection(true);
        break;
    case KNOB_IN_SWIPE_RIGHT:
        s_sel -= 1;
        update_selection(true);
        break;
    case KNOB_IN_TAP:
        knob_haptic_click();
        open_app(s_apps[sel_index()]);
        break;
    default:
        break;
    }
}

static void dispatch(const knob_input_t *in)
{
    if (knob_lock_active()) {
        knob_lock_input(in);
        return;
    }
    if (!s_current) {
        home_input(in);
        return;
    }
    bool handled = s_current->input && s_current->input(in);
    if (!handled && (in->kind == KNOB_IN_SWIPE_DOWN || in->kind == KNOB_IN_LONG_PRESS)) {
        knob_haptic_click();
        knob_go_home();
    }
}

void knob_activity(void)
{
    s_last_activity_ms = esp_timer_get_time() / 1000;
}

static void tick_cb(lv_timer_t *t)
{
    int64_t now = esp_timer_get_time() / 1000;
    knob_input_t in;
    bool woke = false;

    int detents = knob_board_encoder_take_detents();
    bool any = detents != 0;
    knob_input_t rot = {.kind = KNOB_IN_ROTATE, .delta = (int16_t)detents};

    /* Collect touch events; the first input after the screen went dark only wakes it. */
    knob_input_t queued[INPUT_QLEN];
    int nq = 0;
    while (knob_input_pop(&in)) queued[nq++] = in;
    any = any || nq;

    if (any) {
        if (s_dimmed || s_off) {
            woke = s_off;      /* swallow the input that turns the screen back on */
            s_dimmed = s_off = false;
            knob_board_backlight_dim(false, 0);
        }
        s_last_activity_ms = now;
    }
    if (!woke) {
        if (detents) dispatch(&rot);
        for (int i = 0; i < nq; i++) dispatch(&queued[i]);
    }

    knob_lock_tick();

    if (s_going_home) {
        s_going_home = false;
        close_app();
    }

    /* Idle: dim, then backlight off. */
    int64_t idle = now - s_last_activity_ms;
    if (!s_off && CONFIG_KNOB_OFF_SECONDS && idle > CONFIG_KNOB_OFF_SECONDS * 1000LL) {
        s_off = true;
        knob_board_backlight_raw(0);
    } else if (!s_dimmed && !s_off && CONFIG_KNOB_DIM_SECONDS && idle > CONFIG_KNOB_DIM_SECONDS * 1000LL) {
        s_dimmed = true;
        knob_board_backlight_dim(true, 8);
    }
}

static void status_cb(lv_timer_t *t)
{
    if (!s_current) update_status();
}

void knob_os_start(const knob_app_t *const *apps, size_t count)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    s_apps = apps;
    s_count = count > MAX_APPS ? MAX_APPS : count;

    knob_wifi_init();
    knob_board_init();

    for (size_t i = 0; i < s_count; i++) {
        if (s_apps[i]->init) s_apps[i]->init();
    }

    /* Start the ring on the app used last. */
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READONLY, &h) == ESP_OK) {
        char last[24];
        size_t n = sizeof last;
        if (nvs_get_str(h, "last_app", last, &n) == ESP_OK) {
            for (size_t i = 0; i < s_count; i++) {
                if (!strcmp(s_apps[i]->id, last)) s_sel = (int)i;
            }
        }
        nvs_close(h);
    }

    lvgl_port_lock(0);
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_text_color(scr, lv_color_white(), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    if (s_count) build_home(scr);
    knob_lock_boot();
    lv_timer_create(tick_cb, 15, NULL);
    lv_timer_create(status_cb, 10000, NULL);
    lvgl_port_unlock();

    knob_activity();
    knob_board_backlight_dim(false, 0);   /* light up only once there is something to show */
    ESP_LOGI(TAG, "Knob OS up with %u apps", (unsigned)s_count);
}
