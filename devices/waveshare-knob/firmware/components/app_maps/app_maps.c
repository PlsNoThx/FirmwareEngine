/*
 * app_maps - turn-by-turn directions from an iPhone: the text of the latest
 * Google Maps (or Apple Maps, Waze) notification. The link is knob_app/phone.c.
 * Swipe up to forget the paired phone.
 */
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "esp_timer.h"
#include "knob_app.h"
#include "knob_ui.h"

#define ACCENT     0x4285F4
#define FRESH_MS   (10 * 60 * 1000)   /* keep the screen on this long after a direction */

static lv_obj_t *s_arrow, *s_main, *s_detail, *s_foot;
static lv_timer_t *s_timer;
static uint32_t s_seen;

/* The arrow for the first turn word in the text, or "". */
static const char *arrow_for(const knob_phone_directions_t *d)
{
    char all[sizeof d->title + sizeof d->subtitle + sizeof d->message + 3];
    snprintf(all, sizeof all, "%s %s %s", d->title, d->subtitle, d->message);
    for (char *p = all; *p; p++) *p = (char)tolower((unsigned char)*p);
    const char *l = strstr(all, "left"), *r = strstr(all, "right");
    if (l && (!r || l < r)) return LV_SYMBOL_LEFT;
    if (r) return LV_SYMBOL_RIGHT;
    if (strstr(all, "continue") || strstr(all, "straight") || strstr(all, "head ")) return LV_SYMBOL_UP;
    return "";
}

static void refresh(lv_timer_t *t)
{
    knob_phone_state_t state = knob_phone_state();
    knob_phone_directions_t d;
    bool have = knob_phone_directions(&d);
    int64_t age_ms = have ? esp_timer_get_time() / 1000 - d.at_ms : 0;

    if (have) {
        if (d.seq != s_seen) {
            s_seen = d.seq;
            knob_haptic_buzz();
            knob_activity();
        } else if (age_ms < FRESH_MS && state == KNOB_PHONE_READY) {
            knob_activity();
        }
        lv_label_set_text(s_arrow, arrow_for(&d));
        lv_label_set_text(s_main, d.title[0] ? d.title : d.message);
        char detail[sizeof d.subtitle + sizeof d.message + 2];
        snprintf(detail, sizeof detail, "%s%s%s", d.subtitle, d.subtitle[0] ? "\n" : "",
                 d.title[0] ? d.message : "");
        lv_label_set_text(s_detail, detail);
    } else {
        lv_label_set_text(s_arrow, "");
        lv_label_set_text(s_main, state == KNOB_PHONE_READY ? "Connected" :
                                  state == KNOB_PHONE_CONNECTING ? "Pairing" :
                                  state == KNOB_PHONE_WAITING ? "Waiting" : "Bluetooth failed");
        lv_label_set_text(s_detail,
            state == KNOB_PHONE_READY ? "Start a route in Google Maps, then lock the phone" :
            state == KNOB_PHONE_CONNECTING ? "Allow it on the phone, and turn on Share System Notifications" :
            state == KNOB_PHONE_WAITING ? "iPhone Settings > Bluetooth > Knob" : "Restart the knob");
    }

    char foot[80] = "";
    if (state != KNOB_PHONE_READY && have) {
        snprintf(foot, sizeof foot, "Phone disconnected");
    } else if (have) {
        if (age_ms >= 60000) snprintf(foot, sizeof foot, "%d min ago", (int)(age_ms / 60000));
    } else if (state == KNOB_PHONE_READY) {
        char app[48];
        knob_phone_last_app(app, sizeof app);
        if (app[0]) snprintf(foot, sizeof foot, "Last alert: %s", app);
    }
    lv_label_set_text(s_foot, foot);
}

static lv_obj_t *wrapped(lv_obj_t *label, int32_t width, int32_t max_height)
{
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_size(label, width, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(label, max_height, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    return label;
}

static void enter(lv_obj_t *root)
{
    knob_ui_title(root, "Maps", ACCENT);
    s_arrow = knob_ui_text(root, "", true, -90);
    s_main = wrapped(knob_ui_text(root, "", false, -30), 280, 70);
    lv_obj_set_style_text_font(s_main, &lv_font_montserrat_28, 0);
    s_detail = wrapped(knob_ui_hint(root, "", 55), 260, 90);
    lv_obj_set_style_text_font(s_detail, KNOB_UI_FONT, 0);
    s_foot = wrapped(knob_ui_hint(root, "", 130), 200, 36);
    s_seen = 0;
    knob_phone_start();
    s_timer = lv_timer_create(refresh, 300, NULL);
    refresh(NULL);
}

static bool input(const knob_input_t *in)
{
    if (in->kind != KNOB_IN_SWIPE_UP) return false;
    knob_phone_forget();
    knob_haptic_buzz();
    return true;
}

static void leave(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
}

const knob_app_t app_maps = {
    .id = "maps",
    .name = "Maps",
    .icon = LV_SYMBOL_GPS,
    .needs = KNOB_NEEDS_BLE,
    .accent_rgb = ACCENT,
    .enter = enter,
    .input = input,
    .leave = leave,
};
