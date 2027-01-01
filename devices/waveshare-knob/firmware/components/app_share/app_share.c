/*
 * app_share - controls Bluetooth audio sharing, which runs on the knob's second
 * ESP32 (../../audio-splitter). This app is only the remote: it talks to that
 * chip over the wires between the two (protocol: see hub.c there).
 *
 * Status page, with the same gestures as Sonos:
 *   turn              volume of both Bluetooth speakers
 *   tap               play / pause (the menu while no phone is connected)
 *   swipe left/right  next / previous track
 *   swipe up          menu
 * In the menu: turn to move, tap to choose, swipe down to go back. The audio chip
 * only searches for speakers when asked: its radio would otherwise drown weak Wi-Fi.
 * The serial port and timer exist only while the app is open.
 *
 * Knob OS carries a copy of that chip's firmware. If the chip runs another
 * version, the menu offers to send it over (protocol: chip_ota.h there).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "chip_ota.h"
#include "driver/uart.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_timer.h"
#include "knob_app.h"
#include "knob_ui.h"

#define ACCENT 0x5B8CC0
#define LINK_UART UART_NUM_1
#define TX_PIN 38
#define RX_PIN 48
#define POLL_MS 100
#define ASK_MS 1000
#define LOST_MS 3000
#define SPEAKERS 2

typedef enum { P_STATUS, P_MENU, P_DELAY, P_VOLUME, P_FORGET, P_UPDATE,
               P_LEVELS, P_LEVEL, P_SPLIT, P_CLIPS } page_t;
typedef enum { M_FIND, M_LEVEL, M_SPLIT, M_CLIPS, M_RESYNC, M_DELAY, M_VOLUME, M_FORGET, M_BT_OFF, M_BT_ON, M_UPDATE, M_COUNT } item_t;
static const char *const ITEM_NAMES[M_COUNT] = {
    "Find speakers", "Speaker volume", "Stereo split", "Test sounds", "Resync speakers", "Jack delay", "Jack volume", "Forget speakers",
    "Bluetooth off", "Bluetooth on", "Update audio chip",
};
/* in the order of the audio chip's clips.h, which counts from 1 */
#define CLIP_NAMES "Left and right\nSync clicks\nBass to treble\nShort tune"
#define BOTH SPEAKERS      /* which speaker: 0, 1 or both */
#define SPLITS 3           /* off, speaker 1 left, speaker 1 right */
#define DIAL_TICKS 51      /* the volume gauge, as in Sonos: a tick every 2% */
#define TURN_MS 1500       /* our own value counts this long after a turn */
#define RADIO_OFF 2        /* the status line's "scanning" field */
#define RESTART_MS 15000   /* how long the audio chip may take to come back */

typedef enum { U_NONE, U_SENDING, U_SENT, U_FAILED } update_t;
/* Shared with send_task, which outlives nothing: leave() waits for it. */
static volatile update_t s_update;
static volatile int s_percent;
static volatile bool s_cancel;

static struct {
    lv_obj_t *root, *page, *menu, *big, *dial;
    lv_obj_t *phone, *speaker[SPEAKERS], *hint;
    lv_timer_t *timer;
    page_t cur;
    int menu_sel;
    item_t items[M_COUNT];  /* what the open menu lists */
    int n_items;
    char line[240];
    size_t len;
    int64_t asked_ms, heard_ms, entered_ms;
    /* last status from the audio chip */
    bool known;
    int phone_state, scanning, delay, volume, state[SPEAKERS];
    char name[SPEAKERS][32];
    char version[32];   /* empty: too old to be updated from here */
    int split, clip, vol[SPEAKERS], playing;   /* vol, playing: -1 = can't be controlled */
    /* what is being set here */
    int level_of;           /* P_LEVEL: 0, 1 or BOTH */
    char levels[128];       /* P_LEVELS: the rows on screen */
    int64_t turned_ms, split_ms, flash_ms;
    const char *flash;      /* shown for a moment after next / previous */
    int64_t sent_ms;
} S;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static void send(const char *cmd)
{
    uart_write_bytes(LINK_UART, cmd, strlen(cmd));
    uart_write_bytes(LINK_UART, "\n", 1);
}

/* The audio firmware in this build; NULL if it was built without. */
static const uint8_t *audio_image(uint32_t *size)
{
#ifdef HAVE_AUDIO_CHIP_BIN
    extern const uint8_t start[] asm("_binary_audio_chip_bin_start");
    extern const uint8_t end[] asm("_binary_audio_chip_bin_end");
    *size = (uint32_t)(end - start);
    return start;
#else
    *size = 0;
    return NULL;
#endif
}

