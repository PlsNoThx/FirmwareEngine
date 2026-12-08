// Sonos app for the knob launcher.
//
// Now playing (home of the app):
//   turn            volume (the ring around the edge)
//   tap             play / pause
//   swipe left      next track
//   swipe right     previous track
//   swipe up        rooms
//   swipe down      back to the launcher (not handled here)
//   long press      back to the launcher (not handled here)
// Rooms:
//   turn to move, tap to pick, swipe down or right to go back.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "knob_app.h"
#include "sonos_core.h"

#define ACCENT_RGB 0xF2A65A  // warm amber
#define SCREEN 360

// Fonts: use the bigger Montserrat sizes if the launcher's sdkconfig enables
// them (CONFIG_LV_FONT_MONTSERRAT_xx), else fall back to the default.
#if LV_FONT_MONTSERRAT_48
#define FONT_HUGE (&lv_font_montserrat_48)
#elif LV_FONT_MONTSERRAT_32
#define FONT_HUGE (&lv_font_montserrat_32)
#else
#define FONT_HUGE LV_FONT_DEFAULT
#endif
#if LV_FONT_MONTSERRAT_22
#define FONT_TITLE (&lv_font_montserrat_22)
#elif LV_FONT_MONTSERRAT_20
#define FONT_TITLE (&lv_font_montserrat_20)
#else
#define FONT_TITLE LV_FONT_DEFAULT
#endif
#if LV_FONT_MONTSERRAT_16
#define FONT_BODY (&lv_font_montserrat_16)
#else
#define FONT_BODY LV_FONT_DEFAULT
#endif
#if LV_FONT_MONTSERRAT_14
#define FONT_SMALL (&lv_font_montserrat_14)
#else
#define FONT_SMALL LV_FONT_DEFAULT
#endif

typedef enum { VIEW_NOW, VIEW_ROOMS } view_t;

static struct {
    atomic_uint dirty;   // sonos_evt_t bits set by the Sonos task

    // UI (valid between enter and leave)
    lv_obj_t *root;
    lv_obj_t *now_view, *art, *arc, *center, *room, *title, *artist, *status;
    lv_obj_t *rooms_view, *roller;
    lv_timer_t *timer;
    view_t view;

    // album art survives leave/enter so returning to the app is instant
    uint16_t *art_px[2];
    lv_image_dsc_t art_dsc[2];
    int art_cur;                // which slot is shown, -1 = none

