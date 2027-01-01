// Sonos app for the knob launcher, in Knob OS's minimal look: black ground,
// a tick dial round the edge, white for what matters, grey for the rest.
//
// Now playing (home of the app):
//   turn            volume (ticks light up round the dial, a dot marks the level)
//   tap             play / pause
//   swipe left      next track
//   swipe right     previous track
//   swipe up        menu: rooms, speakers, volume, input
//   swipe down      back to the launcher (not handled here)
//   long press      back to the launcher (not handled here)
// Menu (four pages, swipe left / right between them, swipe down to go back):
//   Rooms           turn to move, tap to control that room or group
//   Speakers        tap adds a speaker to the group or takes it out,
//                   hold leaves only that speaker
//   Volume          tap a speaker, then turn to set just its level
//   Input           tap plays music (the queue), TV or a line-in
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

// The menu pages are in swipe order.
typedef enum { VIEW_NOW, VIEW_ROOMS, VIEW_SPEAKERS, VIEW_VOLUME, VIEW_INPUT, VIEW_LEVEL } view_t;
#define PAGES 4

typedef enum { ROW_ROOM, ROW_ALL, ROW_SPEAKER, ROW_LEVEL, ROW_MUSIC, ROW_TV, ROW_LINE_IN } row_kind_t;

typedef struct {
    row_kind_t kind;
    char uuid[40];   // group coordinator, speaker or input source
} row_t;

#define MAX_ROWS (SONOS_MAX_SPEAKERS + 2)
#define ROW_TEXT 72

// The list on screen. In PSRAM: internal RAM is scarce.
typedef struct {
    row_t row[MAX_ROWS];
    int n;
    char text[MAX_ROWS * ROW_TEXT];   // what the roller was given
    char next[MAX_ROWS * ROW_TEXT];   // being built
    row_t next_row[MAX_ROWS];
    sonos_speaker_t speakers[SONOS_MAX_SPEAKERS];
    sonos_group_t groups[SONOS_MAX_GROUPS];
} list_t;

static struct {
    atomic_uint dirty;   // sonos_evt_t bits set by the Sonos task