static bool same_version(void)
{
    uint32_t size;
    const uint8_t *image = audio_image(&size);
    if (!image) return true;
    esp_app_desc_t desc;
    memcpy(&desc, image + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), sizeof desc);
    return !strncmp(desc.version, S.version, sizeof S.version - 1);
}

static bool update_offered(void) { return S.known && S.version[0] && !same_version(); }

static int io_read(void *ctx, uint8_t *buf, int len, int ms)
{
    return uart_read_bytes(LINK_UART, buf, len, pdMS_TO_TICKS(ms));
}
static void io_write(void *ctx, const void *buf, int len) { uart_write_bytes(LINK_UART, buf, len); }
static void io_flush(void *ctx) { uart_flush_input(LINK_UART); }

static void send_task(void *arg)
{
    static uint8_t frame[CHIP_OTA_FRAME];
    const chip_ota_io_t io = {io_read, io_write, io_flush, NULL};
    uint32_t size;
    const uint8_t *image = audio_image(&size);
    bool ok = image && chip_ota_send(&io, image, size, frame, &s_percent, &s_cancel);
    s_update = ok ? U_SENT : U_FAILED;   /* last: leave() may go on now */
    vTaskDelete(NULL);
}

static void start_update(void)
{
    s_percent = 0;
    s_cancel = false;
    S.sent_ms = 0;
    s_update = U_SENDING;
    if (xTaskCreate(send_task, "audio_ota", 4096, NULL, 5, NULL) != pdPASS) s_update = U_FAILED;
}

/* The next tab-separated field; empty once the line is used up. */
static const char *field(char **p)
{
    const char *f = *p ? strsep(p, "\t") : "";
    return f ? f : "";
}

static bool parse(char *line)
{
    char *p = line;
    if (strcmp(field(&p), "S")) return false;
    S.phone_state = atoi(field(&p));
    S.scanning = atoi(field(&p));
    S.delay = atoi(field(&p));
    S.volume = atoi(field(&p));
    for (int i = 0; i < SPEAKERS; i++) {
        S.state[i] = atoi(field(&p));
        strlcpy(S.name[i], field(&p), sizeof S.name[i]);
    }
    strlcpy(S.version, field(&p), sizeof S.version);
    int split = atoi(field(&p));
    if (now_ms() - S.split_ms > TURN_MS) S.split = split >= 0 && split < SPLITS ? split : 0;
    S.clip = atoi(field(&p));
    for (int i = 0; i < SPEAKERS; i++) {
        const char *v = field(&p);
        if (now_ms() - S.turned_ms > TURN_MS) S.vol[i] = *v ? atoi(v) : -1;
    }
    const char *playing = field(&p);
    S.playing = *playing ? atoi(playing) : -1;
    return true;
}

static bool connected(int i) { return S.state[i] >= 3; }

/* The level of speaker `of`, or the louder one's for BOTH; -1 if not known. */
static int level(int of)
{
    if (of != BOTH) return connected(of) ? S.vol[of] : -1;
    int v = -1;
    for (int i = 0; i < SPEAKERS; i++)
        if (connected(i) && S.vol[i] > v) v = S.vol[i];
    return v;
}

static void change_level(int of, int delta)
{
    static int64_t last;
    int64_t now = now_ms();
    int step = delta * (now - last < 40 ? 4 : 2);   /* spinning fast moves faster */
    last = now;
    char cmd[32];   /* sent even if the level is unknown: the speaker may still take it */
    snprintf(cmd, sizeof cmd, "bt %d %d", of, step);
    send(cmd);
    S.turned_ms = now;
    for (int i = 0; i < SPEAKERS; i++) {
        if ((of != BOTH && of != i) || S.vol[i] < 0) continue;
        S.vol[i] += step;
        if (S.vol[i] < 0) S.vol[i] = 0;
        if (S.vol[i] > 100) S.vol[i] = 100;
    }
    if (level(of) == 0 || level(of) == 100) knob_haptic_click();
}

static void set_dial(int v) { knob_ui_dial_light(S.dial, 0, v < 0 ? -1 : v * (DIAL_TICKS - 1) / 100); }

static const char *speaker_name(int i) { return S.name[i][0] ? S.name[i] : i ? "Speaker 2" : "Speaker 1"; }