    int ui_volume;              // what the ring shows; -1 unknown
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

// ---- now playing view ---------------------------------------------------

// Darken the art so white text stays readable: ~60% at the top, ~27% at the bottom.
static void shade_art(uint16_t *px)
{
    for (int y = 0; y < SCREEN; y++) {
        uint32_t f = 154 - (uint32_t)y * 84 / SCREEN;  // /256
        uint16_t *row = px + y * SCREEN;
        for (int x = 0; x < SCREEN; x++) {
            uint16_t c = row[x];
            uint32_t r = ((c >> 11) & 0x1F) * f >> 8;
            uint32_t g = ((c >> 5) & 0x3F) * f >> 8;
            uint32_t b = (c & 0x1F) * f >> 8;
            row[x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

static void show_art(void)
{
    if (!A.art) return;
    if (A.art_cur < 0) {
        lv_obj_add_flag(A.art, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_image_dsc_t *d = &A.art_dsc[A.art_cur];
    lv_image_cache_drop(d);
    lv_image_set_src(A.art, d);
    lv_obj_remove_flag(A.art, LV_OBJ_FLAG_HIDDEN);
}

static void take_new_art(void)
{
    uint16_t *px;
    if (!sonos_core_take_art(&px)) return;
    int slot = A.art_cur == 0 ? 1 : 0;
    if (A.art_px[slot]) {
        lv_image_cache_drop(&A.art_dsc[slot]);
        heap_caps_free(A.art_px[slot]);
        A.art_px[slot] = NULL;
    }
    if (px) {
        shade_art(px);
        A.art_px[slot] = px;
        A.art_dsc[slot] = (lv_image_dsc_t){
            .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                       .w = SCREEN, .h = SCREEN, .stride = SCREEN * 2},
            .data_size = SCREEN * SCREEN * 2,
            .data = (const uint8_t *)px,
        };
        A.art_cur = slot;
    } else {
        A.art_cur = -1;
    }
    show_art();
    // free the old slot now that it's off screen
    int old = slot == 0 ? 1 : 0;
    if (A.art_px[old] && old != A.art_cur) {
        lv_image_cache_drop(&A.art_dsc[old]);
        heap_caps_free(A.art_px[old]);
        A.art_px[old] = NULL;
    }
}

static void set_center_text(void)
{
    if (!A.center) return;
    sonos_now_t n;
    sonos_core_get_now(&n);
    uint32_t t = ms();
    if (t - A.last_turn_ms < 1200 && A.ui_volume >= 0) {
        lv_label_set_text_fmt(A.center, "%d", A.ui_volume);
    } else if (A.center_flash && t < A.center_flash_until) {
        lv_label_set_text(A.center, A.center_flash);
    } else if (n.link != SONOS_LINK_OK) {
        lv_label_set_text(A.center, "");
    } else if (n.state == SONOS_STATE_PLAYING || n.state == SONOS_STATE_TRANSITIONING) {
        lv_label_set_text(A.center, LV_SYMBOL_PAUSE);
    } else {
        lv_label_set_text(A.center, LV_SYMBOL_PLAY);
    }
}

static void refresh_volume(void)
{
    if (!A.arc) return;
    sonos_now_t n;
    sonos_core_get_now(&n);
    // Trust our own number while the knob is moving; the speaker catches up.
    if (ms() - A.last_turn_ms > 1500 || A.ui_volume < 0) A.ui_volume = n.link == SONOS_LINK_OK ? n.volume : -1;
    lv_arc_set_value(A.arc, A.ui_volume < 0 ? 0 : A.ui_volume);
    lv_obj_set_style_arc_color(A.arc, n.muted ? lv_color_hex(0x707070) : lv_color_white(), LV_PART_INDICATOR);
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
    case SONOS_LINK_SEARCHING: status = "Looking for Sonos..."; break;
    case SONOS_LINK_NONE_FOUND: status = "No Sonos found.\nCheck Wi-Fi, then tap to try again."; break;
    case SONOS_LINK_LOST: status = "Lost the speaker.\nReconnecting..."; break;
    case SONOS_LINK_NO_WIFI: status = "No Wi-Fi.\nCheck Settings, then tap to try again."; break;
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
        // artist, falling back to album / station
        const char *sub = n.artist[0] ? n.artist : n.album;
        lv_label_set_text(A.artist, sub);
    }
    set_center_text();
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

static void build_now(lv_obj_t *root)
{
    lv_obj_t *v = lv_obj_create(root);
    A.now_view = v;
    lv_obj_remove_style_all(v);
    lv_obj_set_size(v, SCREEN, SCREEN);
    lv_obj_remove_flag(v, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    // no art yet: a soft vertical gradient in the accent colour
    lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(v, lv_color_hex(0x3A2A1C), 0);
    lv_obj_set_style_bg_grad_color(v, lv_color_hex(0x0A0806), 0);
    lv_obj_set_style_bg_grad_dir(v, LV_GRAD_DIR_VER, 0);

    A.art = lv_image_create(v);
    lv_obj_set_pos(A.art, 0, 0);
    lv_obj_add_flag(A.art, LV_OBJ_FLAG_HIDDEN);

    // Volume ring: 270 degrees, gap at the bottom.
    A.arc = lv_arc_create(v);
    lv_obj_set_size(A.arc, SCREEN - 12, SCREEN - 12);
    lv_obj_center(A.arc);
    lv_arc_set_rotation(A.arc, 135);
    lv_arc_set_bg_angles(A.arc, 0, 270);
    lv_arc_set_range(A.arc, 0, 100);
    lv_arc_set_value(A.arc, 0);
    lv_obj_remove_flag(A.arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(A.arc, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_width(A.arc, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(A.arc, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(A.arc, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_arc_color(A.arc, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(A.arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(A.arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(A.arc, 0, LV_PART_KNOB);

    A.room = label(v, FONT_BODY, lv_color_hex(ACCENT_RGB));
    lv_obj_set_width(A.room, 220);
    lv_label_set_long_mode(A.room, LV_LABEL_LONG_DOT);
    lv_obj_align(A.room, LV_ALIGN_TOP_MID, 0, 52);

    A.center = label(v, FONT_HUGE, lv_color_white());
    lv_obj_align(A.center, LV_ALIGN_CENTER, 0, -24);

    A.title = label(v, FONT_TITLE, lv_color_white());
    lv_obj_set_width(A.title, 250);
    lv_label_set_long_mode(A.title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_align(A.title, LV_ALIGN_CENTER, 0, 50);

    A.artist = label(v, FONT_BODY, lv_color_hex(0xC8C8C8));
    lv_obj_set_width(A.artist, 230);
    lv_label_set_long_mode(A.artist, LV_LABEL_LONG_DOT);
    lv_obj_align(A.artist, LV_ALIGN_CENTER, 0, 82);

    A.status = label(v, FONT_BODY, lv_color_hex(0xDDDDDD));
    lv_obj_set_width(A.status, 240);
    lv_label_set_long_mode(A.status, LV_LABEL_LONG_WRAP);
    lv_obj_align(A.status, LV_ALIGN_CENTER, 0, 60);

    show_art();
}

// ---- rooms view ---------------------------------------------------------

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
    lv_obj_set_style_bg_color(v, lv_color_hex(0x0A0806), 0);
    lv_obj_remove_flag(v, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *h = label(v, FONT_BODY, lv_color_hex(ACCENT_RGB));
    lv_label_set_text(h, "Rooms");
    lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 40);

    A.roller = lv_roller_create(v);
    lv_roller_set_options(A.roller, opts, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(A.roller, 5);
    lv_obj_set_width(A.roller, 280);
    lv_obj_center(A.roller);
    lv_obj_remove_flag(A.roller, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(A.roller, FONT_TITLE, 0);
    lv_obj_set_style_text_align(A.roller, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_opa(A.roller, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(A.roller, 0, 0);
    lv_obj_set_style_text_color(A.roller, lv_color_hex(0x8A8A8A), 0);
    lv_obj_set_style_bg_color(A.roller, lv_color_hex(ACCENT_RGB), LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(A.roller, LV_OPA_COVER, LV_PART_SELECTED);
    lv_obj_set_style_text_color(A.roller, lv_color_hex(0x1A1208), LV_PART_SELECTED);
    lv_obj_set_style_radius(A.roller, 22, LV_PART_SELECTED);
    if (sel >= 0) lv_roller_set_selected(A.roller, (uint32_t)sel, LV_ANIM_OFF);

    lv_obj_t *hint = label(v, FONT_SMALL, lv_color_hex(0x8A8A8A));
    lv_label_set_text(hint, "turn, then tap");
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -40);

    A.view = VIEW_ROOMS;
}

static void close_rooms(void)
{
    if (A.rooms_view) lv_obj_delete(A.rooms_view);
    A.rooms_view = A.roller = NULL;
    A.view = VIEW_NOW;
    refresh_track();
}

// ---- launcher hooks -----------------------------------------------------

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
    set_center_text();  // cheap; handles the volume number timing out
}

static void sonos_init(void)
{
    sonos_core_set_network_wait(knob_wifi_wait_connected);
    sonos_core_start(on_sonos, NULL);
}

static void sonos_enter(lv_obj_t *root)
{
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
    A.now_view = A.art = A.arc = A.center = A.room = A.title = A.artist = A.status = NULL;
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
            int cur = (int)lv_roller_get_selected(A.roller) + in->delta;
            if (cur < 0) cur = 0;
            if (cur >= A.ngroups) cur = A.ngroups - 1;
            if ((uint32_t)cur != lv_roller_get_selected(A.roller)) knob_haptic_click();
            lv_roller_set_selected(A.roller, (uint32_t)cur, LV_ANIM_ON);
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
        lv_arc_set_value(A.arc, v);
        if (step) sonos_core_volume_step(step);
        set_center_text();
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
        set_center_text();
        return true;
    case KNOB_IN_SWIPE_RIGHT:
        if (!linked) return true;
        sonos_core_previous();
        A.center_flash = LV_SYMBOL_PREV;
        A.center_flash_until = ms() + 700;
        set_center_text();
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
    .accent_rgb = ACCENT_RGB,
    .init = sonos_init,
    .enter = sonos_enter,
    .input = sonos_input,
    .leave = sonos_leave,
};
