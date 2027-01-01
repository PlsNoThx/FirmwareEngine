/*
 * app_share - controls Bluetooth audio sharing, which runs on the knob's second
 * ESP32 (../../audio-splitter). This app is only the remote: it talks to that
 * chip over the wires between the two (protocol: see hub.c there).
 *
 * Status page: phone and speakers. Tap for the menu (find speakers, resync, jack
 * delay, jack volume, forget speakers, Bluetooth on/off). The audio chip only
 * searches when asked: its radio would otherwise drown weak Wi-Fi. Turn to move, tap to choose, swipe down to go back.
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

typedef enum { P_STATUS, P_MENU, P_DELAY, P_VOLUME, P_FORGET, P_UPDATE } page_t;
typedef enum { M_FIND, M_RESYNC, M_DELAY, M_VOLUME, M_FORGET, M_BT_OFF, M_BT_ON, M_UPDATE, M_COUNT } item_t;
static const char *const ITEM_NAMES[M_COUNT] = {
    "Find speakers", "Resync speakers", "Jack delay", "Jack volume", "Forget speakers",
    "Bluetooth off", "Bluetooth on", "Update audio chip",
};
#define RADIO_OFF 2        /* the status line's "scanning" field */
#define RESTART_MS 15000   /* how long the audio chip may take to come back */

typedef enum { U_NONE, U_SENDING, U_SENT, U_FAILED } update_t;
/* Shared with send_task, which outlives nothing: leave() waits for it. */
static volatile update_t s_update;
static volatile int s_percent;
static volatile bool s_cancel;

static struct {
    lv_obj_t *root, *page, *menu, *big;
    lv_obj_t *phone, *speaker[SPEAKERS], *hint;
    lv_timer_t *timer;
    page_t cur;
    int menu_sel;
    item_t items[M_COUNT];  /* what the open menu lists */
    int n_items;
    char line[200];
    size_t len;
    int64_t asked_ms, heard_ms, entered_ms;
    /* last status from the audio chip */
    bool known;
    int phone_state, scanning, delay, volume, state[SPEAKERS];
    char name[SPEAKERS][32];
    char version[32];   /* empty: too old to be updated from here */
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
    return true;
}

static void refresh(void)
{
    bool lost = now_ms() - (S.known ? S.heard_ms : S.entered_ms) > LOST_MS;
    if (S.cur == P_STATUS) {
        if (lost || !S.known) {
            lv_label_set_text(S.phone, lost ? "No answer from\nthe audio chip" : "Connecting...");
            for (int i = 0; i < SPEAKERS; i++) lv_label_set_text(S.speaker[i], "");
            lv_label_set_text(S.hint, lost ? "is its firmware flashed?" : "");
            return;
        }
        if (S.scanning == RADIO_OFF) {
            lv_label_set_text(S.phone, "Bluetooth off");
            for (int i = 0; i < SPEAKERS; i++) lv_label_set_text(S.speaker[i], "");
            lv_label_set_text(S.hint, "tap to turn it on");
            return;
        }
        static const char *phone[] = {"No phone", "Phone connected", "Playing"};
        lv_label_set_text(S.phone, phone[S.phone_state >= 0 && S.phone_state <= 2 ? S.phone_state : 0]);
        bool empty = false;
        for (int i = 0; i < SPEAKERS; i++) {
            /* 0 empty, 1 idle, 2 connecting, 3 connected, 4 streaming */
            const char *name = S.name[i][0] ? S.name[i] : "Speaker";
            if (S.state[i] == 0) {
                empty = true;
                lv_label_set_text(S.speaker[i], S.scanning ? "searching..." : "empty");
            } else {
                lv_label_set_text_fmt(S.speaker[i], "%s%s", name,
                                      S.state[i] >= 3 ? "  " LV_SYMBOL_OK : S.state[i] == 2 ? " ..." : " (off)");
            }
            lv_obj_set_style_text_color(S.speaker[i], lv_color_hex(S.state[i] >= 3 ? KNOB_UI_FG : KNOB_UI_DIM), 0);
        }
        if (update_offered() && S.phone_state != 2) lv_label_set_text(S.hint, "update ready, tap for options");
        else if (S.scanning) lv_label_set_text(S.hint, S.phone_state == 2 ? "pause to find speakers"
                                               : empty ? "put speakers in pairing mode" : "tap for options");
        else lv_label_set_text(S.hint, empty ? "tap to find speakers" : "tap for options");
    } else if (S.cur == P_DELAY) {
        if (S.known) lv_label_set_text_fmt(S.big, "%d ms", S.delay);
    } else if (S.cur == P_VOLUME) {
        if (S.known) lv_label_set_text_fmt(S.big, "%d%%", S.volume);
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
        knob_ui_title(S.page, "Audio share", ACCENT);
        S.phone = knob_ui_text(S.page, "", false, -60);
        lv_obj_set_style_text_align(S.phone, LV_TEXT_ALIGN_CENTER, 0);
        for (int i = 0; i < SPEAKERS; i++) S.speaker[i] = line_label(5 + i * 40);
        S.hint = knob_ui_hint(S.page, "", 120);
        break;
    case P_MENU: {
        char text[160];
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
    s_cancel = true;   /* the audio chip gives up by itself and keeps its version */
    while (s_update == U_SENDING) vTaskDelay(pdMS_TO_TICKS(10));
    uart_driver_delete(LINK_UART);
}

static bool input(const knob_input_t *in)
{
    if (s_update == U_SENDING) return true;   /* don't leave halfway by accident */
    switch (in->kind) {
    case KNOB_IN_ROTATE:
        if (S.cur == P_MENU) {
            knob_ui_menu_step(S.menu, in->delta);
        } else if (S.cur == P_DELAY || S.cur == P_VOLUME) {
            const char *cmd = S.cur == P_DELAY ? (in->delta > 0 ? "delay+" : "delay-")
                                               : (in->delta > 0 ? "vol+" : "vol-");
            for (int i = 0; i < abs(in->delta) && i < 5; i++) send(cmd);
        }
        return true;
    case KNOB_IN_TAP:
        if (S.cur == P_STATUS) {
            show(P_MENU);
        } else if (S.cur == P_MENU) {
            S.menu_sel = lv_roller_get_selected(S.menu);
            switch (S.items[S.menu_sel < S.n_items ? S.menu_sel : 0]) {
            case M_FIND: send("find"); show(P_STATUS); break;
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
    case KNOB_IN_SWIPE_DOWN:
    case KNOB_IN_LONG_PRESS:
        if (S.cur == P_STATUS) return false; /* home */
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