    // UI (valid between enter and leave)
    lv_obj_t *root;
    lv_obj_t *now_view, *dial, *dot, *art, *art_ring, *note, *veil, *center, *room, *title, *artist, *status;
    lv_obj_t *menu_view, *menu_title, *roller, *hint;
    lv_obj_t *level_view, *level_dial, *level_number;
    char level_uuid[40];
    int level;                  // what the dial shows; -1 unknown
    uint32_t level_turn_ms;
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
    list_t *list;
    bool busy;                  // a grouping or input command is under way
    uint32_t busy_regroups, busy_failures;
    uint32_t failed_until;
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
        const char *by = n.artist[0] ? n.artist : n.album;  // station name for radio
        if (n.input == SONOS_INPUT_LINE_IN && A.list) {
            int count = sonos_core_get_speakers(A.list->speakers, SONOS_MAX_SPEAKERS);
            for (int i = 0; i < count; i++)
                if (!strcmp(A.list->speakers[i].uuid, n.input_uuid)) by = A.list->speakers[i].name;
        }
        lv_label_set_text(A.artist, by);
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

// ---- menu: rooms, speakers, input -------------------------------------------

static void put_row(int *n, size_t *len, row_kind_t kind, const char *uuid, bool on, const char *a,
                    const char *b)
{
    list_t *l = A.list;
    if (*n >= MAX_ROWS) return;
    row_t *r = &l->next_row[*n];
    memset(r, 0, sizeof(*r));
    r->kind = kind;
    snprintf(r->uuid, sizeof(r->uuid), "%s", uuid);
    char line[ROW_TEXT];
    snprintf(line, sizeof(line), "%s%s%s", on ? LV_SYMBOL_OK "  " : "", a, b);
    *len += (size_t)snprintf(l->next + *len, sizeof(l->next) - *len, "%s%s", *n ? "\n" : "", line);
    (*n)++;
}

// Build the current page's rows. Returns the row to highlight at first.
static int build_rows(int *count)
{
    list_t *l = A.list;
    int n = 0, first = 0;
    size_t len = 0;
    l->next[0] = '\0';
    sonos_now_t now;
    sonos_core_get_now(&now);

    if (A.view == VIEW_ROOMS) {
        int sel = -1;
        int g = sonos_core_get_groups(l->groups, SONOS_MAX_GROUPS, &sel);
        for (int i = 0; i < g; i++) put_row(&n, &len, ROW_ROOM, l->groups[i].uuid, false, l->groups[i].name, "");
        if (sel >= 0) first = sel;
    } else {
        int c = sonos_core_get_speakers(l->speakers, SONOS_MAX_SPEAKERS);
        if (A.view == VIEW_SPEAKERS) {
            bool all = c > 0;
            for (int i = 0; i < c; i++) all &= l->speakers[i].in_group;
            if (c > 1) put_row(&n, &len, ROW_ALL, "", all, "All speakers", "");
            for (int i = 0; i < c; i++)
                put_row(&n, &len, ROW_SPEAKER, l->speakers[i].uuid, l->speakers[i].in_group, l->speakers[i].name, "");
            first = c > 1 ? 1 : 0;
        } else if (A.view == VIEW_VOLUME) {
            for (int i = 0; i < c; i++) {
                const sonos_speaker_t *sp = &l->speakers[i];
                if (!sp->in_group) continue;
                char level[16] = "";
                if (sp->volume >= 0) snprintf(level, sizeof(level), "   %d", sp->volume);
                put_row(&n, &len, ROW_LEVEL, sp->uuid, false, sp->name, level);
            }
        } else if (c > 0) {
            if (now.input == SONOS_INPUT_MUSIC) first = n;
            put_row(&n, &len, ROW_MUSIC, "", now.input == SONOS_INPUT_MUSIC, "Music", "");
            // A soundbar's TV can only play on a group that includes it.
            for (int i = 0; i < c; i++) {
                const sonos_speaker_t *sp = &l->speakers[i];
                if (!sp->tv || !sp->in_group) continue;
                bool on = now.input == SONOS_INPUT_TV && !strcmp(now.input_uuid, sp->uuid);
                if (on) first = n;
                put_row(&n, &len, ROW_TV, sp->uuid, on, "TV", "");
            }
            // Any speaker's line-in can be played on any group.
            for (int i = 0; i < c; i++) {
                const sonos_speaker_t *sp = &l->speakers[i];
                if (!sp->line_in) continue;
                bool on = now.input == SONOS_INPUT_LINE_IN && !strcmp(now.input_uuid, sp->uuid);
                if (on) first = n;
                put_row(&n, &len, ROW_LINE_IN, sp->uuid, on, "Line-in: ", sp->name);
            }
        }
    }
    *count = n;
    return first;
}

static void refresh_hint(void)
{
    if (!A.hint) return;
    const char *text = "turn, then tap";
    if (ms() < A.failed_until) text = "The speaker said no";
    else if (A.busy) text = A.view == VIEW_INPUT ? "Switching..." : "Grouping...";
    else if (A.view == VIEW_VOLUME) text = "tap to adjust one";
    else if (A.view == VIEW_SPEAKERS) text = "tap to add or remove\nhold for only this one";
    if (strcmp(lv_label_get_text(A.hint), text)) lv_label_set_text(A.hint, text);
}

// Rebuild the list if anything in it changed, keeping the highlighted row.
static void refresh_menu(bool fresh)
{
    if (!A.menu_view) return;
    list_t *l = A.list;
    int n = 0;
    int first = build_rows(&n);

    sonos_now_t now;
    sonos_core_get_now(&now);
    const char *title = A.view == VIEW_ROOMS ? "Rooms" : now.group_name[0] ? now.group_name : "Sonos";
    char head[80];
    const char *what = A.view == VIEW_INPUT      ? "Input: "
                       : A.view == VIEW_SPEAKERS ? "Group: "
                       : A.view == VIEW_VOLUME   ? "Volume: "
                                                 : "";
    snprintf(head, sizeof(head), "%s%s", what, title);
    lv_label_set_text(A.menu_title, head);

    if (fresh || n != l->n || strcmp(l->next, l->text) || memcmp(l->next_row, l->row, sizeof(row_t) * (size_t)n)) {
        if (!fresh && l->n > 0) {
            int cur = (int)lv_roller_get_selected(A.roller);
            for (int i = 0; cur < l->n && i < n; i++)
                if (!memcmp(&l->next_row[i], &l->row[cur], sizeof(row_t))) { first = i; break; }
        }
        memcpy(l->row, l->next_row, sizeof(row_t) * (size_t)n);
        strcpy(l->text, l->next);
        l->n = n;
        lv_roller_set_options(A.roller, l->text, LV_ROLLER_MODE_NORMAL);
        lv_roller_set_selected(A.roller, (uint32_t)first, LV_ANIM_OFF);
    }
    refresh_hint();
}

// ---- one speaker's volume ----------------------------------------------------

static void show_level(void)
{
    knob_ui_dial_light(A.level_dial, 0, A.level < 0 ? -1 : A.level * (DIAL_TICKS - 1) / 100);
    char buf[12];
    if (A.level < 0) snprintf(buf, sizeof(buf), "--");
    else snprintf(buf, sizeof(buf), "%d", A.level);
    lv_label_set_text(A.level_number, buf);
}

static void close_level(void)
{
    if (!A.level_view) return;
    lv_obj_delete(A.level_view);
    A.level_view = A.level_dial = A.level_number = NULL;
    A.view = VIEW_VOLUME;
    refresh_menu(false);
}

// Follow the speaker, unless the knob moved it just now.
static void refresh_level(void)
{
    if (!A.level_view) return;
    int c = sonos_core_get_speakers(A.list->speakers, SONOS_MAX_SPEAKERS);
    for (int i = 0; i < c; i++) {
        const sonos_speaker_t *sp = &A.list->speakers[i];
        if (strcmp(sp->uuid, A.level_uuid) || !sp->in_group) continue;
        if (ms() - A.level_turn_ms > 1500 || A.level < 0) A.level = sp->volume;
        show_level();
        return;
    }
    close_level();  // it left the group
}

static void open_level(const char *uuid)
{
    int c = sonos_core_get_speakers(A.list->speakers, SONOS_MAX_SPEAKERS);
    const sonos_speaker_t *sp = NULL;
    for (int i = 0; i < c && !sp; i++)
        if (!strcmp(A.list->speakers[i].uuid, uuid)) sp = &A.list->speakers[i];
    if (!sp) return;
    snprintf(A.level_uuid, sizeof(A.level_uuid), "%s", uuid);
    A.level = sp->volume;
    A.level_turn_ms = ms() - 10000;

    lv_obj_t *v = lv_obj_create(A.root);
    A.level_view = v;
    lv_obj_remove_style_all(v);
    lv_obj_set_size(v, SCREEN, SCREEN);
    lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(v, lv_color_black(), 0);
    lv_obj_remove_flag(v, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    A.level_dial = knob_ui_dial(v, DIAL_SPAN, DIAL_TICKS, 5);
    lv_obj_t *name = label(v, KNOB_UI_FONT, lv_color_white());
    lv_obj_set_width(name, 220);
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_label_set_text(name, sp->name);
    lv_obj_align(name, LV_ALIGN_CENTER, 0, -56);
    A.level_number = label(v, KNOB_UI_FONT_BIG, lv_color_white());
    lv_obj_align(A.level_number, LV_ALIGN_CENTER, 0, 0);
    knob_ui_hint(v, "turn, tap when done", 60);

    A.view = VIEW_LEVEL;
    show_level();
}

static bool level_input(const knob_input_t *in)
{
    switch (in->kind) {
    case KNOB_IN_ROTATE: {
        uint32_t t = ms();
        int step = in->delta;
        if (t - A.level_turn_ms < 40) step *= 2;
        if (A.level < 0) return true;  // not read yet
        int v = A.level + step;
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        if (v == A.level) return true;
        if (v == 0 || v == 100) knob_haptic_click();
        sonos_core_speaker_volume_step(A.level_uuid, v - A.level);
        A.level = v;
        A.level_turn_ms = t;
        show_level();
        return true;
    }
    case KNOB_IN_TAP:
    case KNOB_IN_SWIPE_DOWN:
    case KNOB_IN_SWIPE_RIGHT:
        knob_haptic_click();
        close_level();
        return true;
    default:
        return false;
    }
}

static void close_menu(void)
{
    sonos_core_watch_volumes(false);
    if (A.level_view) lv_obj_delete(A.level_view);
    A.level_view = A.level_dial = A.level_number = NULL;
    if (A.menu_view) lv_obj_delete(A.menu_view);
    A.menu_view = A.menu_title = A.roller = A.hint = NULL;
    A.view = VIEW_NOW;
    refresh_track();
}

static void open_page(view_t page)
{
    sonos_group_t one;
    int sel = -1;
    if (!A.list || sonos_core_get_groups(&one, 1, &sel) == 0) {
        sonos_core_rediscover();
        return;
    }
    if (A.menu_view) lv_obj_delete(A.menu_view);
    A.view = page;
    if (page == VIEW_INPUT) sonos_core_probe_inputs();
    sonos_core_watch_volumes(page == VIEW_VOLUME);

    lv_obj_t *v = lv_obj_create(A.root);
    A.menu_view = v;
    lv_obj_remove_style_all(v);
    lv_obj_set_size(v, SCREEN, SCREEN);
    lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(v, lv_color_black(), 0);
    lv_obj_remove_flag(v, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    A.menu_title = knob_ui_title(v, "", 0);
    lv_obj_set_width(A.menu_title, 200);
    lv_label_set_long_mode(A.menu_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(A.menu_title, LV_TEXT_ALIGN_CENTER, 0);

    // Which of the three pages this is.
    lv_obj_t *dots = knob_ui_dots(v, PAGES, -112);
    for (int i = 0; i < PAGES; i++)
        lv_obj_set_style_bg_opa(lv_obj_get_child(dots, i), i == (int)page - VIEW_ROOMS ? LV_OPA_COVER : LV_OPA_TRANSP, 0);

    A.roller = knob_ui_menu(v, " ", 5);
    A.hint = knob_ui_hint(v, "", 126);
    refresh_menu(true);
}

static void start_busy(void)
{
    sonos_now_t n;
    sonos_core_get_now(&n);
    A.busy = true;
    A.busy_regroups = n.regroups;
    A.busy_failures = n.failures;
    A.failed_until = 0;
    refresh_hint();
}

// Has the speaker answered the last grouping or input command?
static void check_busy(void)
{
    if (!A.busy) return;
    sonos_now_t n;
    sonos_core_get_now(&n);
    if (n.regroups == A.busy_regroups) return;
    A.busy = false;
    if (n.failures != A.busy_failures) A.failed_until = ms() + 2500;
    else if (A.view == VIEW_INPUT) close_menu();  // show what's playing now
}

static void tap_row(bool hold)
{
    int cur = (int)lv_roller_get_selected(A.roller);
    if (cur < 0 || cur >= A.list->n) return;
    row_t r = A.list->row[cur];

    if (hold) {
        if (A.view != VIEW_SPEAKERS || r.kind != ROW_SPEAKER || A.busy) return;
        knob_haptic_click();
        start_busy();
        sonos_core_group_only(r.uuid);
        return;
    }
    if (r.kind == ROW_ROOM) {
        sonos_core_select_group(r.uuid);
        knob_haptic_click();
        A.art_cur = -1;  // old room's art; new art arrives with the first poll
        show_art();
        A.ui_volume = -1;
        close_menu();
        return;
    }
    if (r.kind == ROW_LEVEL) {
        knob_haptic_click();
        open_level(r.uuid);
        return;
    }
    if (A.busy) return;
    knob_haptic_click();
    start_busy();
    switch (r.kind) {
    case ROW_ALL: sonos_core_group_all(); break;
    case ROW_SPEAKER: sonos_core_toggle_speaker(r.uuid); break;
    case ROW_MUSIC: sonos_core_set_input(SONOS_INPUT_MUSIC, ""); break;
    case ROW_TV: sonos_core_set_input(SONOS_INPUT_TV, r.uuid); break;
    case ROW_LINE_IN: sonos_core_set_input(SONOS_INPUT_LINE_IN, r.uuid); break;
    case ROW_ROOM:
    case ROW_LEVEL: break;
    }
}

static bool menu_input(const knob_input_t *in)
{
    switch (in->kind) {
    case KNOB_IN_ROTATE: {
        uint32_t before = lv_roller_get_selected(A.roller);
        knob_ui_menu_step(A.roller, in->delta);
        if (lv_roller_get_selected(A.roller) != before) knob_haptic_click();
        return true;
    }
    case KNOB_IN_TAP:
        tap_row(false);
        return true;
    case KNOB_IN_LONG_PRESS:
        if (A.view != VIEW_SPEAKERS) return false;
        tap_row(true);
        return true;
    case KNOB_IN_SWIPE_LEFT:
        if (A.view < VIEW_INPUT) open_page(A.view + 1);
        return true;
    case KNOB_IN_SWIPE_RIGHT:
        if (A.view > VIEW_ROOMS) open_page(A.view - 1);
        else close_menu();
        return true;
    case KNOB_IN_SWIPE_DOWN:
        close_menu();
        return true;
    default:
        return false;
    }
}

// ---- launcher hooks -------------------------------------------------------

static void tick(lv_timer_t *t)
{
    uint32_t d = atomic_exchange(&A.dirty, 0);
    if (d & SONOS_EVT_ART) take_new_art();
    if (d & (SONOS_EVT_LINK | SONOS_EVT_TRACK)) refresh_track();
    if (d & (SONOS_EVT_VOLUME | SONOS_EVT_LINK)) refresh_volume();
    if (d & (SONOS_EVT_LINK | SONOS_EVT_SPEAKERS)) {
        check_busy();
        if (d & SONOS_EVT_SPEAKERS) refresh_track();
        refresh_menu(false);
        refresh_level();
    }
    refresh_hint();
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
    if (!A.list) A.list = heap_caps_calloc(1, sizeof(list_t), MALLOC_CAP_SPIRAM);
    A.busy = false;
    A.failed_until = 0;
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
    A.menu_view = A.menu_title = A.roller = A.hint = NULL;
    A.level_view = A.level_dial = A.level_number = NULL;
    sonos_core_watch_volumes(false);
    A.root = NULL;
}

static bool sonos_input(const knob_input_t *in)
{
    sonos_now_t n;
    sonos_core_get_now(&n);
    bool linked = n.link == SONOS_LINK_OK;

    if (A.view == VIEW_LEVEL) return level_input(in);
    if (A.view != VIEW_NOW) return menu_input(in);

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
        open_page(VIEW_ROOMS);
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
