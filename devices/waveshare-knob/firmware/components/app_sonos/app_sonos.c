// Sonos app for the knob launcher, in Knob OS's minimal look: black ground,
// a tick dial round the edge, white for what matters, grey for the rest.
//
// Now playing (home of the app):
//   turn            volume (ticks light up round the dial, a dot marks the level)
//   tap             play / pause
//   swipe left      next track
//   swipe right     previous track
//   swipe up        rooms
//   swipe down      back to the launcher (not handled here)
//   long press      back to the launcher (not handled here)
// Rooms:
//   turn to move, tap to pick, swipe down or right to go back.
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "knob_app.h"
#include "knob_ui.h"
#include "sonos_core.h"

#define SCREEN 360
#define ART SONOS_ART_SIZE      // round album art in the middle

// The volume gauge: Knob OS dial, 270 degrees open at the bottom, a tick
// every 2% (51 ticks, 0..50), a longer one every 10%.
#define DIAL_SPAN   270
#define DIAL_TICKS  51
#define DOT_RADIUS  150         // where the level dot sits, from the centre

typedef enum { VIEW_NOW, VIEW_ROOMS } view_t;

static struct {
    atomic_uint dirty;   // sonos_evt_t bits set by the Sonos task

    // UI (valid between enter and leave)
    lv_obj_t *root;
    lv_obj_t *now_view, *dial, *dot, *art, *art_ring, *note, *veil, *center, *room, *title, *artist, *status;
    lv_obj_t *rooms_view, *roller;
    lv_timer_t *timer;
    view_t view;

    // album art survives leave/enter so returning to the app is instant
    uint16_t *art_px[2];
    lv_image_dsc_t art_dsc[2];
    int art_cur;                // which slot is shown, -1 = none

    int ui_volume;              // what the dial shows; -1 unknown
    uint32_t last_turn_ms;
    uint32_t center_flash_until;
    const char *center_flash;   // symbol shown briefly after next/prev
    sonos_group_t groups[SONOS_MAX_GROUPS];
    int ngroups;
} A = {.art_cur = -1, .ui_volume = -1};

static uint32_t ms(void) { return lv_tick_get(); }

static void on_sonos(uint32_t mask, void *ctx)
{
    // Runs on the Sonos task: just note it. The LVGL timer picks it up.
    atomic_fetch_or(&A.dirty, mask);
}

// ---- album art ------------------------------------------------------------

// Cut the square art into a circle on black (the screen's ground), with a
// one-pixel soft edge. Cheaper than asking LVGL to clip on every redraw.
static void round_art(uint16_t *px)
{
    const float r = ART / 2.0f, c = (ART - 1) / 2.0f;
    for (int y = 0; y < ART; y++) {
        for (int x = 0; x < ART; x++) {
            float d = sqrtf((x - c) * (x - c) + (y - c) * (y - c));
            float cover = r - d;  // >= 1 inside, <= 0 outside
            if (cover >= 1.0f) continue;
            uint16_t *p = &px[y * ART + x];
            if (cover <= 0.0f) { *p = 0; continue; }
            uint32_t f = (uint32_t)(cover * 256);
            uint16_t v = *p;
            *p = (uint16_t)(((((v >> 11) & 0x1F) * f >> 8) << 11) | ((((v >> 5) & 0x3F) * f >> 8) << 5) |
                            ((v & 0x1F) * f >> 8));
        }
    }
}