/* "L" or "R" in split mode, else "". */
static const char *side(int i) { return !S.split ? "" : (i == 0) == (S.split == 1) ? "L" : "R"; }

/* Speaker volume, as in Sonos: both, then each one, with its level. */
static void refresh_levels(void)
{
    char text[sizeof S.levels];
    size_t n = 0;
    for (int row = 0; row <= SPEAKERS; row++) {
        int of = row ? row - 1 : BOTH, v = level(of);
        char num[12] = "-";
        if (v >= 0) snprintf(num, sizeof num, "%d", v);
        const char *name = of == BOTH ? "Both speakers" : speaker_name(of);
        int len = strlen(name);
        if (len > 20) for (len = 20; (name[len] & 0xC0) == 0x80; len--) {}   /* never half a letter */
        n += snprintf(text + n, sizeof text - n, "%s%.*s   %s", row ? "\n" : "", len, name, num);
    }
    if (!strcmp(text, S.levels)) return;
    strcpy(S.levels, text);
    uint32_t sel = lv_roller_get_selected(S.menu);
    lv_roller_set_options(S.menu, text, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_selected(S.menu, sel, LV_ANIM_OFF);
}

static void refresh(void)
{
    bool lost = now_ms() - (S.known ? S.heard_ms : S.entered_ms) > LOST_MS;
    if (S.cur == P_STATUS) {
        if (lost || !S.known) {
            lv_label_set_text(S.phone, lost ? "No answer from\nthe audio chip" : "Connecting...");
            for (int i = 0; i < SPEAKERS; i++) lv_label_set_text(S.speaker[i], "");
            set_dial(-1);
            lv_label_set_text(S.hint, lost ? "is its firmware flashed?" : "");
            return;
        }
        if (S.scanning == RADIO_OFF) {
            lv_label_set_text(S.phone, "Bluetooth off");
            for (int i = 0; i < SPEAKERS; i++) lv_label_set_text(S.speaker[i], "");
            set_dial(-1);
            lv_label_set_text(S.hint, "tap to turn it on");
            return;
        }
        set_dial(level(BOTH));
        int64_t now = now_ms();
        if (S.turned_ms && now - S.turned_ms < 1200 && level(BOTH) >= 0) lv_label_set_text_fmt(S.phone, "Volume %d", level(BOTH));
        else if (S.flash && now - S.flash_ms < 700) lv_label_set_text(S.phone, S.flash);
        else if (S.clip) lv_label_set_text(S.phone, "Test sound");
        else if (S.phone_state == 0) lv_label_set_text(S.phone, "No phone");
        else if (S.playing >= 0) lv_label_set_text(S.phone, S.playing ? LV_SYMBOL_PLAY "  Playing" : LV_SYMBOL_PAUSE "  Paused");
        else lv_label_set_text(S.phone, S.phone_state == 2 ? "Playing" : "Phone connected");
        bool empty = false;
        for (int i = 0; i < SPEAKERS; i++) {
            /* 0 empty, 1 idle, 2 connecting, 3 connected, 4 streaming */
            if (S.state[i] == 0) {
                empty = true;
                lv_label_set_text(S.speaker[i], S.scanning ? "searching..." : "empty");
            } else {
                lv_label_set_text_fmt(S.speaker[i], "%s%s%s%s", side(i), S.split ? "  " : "", speaker_name(i),
                                      S.state[i] >= 3 ? "  " LV_SYMBOL_OK : S.state[i] == 2 ? " ..." : " (off)");
            }
            lv_obj_set_style_text_color(S.speaker[i], lv_color_hex(S.state[i] >= 3 ? KNOB_UI_FG : KNOB_UI_DIM), 0);
        }
        if (update_offered() && S.phone_state != 2) lv_label_set_text(S.hint, S.phone_state ? "update ready, swipe up" : "update ready, tap for options");
        else if (S.scanning) lv_label_set_text(S.hint, S.phone_state == 2 ? "pause to find speakers"
                                               : empty ? "put speakers in pairing mode" : "");
        else if (S.phone_state) lv_label_set_text(S.hint, "swipe up for options");
        else lv_label_set_text(S.hint, empty ? "tap to find speakers" : "tap for options");
    } else if (S.cur == P_DELAY) {
        if (S.known) lv_label_set_text_fmt(S.big, "%d ms", S.delay);
    } else if (S.cur == P_VOLUME) {
        if (S.known) lv_label_set_text_fmt(S.big, "%d%%", S.volume);
    } else if (S.cur == P_LEVELS) {
        refresh_levels();
    } else if (S.cur == P_LEVEL) {
        int v = level(S.level_of);
        set_dial(v);
        if (v >= 0) lv_label_set_text_fmt(S.big, "%d", v);
        else lv_label_set_text(S.big, "-");
        lv_label_set_text(S.speaker[0], S.level_of == BOTH ? "Both speakers" : speaker_name(S.level_of));
        lv_label_set_text(S.hint, v >= 0 ? "tap when done"
                                  : S.level_of == BOTH || connected(S.level_of) ? "can't be set from here" : "not connected");
    } else if (S.cur == P_SPLIT) {
        for (int i = 0; i < SPEAKERS; i++)
            lv_label_set_text_fmt(S.speaker[i], "%s", S.state[i] ? speaker_name(i) : i ? "Speaker 2" : "Speaker 1");
        lv_label_set_text(S.phone, S.split == 0 ? "both sides" : S.split == 1 ? "left" : "right");
        lv_label_set_text(S.big, S.split == 0 ? "both sides" : S.split == 1 ? "right" : "left");
    } else if (S.cur == P_CLIPS) {
        lv_label_set_text(S.hint, S.phone_state == 2 ? "pause the phone first"
                                  : S.clip < 0 ? "calling the speakers..."
                                  : S.clip > 0 ? "playing, tap to stop" : "tap to play");
    } else if (S.cur == P_UPDATE) {
        if (s_update == U_SENDING) {
            lv_label_set_text_fmt(S.big, "%d%%", s_percent);
            lv_label_set_text(S.hint, "music stops for about a minute");
        } else if (s_update == U_SENT) {
            bool back = S.heard_ms > S.sent_ms;
            if (back) lv_label_set_text(S.big, same_version() ? "Updated" : "Not kept");
            else lv_label_set_text(S.big, now_ms() - S.sent_ms > RESTART_MS ? "No answer" : "Restarting");
            lv_label_set_text(S.hint, back ? "tap to go back" : "");
        } else {
            lv_label_set_text(S.big, "Failed");
            lv_label_set_text(S.hint, "the old version still works");
        }
    }
}

static lv_obj_t *line_label(int y)
{
    lv_obj_t *l = knob_ui_text(S.page, "", false, y);
    lv_obj_set_width(l, 290);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

/* A chip on another version may not know "find" and "radio", so they are only
 * listed once it runs ours. */
static void fill_menu(char *text, size_t size)
{
    bool off = S.known && S.scanning == RADIO_OFF, ours = S.known && same_version();
    S.n_items = 0;
    if (off) {
        S.items[S.n_items++] = M_BT_ON;
    } else {
        if (ours) S.items[S.n_items++] = M_FIND;
        for (item_t i = M_LEVEL; ours && i <= M_CLIPS; i++) S.items[S.n_items++] = i;
        for (item_t i = M_RESYNC; i <= M_FORGET; i++) S.items[S.n_items++] = i;
        if (ours) S.items[S.n_items++] = M_BT_OFF;
    }
    if (update_offered()) S.items[S.n_items++] = M_UPDATE;
    size_t n = 0;
    for (int i = 0; i < S.n_items && n < size; i++)
        n += snprintf(text + n, size - n, "%s%s", i ? "\n" : "", ITEM_NAMES[S.items[i]]);
}

static void show(page_t page)
{
    S.cur = page;
    if (S.page) lv_obj_delete(S.page);
    S.page = lv_obj_create(S.root);
    lv_obj_remove_style_all(S.page);
    lv_obj_set_size(S.page, 360, 360);
    lv_obj_remove_flag(S.page, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    switch (page) {
    case P_STATUS:
        S.dial = knob_ui_dial(S.page, 270, DIAL_TICKS, 5);
        knob_ui_title(S.page, "Audio share", ACCENT);
        S.phone = knob_ui_text(S.page, "", false, -60);
        lv_obj_set_style_text_align(S.phone, LV_TEXT_ALIGN_CENTER, 0);
        for (int i = 0; i < SPEAKERS; i++) S.speaker[i] = line_label(5 + i * 40);
        S.hint = knob_ui_hint(S.page, "", 120);
        break;
    case P_MENU: {
        char text[256];
        fill_menu(text, sizeof text);
        S.menu = knob_ui_menu(S.page, text, 3);
        lv_roller_set_selected(S.menu, S.menu_sel < S.n_items ? S.menu_sel : 0, LV_ANIM_OFF);
        break;
    }
    case P_DELAY:
    case P_VOLUME:
        knob_ui_title(S.page, page == P_DELAY ? "Jack delay" : "Jack volume", ACCENT);
        S.big = knob_ui_text(S.page, "...", true, 0);
        knob_ui_hint(S.page, page == P_DELAY ? "match it to the speakers" : "turn to change", 100);
        break;
    case P_FORGET:
        knob_ui_text(S.page, "Forget both\nspeakers?", false, -10);
        knob_ui_hint(S.page, "tap to forget, swipe down to keep", 100);
        break;
    case P_LEVELS:
        knob_ui_title(S.page, "Speaker volume", ACCENT);
        S.levels[0] = 0;
        S.menu = knob_ui_menu(S.page, "-", 3);
        refresh_levels();
        lv_roller_set_selected(S.menu, S.level_of == BOTH ? 0 : S.level_of + 1, LV_ANIM_OFF);
        knob_ui_hint(S.page, "tap to set", 120);
        break;
    case P_LEVEL:
        S.dial = knob_ui_dial(S.page, 270, DIAL_TICKS, 5);
        knob_ui_title(S.page, "Speaker volume", ACCENT);
        S.big = knob_ui_text(S.page, "", true, -10);
        S.speaker[0] = line_label(40);
        S.hint = knob_ui_hint(S.page, "", 120);
        break;
    case P_SPLIT:
        knob_ui_title(S.page, "Stereo split", ACCENT);
        S.speaker[0] = line_label(-62);
        S.phone = knob_ui_hint(S.page, "", -36);
        S.speaker[1] = line_label(18);
        S.big = knob_ui_hint(S.page, "", 44);
        S.hint = knob_ui_hint(S.page, "turn to change", 120);
        break;
    case P_CLIPS:
        knob_ui_title(S.page, "Test sounds", ACCENT);
        S.menu = knob_ui_menu(S.page, CLIP_NAMES, 3);
        S.hint = knob_ui_hint(S.page, "", 120);
        break;
    case P_UPDATE:
        knob_ui_title(S.page, "Audio chip", ACCENT);
        S.big = knob_ui_text(S.page, "", true, 0);
        S.hint = knob_ui_hint(S.page, "", 100);
        break;
    }
    refresh();
}

static void poll_cb(lv_timer_t *t)
{
    uint8_t c;
    if (s_update == U_SENDING) { refresh(); return; }   /* send_task has the port */
    if (s_update == U_SENT && !S.sent_ms) S.sent_ms = now_ms();
    for (int i = 0; i < 256 && uart_read_bytes(LINK_UART, &c, 1, 0) == 1; i++) {
        if (c == '\n') {
            S.line[S.len] = 0;
            S.len = 0;
            if (parse(S.line)) {
                S.known = true;
                S.heard_ms = now_ms();
            }
        } else if (S.len < sizeof S.line - 1) {
            S.line[S.len++] = (char)c;
        }
    }
    if (now_ms() - S.asked_ms >= ASK_MS) {
        S.asked_ms = now_ms();
        send("?");
    }
    refresh();
}

static void enter(lv_obj_t *root)
{
    memset(&S, 0, sizeof S);
    S.root = root;
    s_update = U_NONE;
    S.entered_ms = now_ms();

    const uart_config_t cfg = {.baud_rate = 115200, .data_bits = UART_DATA_8_BITS,
                               .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
                               .source_clk = UART_SCLK_DEFAULT};
    ESP_ERROR_CHECK(uart_driver_install(LINK_UART, 512, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(LINK_UART, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(LINK_UART, TX_PIN, RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    show(P_STATUS);
    S.timer = lv_timer_create(poll_cb, POLL_MS, NULL);
}

static void leave(void)
{
    if (S.timer) lv_timer_delete(S.timer);
    S.timer = NULL;
    S.page = NULL;
    if (S.cur == P_CLIPS && s_update != U_SENDING) send("clip 0");
    s_cancel = true;   /* the audio chip gives up by itself and keeps its version */
    while (s_update == U_SENDING) vTaskDelay(pdMS_TO_TICKS(10));
    uart_driver_delete(LINK_UART);
}

static void open_menu(void)
{
    S.menu_sel = 0;
    show(P_MENU);
}

static void skip(const char *cmd, const char *symbol)
{
    if (S.playing < 0) return;
    send(cmd);
    S.flash = symbol;
    S.flash_ms = now_ms();
    refresh();
}

static bool input(const knob_input_t *in)
{
    if (s_update == U_SENDING) return true;   /* don't leave halfway by accident */
    switch (in->kind) {
    case KNOB_IN_ROTATE:
        if (S.cur == P_MENU || S.cur == P_LEVELS || (S.cur == P_CLIPS && !S.clip)) {
            knob_ui_menu_step(S.menu, in->delta);
        } else if (S.cur == P_STATUS || S.cur == P_LEVEL) {
            if (S.known && S.scanning != RADIO_OFF) change_level(S.cur == P_LEVEL ? S.level_of : BOTH, in->delta);
            refresh();
        } else if (S.cur == P_SPLIT) {
            S.split = (S.split + (in->delta > 0 ? 1 : SPLITS - 1)) % SPLITS;
            S.split_ms = now_ms();
            char cmd[20];
            snprintf(cmd, sizeof cmd, "split %d", S.split);
            send(cmd);
            refresh();
        } else if (S.cur == P_DELAY || S.cur == P_VOLUME) {
            const char *cmd = S.cur == P_DELAY ? (in->delta > 0 ? "delay+" : "delay-")
                                               : (in->delta > 0 ? "vol+" : "vol-");
            for (int i = 0; i < abs(in->delta) && i < 5; i++) send(cmd);
        }
        return true;
    case KNOB_IN_TAP:
        if (S.cur == P_STATUS && S.known && S.playing >= 0) {
            knob_haptic_click();
            send("play");
            S.playing = !S.playing;
            refresh();
        } else if (S.cur == P_STATUS) {
            open_menu();
        } else if (S.cur == P_LEVEL) {
            show(P_LEVELS);
        } else if (S.cur == P_LEVELS) {
            uint32_t row = lv_roller_get_selected(S.menu);
            S.level_of = row ? (int)row - 1 : BOTH;
            show(P_LEVEL);
        } else if (S.cur == P_CLIPS) {
            char cmd[20];
            S.clip = S.clip || S.phone_state == 2 ? 0 : -(int)(lv_roller_get_selected(S.menu) + 1);
            snprintf(cmd, sizeof cmd, "clip %d", -S.clip);
            send(cmd);
            refresh();
        } else if (S.cur == P_MENU) {
            S.menu_sel = lv_roller_get_selected(S.menu);
            switch (S.items[S.menu_sel < S.n_items ? S.menu_sel : 0]) {
            case M_FIND: send("find"); show(P_STATUS); break;
            case M_LEVEL: S.level_of = BOTH; show(P_LEVELS); break;
            case M_SPLIT: show(P_SPLIT); break;
            case M_CLIPS: show(P_CLIPS); break;
            case M_RESYNC: send("resync"); show(P_STATUS); break;
            case M_DELAY: show(P_DELAY); break;
            case M_VOLUME: show(P_VOLUME); break;
            case M_FORGET: show(P_FORGET); break;
            case M_BT_OFF: send("radio off"); S.known = false; S.entered_ms = now_ms(); show(P_STATUS); break;
            case M_BT_ON: send("radio on"); S.known = false; S.entered_ms = now_ms(); show(P_STATUS); break;
            default: start_update(); show(P_UPDATE); break;
            }
        } else if (S.cur == P_FORGET) {
            send("forget");
            show(P_STATUS);
        } else if (S.cur == P_UPDATE) {
            show(P_STATUS);
        } else {
            show(P_MENU);
        }
        return true;
    case KNOB_IN_SWIPE_LEFT:
        if (S.cur == P_STATUS) skip("next", LV_SYMBOL_NEXT);
        return true;
    case KNOB_IN_SWIPE_RIGHT:
        if (S.cur == P_STATUS) skip("prev", LV_SYMBOL_PREV);
        return true;
    case KNOB_IN_SWIPE_UP:
        if (S.cur == P_STATUS) open_menu();
        return true;
    case KNOB_IN_SWIPE_DOWN:
    case KNOB_IN_LONG_PRESS:
        if (S.cur == P_STATUS) return false; /* home */
        if (S.cur == P_CLIPS) send("clip 0");
        if (S.cur == P_LEVEL) { show(P_LEVELS); return true; }
        show(S.cur == P_MENU || S.cur == P_UPDATE ? P_STATUS : P_MENU);
        return true;
    default:
        return false;
    }
}

const knob_app_t app_share = {
    .id = "share",
    .name = "Share",
    .icon = LV_SYMBOL_AUDIO,
    .needs = 0,
    .accent_rgb = ACCENT,
    .enter = enter,
    .input = input,
    .leave = leave,
};