static void show_art(void)
{
    if (!A.art) return;
    if (A.art_cur < 0) {
        lv_obj_add_flag(A.art, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(A.art_ring, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_image_dsc_t *d = &A.art_dsc[A.art_cur];
    lv_image_cache_drop(d);
    lv_image_set_src(A.art, d);
    lv_obj_remove_flag(A.art, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(A.art_ring, LV_OBJ_FLAG_HIDDEN);
}

static void take_new_art(void)
{
    uint16_t *px;
    if (!sonos_core_take_art(&px)) return;
    char note[96];
    sonos_core_art_note(note, sizeof note);
    knob_note_set(note);   /* readable on the knob.local page */
    int slot = A.art_cur == 0 ? 1 : 0;
    if (A.art_px[slot]) {
        lv_image_cache_drop(&A.art_dsc[slot]);
        heap_caps_free(A.art_px[slot]);
        A.art_px[slot] = NULL;
    }
    if (px) {
        round_art(px);
        A.art_px[slot] = px;
        A.art_dsc[slot] = (lv_image_dsc_t){
            .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                       .w = ART, .h = ART, .stride = ART * 2},
            .data_size = ART * ART * 2,
            .data = (const uint8_t *)px,
        };
        A.art_cur = slot;
    } else {
        A.art_cur = -1;
    }
    show_art();
    int old = slot == 0 ? 1 : 0;
    if (A.art_px[old] && old != A.art_cur) {
        lv_image_cache_drop(&A.art_dsc[old]);
        heap_caps_free(A.art_px[old]);
        A.art_px[old] = NULL;
    }
}

// ---- now playing ------------------------------------------------------------

// The middle: the volume number while turning, a symbol after next/previous,
// a play symbol over darkened art while paused, otherwise just the art.
static void set_center(void)
{
    if (!A.center) return;
    sonos_now_t n;
    sonos_core_get_now(&n);
    uint32_t t = ms();
    const char *text = NULL;
    lv_opa_t veil = LV_OPA_TRANSP;
    const lv_font_t *font = KNOB_UI_FONT_BIG;
    static char buf[12];
    if (t - A.last_turn_ms < 1200 && A.ui_volume >= 0) {
        snprintf(buf, sizeof(buf), "%d", A.ui_volume);
        text = buf;
        veil = LV_OPA_80;
    } else if (A.center_flash && t < A.center_flash_until) {
        text = A.center_flash;
        veil = LV_OPA_60;
        font = KNOB_UI_FONT;
    } else if (n.link == SONOS_LINK_OK && n.state != SONOS_STATE_PLAYING &&
               n.state != SONOS_STATE_TRANSITIONING && n.title[0]) {
        text = LV_SYMBOL_PLAY;
        veil = LV_OPA_60;
        font = KNOB_UI_FONT;
    }
    lv_obj_set_style_bg_opa(A.veil, veil, 0);
    if (text) lv_obj_add_flag(A.note, LV_OBJ_FLAG_HIDDEN);   // no art: the symbol replaces the note
    else lv_obj_remove_flag(A.note, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_font(A.center, font, 0);
    lv_label_set_text(A.center, text ? text : "");
}

static void place_dot(int vol)
{
    if (!A.dot) return;
    if (vol < 0) {
        lv_obj_add_flag(A.dot, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    float a = (90 + (360 - DIAL_SPAN) / 2 + DIAL_SPAN * vol / 100.0f) * 3.14159265f / 180.0f;
    lv_obj_remove_flag(A.dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(A.dot, LV_ALIGN_CENTER, (int32_t)lroundf(DOT_RADIUS * cosf(a)),
                 (int32_t)lroundf(DOT_RADIUS * sinf(a)));
}

static void show_volume(int vol)
{
    if (!A.dial) return;
    // Light the ticks up to the level; from > to clears.
    knob_ui_dial_light(A.dial, 0, vol < 0 ? -1 : vol * (DIAL_TICKS - 1) / 100);
    place_dot(vol);
}

static void refresh_volume(void)
{
    if (!A.dial) return;
    sonos_now_t n;
    sonos_core_get_now(&n);
    // Trust our own number while the knob is moving; the speaker catches up.
    if (ms() - A.last_turn_ms > 1500 || A.ui_volume < 0) A.ui_volume = n.link == SONOS_LINK_OK ? n.volume : -1;
    lv_obj_set_style_bg_color(A.dot, n.muted ? lv_color_hex(KNOB_UI_FAINT) : lv_color_white(), 0);
    show_volume(A.ui_volume);
}

static void refresh_track(void)
{
    if (!A.title) return;
    sonos_now_t n;
    sonos_core_get_now(&n);

    lv_label_set_text(A.room, n.group_name[0] ? n.group_name : "Sonos");

    const char *status = NULL;
    switch (n.link) {
    case SONOS_LINK_IDLE:
    case SONOS_LINK_SEARCHING: status = "Looking for speakers"; break;
    case SONOS_LINK_NONE_FOUND: status = "No speakers found\ntap to try again"; break;
    case SONOS_LINK_LOST: status = "Reconnecting"; break;
    case SONOS_LINK_NO_WIFI: status = "No Wi-Fi\ntap to try again"; break;
    case SONOS_LINK_OK: break;
    }
    if (status) {
        lv_label_set_text(A.status, status);
        lv_obj_remove_flag(A.status, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(A.title, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(A.artist, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(A.status, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(A.title, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(A.artist, LV_OBJ_FLAG_HIDDEN);
        bool nothing = !n.title[0] && n.state != SONOS_STATE_PLAYING;
        lv_label_set_text(A.title, nothing ? "Nothing playing" : n.title);
        lv_label_set_text(A.artist, n.artist[0] ? n.artist : n.album);  // station name for radio
    }
    set_center();
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, "");
    return l;
}

static lv_obj_t *circle(lv_obj_t *parent, int size)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, size, size);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void build_now(lv_obj_t *root)
{
    lv_obj_t *v = lv_obj_create(root);
    A.now_view = v;
    lv_obj_remove_style_all(v);
    lv_obj_set_size(v, SCREEN, SCREEN);
    lv_obj_set_style_bg_color(v, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
    lv_obj_remove_flag(v, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    A.dial = knob_ui_dial(v, DIAL_SPAN, DIAL_TICKS, 5);

    // Level marker: the lock screen's white dot, riding inside the ticks.
    A.dot = circle(v, 6);
    lv_obj_set_style_bg_color(A.dot, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(A.dot, LV_OPA_COVER, 0);
    lv_obj_add_flag(A.dot, LV_OBJ_FLAG_HIDDEN);

    A.room = label(v, KNOB_UI_FONT_SMALL, lv_color_hex(KNOB_UI_DIM));
    lv_obj_set_width(A.room, 200);
    lv_label_set_long_mode(A.room, LV_LABEL_LONG_DOT);
    lv_obj_align(A.room, LV_ALIGN_TOP_MID, 0, 40);

    // Art, or without art a faint ring with a note in it.
    const int art_y = -18;
    A.art_ring = circle(v, ART);
    lv_obj_set_style_border_width(A.art_ring, 1, 0);
    lv_obj_set_style_border_color(A.art_ring, lv_color_hex(KNOB_UI_FAINT), 0);
    lv_obj_align(A.art_ring, LV_ALIGN_CENTER, 0, art_y);
    A.note = label(A.art_ring, KNOB_UI_FONT, lv_color_hex(KNOB_UI_FAINT));
    lv_label_set_text(A.note, LV_SYMBOL_AUDIO);
    lv_obj_center(A.note);

    A.art = lv_image_create(v);
    lv_obj_align(A.art, LV_ALIGN_CENTER, 0, art_y);
    lv_obj_add_flag(A.art, LV_OBJ_FLAG_HIDDEN);

    A.veil = circle(v, ART);
    lv_obj_set_style_bg_color(A.veil, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(A.veil, LV_OPA_TRANSP, 0);
    lv_obj_align(A.veil, LV_ALIGN_CENTER, 0, art_y);

    A.center = label(v, KNOB_UI_FONT_BIG, lv_color_white());
    lv_obj_align(A.center, LV_ALIGN_CENTER, 0, art_y);

    A.title = label(v, KNOB_UI_FONT, lv_color_white());
    lv_obj_set_width(A.title, 240);
    lv_label_set_long_mode(A.title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_align(A.title, LV_ALIGN_CENTER, 0, 88);

    A.artist = label(v, KNOB_UI_FONT_SMALL, lv_color_hex(KNOB_UI_DIM));
    lv_obj_set_width(A.artist, 210);
    lv_label_set_long_mode(A.artist, LV_LABEL_LONG_DOT);
    lv_obj_align(A.artist, LV_ALIGN_CENTER, 0, 114);

    A.status = label(v, KNOB_UI_FONT_SMALL, lv_color_hex(KNOB_UI_DIM));
    lv_obj_set_width(A.status, 220);
    lv_label_set_long_mode(A.status, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(A.status, 4, 0);
    lv_obj_align(A.status, LV_ALIGN_CENTER, 0, 100);

    show_art();
}

// ---- rooms ----------------------------------------------------------------

static void open_rooms(void)
{
    int sel = -1;
    A.ngroups = sonos_core_get_groups(A.groups, SONOS_MAX_GROUPS, &sel);
    if (A.ngroups == 0) {
        sonos_core_rediscover();
        return;
    }
    static char opts[SONOS_MAX_GROUPS * 66];
    opts[0] = '\0';
    for (int i = 0; i < A.ngroups; i++) {
        if (i) strcat(opts, "\n");
        strcat(opts, A.groups[i].name);
    }

    lv_obj_t *v = lv_obj_create(A.root);
    A.rooms_view = v;
    lv_obj_remove_style_all(v);
    lv_obj_set_size(v, SCREEN, SCREEN);
    lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(v, lv_color_black(), 0);
    lv_obj_remove_flag(v, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    knob_ui_title(v, "Rooms", 0);

    A.roller = knob_ui_menu(v, opts, 5);
    if (sel >= 0) lv_roller_set_selected(A.roller, (uint32_t)sel, LV_ANIM_OFF);

    knob_ui_hint(v, "turn, then tap", 136);

    A.view = VIEW_ROOMS;
}

static void close_rooms(void)
{
    if (A.rooms_view) lv_obj_delete(A.rooms_view);
    A.rooms_view = A.roller = NULL;
    A.view = VIEW_NOW;
    refresh_track();
}

// ---- launcher hooks -------------------------------------------------------

static void tick(lv_timer_t *t)
{
    uint32_t d = atomic_exchange(&A.dirty, 0);
    if (d & SONOS_EVT_ART) take_new_art();
    if (d & (SONOS_EVT_LINK | SONOS_EVT_TRACK)) refresh_track();
    if (d & (SONOS_EVT_VOLUME | SONOS_EVT_LINK)) refresh_volume();
    if (d & SONOS_EVT_LINK && A.view == VIEW_ROOMS) {
        // groups changed under us: rebuild the list
        close_rooms();
        open_rooms();
    }
    set_center();  // cheap; times out the volume number
}

static void sonos_init(void)
{
    sonos_core_set_network_wait(knob_wifi_wait_connected);
}

static void sonos_enter(lv_obj_t *root)
{
    // Started on first use, so its tasks cost no RAM until then.
    sonos_core_start(on_sonos, NULL);
    A.root = root;
    A.view = VIEW_NOW;
    A.ui_volume = -1;
    build_now(root);
    atomic_store(&A.dirty, SONOS_EVT_LINK | SONOS_EVT_TRACK | SONOS_EVT_VOLUME | SONOS_EVT_ART);
    A.timer = lv_timer_create(tick, 100, NULL);
    tick(A.timer);
    sonos_core_set_active(true);
}

static void sonos_leave(void)
{
    sonos_core_set_active(false);
    if (A.timer) lv_timer_delete(A.timer);
    A.timer = NULL;
    // The launcher deletes root (and our objects) after this.
    A.now_view = A.dial = A.dot = A.art = A.art_ring = A.note = A.veil = A.center = NULL;
    A.room = A.title = A.artist = A.status = NULL;
    A.rooms_view = A.roller = NULL;
    A.root = NULL;
}

static bool sonos_input(const knob_input_t *in)
{
    sonos_now_t n;
    sonos_core_get_now(&n);
    bool linked = n.link == SONOS_LINK_OK;

    if (A.view == VIEW_ROOMS) {
        switch (in->kind) {
        case KNOB_IN_ROTATE: {
            uint32_t before = lv_roller_get_selected(A.roller);
            knob_ui_menu_step(A.roller, in->delta);
            if (lv_roller_get_selected(A.roller) != before) knob_haptic_click();
            return true;
        }
        case KNOB_IN_TAP: {
            int cur = (int)lv_roller_get_selected(A.roller);
            if (cur >= 0 && cur < A.ngroups) sonos_core_select_group(A.groups[cur].uuid);
            knob_haptic_click();
            A.art_cur = -1;  // old room's art; new art arrives with the first poll
            show_art();
            A.ui_volume = -1;
            close_rooms();
            return true;
        }
        case KNOB_IN_SWIPE_DOWN:
        case KNOB_IN_SWIPE_RIGHT:
            close_rooms();
            return true;
        default:
            return false;
        }
    }

    switch (in->kind) {
    case KNOB_IN_ROTATE: {
        if (!linked) return true;
        uint32_t t = ms();
        int step = in->delta;
        if (t - A.last_turn_ms < 40) step *= 2;  // spinning fast: move faster
        if (A.ui_volume < 0) A.ui_volume = n.volume;
        int v = A.ui_volume + step;
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        if ((v == 0 || v == 100) && v != A.ui_volume) knob_haptic_click();
        step = v - A.ui_volume;
        A.ui_volume = v;
        A.last_turn_ms = t;
        show_volume(v);
        if (step) sonos_core_volume_step(step);
        set_center();
        return true;
    }
    case KNOB_IN_TAP:
        if (!linked) { sonos_core_rediscover(); return true; }
        knob_haptic_click();
        sonos_core_play_pause();
        return true;
    case KNOB_IN_SWIPE_LEFT:
        if (!linked) return true;
        sonos_core_next();
        A.center_flash = LV_SYMBOL_NEXT;
        A.center_flash_until = ms() + 700;
        set_center();
        return true;
    case KNOB_IN_SWIPE_RIGHT:
        if (!linked) return true;
        sonos_core_previous();
        A.center_flash = LV_SYMBOL_PREV;
        A.center_flash_until = ms() + 700;
        set_center();
        return true;
    case KNOB_IN_SWIPE_UP:
        open_rooms();
        return true;
    default:
        return false;  // swipe down / long press: launcher goes home
    }
}

const knob_app_t app_sonos = {
    .id = "sonos",
    .name = "Sonos",
    .icon = LV_SYMBOL_AUDIO,
    .needs = KNOB_NEEDS_WIFI,
    .accent_rgb = 0xFFFFFF,
    .init = sonos_init,
    .enter = sonos_enter,
    .input = sonos_input,
    .leave = sonos_leave,
};
