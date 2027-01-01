/*
 * app_settings - Knob OS settings, in the minimal look.
 *
 * Turn to move, tap to choose, swipe down (or hold) to go back a page.
 * Pages: Brightness, Wi-Fi (scan, join with the knob keyboard, forget),
 * Bluetooth (remembered devices, find and remember new ones), Screen
 * (dim/off timers, rotation), Haptics, Lock (on/off, change code), Update (from GitHub,
 * or from a phone or iPad at http://knob.local), About.
 */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "knob_app.h"
#include "knob_ui.h"

typedef enum {
    P_MENU, P_BRIGHT, P_WIFI, P_KEYS, P_JOIN, P_BT, P_BT_FIND, P_BT_DEV,
    P_SCREEN, P_HAPTICS, P_LOCK, P_UPDATE, P_ABOUT,
} page_t;

static const char *MENU_ITEMS = "Brightness\nWi-Fi\nBluetooth\nScreen\nHaptics\nLock\nUpdate\nAbout";
static const page_t MENU_PAGES[] = {P_BRIGHT, P_WIFI, P_BT, P_SCREEN, P_HAPTICS, P_LOCK, P_UPDATE, P_ABOUT};

#define NOTHING_FOUND "Nothing found. Tap to look again."

static struct {
    lv_obj_t *root, *page;
    page_t cur;
    lv_obj_t *menu, *big, *hint, *dial, *text, *keys[7];
    lv_timer_t *timer;
    int menu_sel;               /* main menu position, kept while in a page */
    int64_t join_started_ms;
    char target_ssid[33];
    char typed[65];
    int key;                    /* keyboard position */
    int bt_sel;                 /* remembered device being looked at */
} S;

/* Async scans write here from their own tasks; -1 = still scanning. */
#define MAX_APS 30
static knob_wifi_ap_t s_aps[MAX_APS];
static volatile bool s_scan_failed;
static volatile int s_ap_count = -1;
static volatile bool s_wifi_scanning;
static knob_ble_dev_t s_devs[16];
static volatile int s_dev_count = -1;
static volatile bool s_ble_scanning;
static knob_ble_dev_t s_saved[KNOB_BLE_MAX_SAVED];
static int s_nsaved;

static void show(page_t p);

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

/* ---------------- background scans ---------------- */
static void wifi_scan_task(void *arg)
{
    int n = knob_wifi_scan(s_aps, MAX_APS);
    s_scan_failed = n < 0;
    s_ap_count = n < 0 ? 0 : n;
    s_wifi_scanning = false;
    vTaskDelete(NULL);
}

static void start_wifi_scan(void)
{
    if (s_wifi_scanning) return;
    s_wifi_scanning = true;
    s_ap_count = -1;
    if (xTaskCreate(wifi_scan_task, "wifi_scan", 4096, NULL, 4, NULL) != pdPASS) {
        s_scan_failed = true;
        s_ap_count = 0;
        s_wifi_scanning = false;
    }
}

static void ble_scan_task(void *arg)
{
    int n = knob_ble_scan(s_devs, 16, 4000);
    s_dev_count = n;
    s_ble_scanning = false;
    vTaskDelete(NULL);
}

static void start_ble_scan(void)
{
    if (s_ble_scanning) return;
    s_ble_scanning = true;
    s_dev_count = -1;
    xTaskCreate(ble_scan_task, "ble_scan", 4096, NULL, 4, NULL);
}

/* ---------------- page frame ---------------- */
static lv_obj_t *new_page(const char *title)
{
    if (S.page) lv_obj_delete(S.page);
    memset(S.keys, 0, sizeof S.keys);
    S.menu = S.big = S.hint = S.dial = S.text = NULL;
    S.page = lv_obj_create(S.root);
    lv_obj_remove_style_all(S.page);
    lv_obj_set_size(S.page, 360, 360);
    lv_obj_remove_flag(S.page, LV_OBJ_FLAG_SCROLLABLE);
    S.dial = knob_ui_dial(S.page, 360, 40, 5);
    if (title) knob_ui_title(S.page, title, 0);
    return S.page;
}

static void set_menu(const char *options, int sel)
{
    if (S.menu) lv_obj_delete(S.menu);
    /* The main menu shows more; pages keep room for a hint underneath. */
    S.menu = knob_ui_menu(S.page, options, S.cur == P_MENU ? 5 : 3);
    int n = (int)lv_roller_get_option_count(S.menu);
    if (sel >= n) sel = n - 1;
    if (sel < 0) sel = 0;
    lv_roller_set_selected(S.menu, sel, LV_ANIM_OFF);
}

static int menu_sel(void) { return S.menu ? (int)lv_roller_get_selected(S.menu) : 0; }

/* ---------------- Brightness ---------------- */
static void bright_update(void)
{
    uint8_t b = knob_display_get_brightness();
    knob_ui_dial_light(S.dial, 0, b / 5 - 1);
    lv_label_set_text_fmt(S.big, "%u%%", b);
}

static void build_bright(void)
{
    new_page("Brightness");
    lv_obj_delete(S.dial);
    S.dial = knob_ui_dial(S.page, 270, 20, 5);
    S.big = knob_ui_text(S.page, "", true, 0);
    bright_update();
}

/* ---------------- Wi-Fi ---------------- */
static void wifi_status_text(char *buf, size_t n)
{
    const char *ssid = knob_wifi_ssid();
    if (knob_wifi_is_connected()) snprintf(buf, n, "Connected to %s", ssid);
    else if (ssid[0]) snprintf(buf, n, "Joining %s", ssid);
    else snprintf(buf, n, "No network");
}

static void build_wifi(void)
{
    new_page("Wi-Fi");
    char st[64];
    wifi_status_text(st, sizeof st);
    S.hint = knob_ui_hint(S.page, st, 110);
    S.text = knob_ui_hint(S.page, "Looking for networks...", 0);
    start_wifi_scan();
}

/* The line at the bottom follows the connection, which usually comes up after
 * the page does (a scan pauses joining). Scan errors stay put. */
static void wifi_status_update(void)
{
    if (S.menu && (s_scan_failed || !s_ap_count)) return;
    char st[64];
    wifi_status_text(st, sizeof st);
    if (strcmp(lv_label_get_text(S.hint), st)) lv_label_set_text(S.hint, st);
}

/* Options: networks, then "Scan again", then "Forget <current>" if any. */
static void wifi_fill_menu(void)
{
    char opts[MAX_APS * 40 + 80] = "";
    const char *cur = knob_wifi_ssid();
    for (int i = 0; i < s_ap_count; i++) {
        strlcat(opts, s_aps[i].ssid, sizeof opts);
        if (!strcmp(s_aps[i].ssid, cur)) strlcat(opts, "  " LV_SYMBOL_OK, sizeof opts);
        strlcat(opts, "\n", sizeof opts);
    }
    strlcat(opts, "Scan again", sizeof opts);
    if (cur[0]) {
        strlcat(opts, "\nForget ", sizeof opts);
        strlcat(opts, cur, sizeof opts);
    }
    if (S.text) {
        lv_obj_delete(S.text);
        S.text = NULL;
    }
    set_menu(opts, 0);
    if (s_scan_failed) lv_label_set_text(S.hint, "Scan failed, try again");
    else if (!s_ap_count) lv_label_set_text(S.hint, "None found (2.4 GHz only)");
}

static void wifi_tap(void)
{
    if (!S.menu) return;
    int sel = menu_sel();
    if (sel < s_ap_count) {
        knob_wifi_ap_t *ap = &s_aps[sel];
        strlcpy(S.target_ssid, ap->ssid, sizeof S.target_ssid);
        /* a remembered network needs no typing, unless it's the one that's failing */
        bool failing = !strcmp(ap->ssid, knob_wifi_ssid()) && !knob_wifi_is_connected();
        if (ap->secure && knob_wifi_is_known(ap->ssid) && !failing) {
            knob_wifi_join_known(ap->ssid);
            show(P_JOIN);
        } else if (ap->secure) {
            show(P_KEYS);
        } else {
            knob_wifi_set_credentials(ap->ssid, "");
            show(P_JOIN);
        }
    } else if (sel == s_ap_count) {
        lv_obj_delete(S.menu);
        S.menu = NULL;
        S.text = knob_ui_hint(S.page, "Looking for networks...", 0);
        start_wifi_scan();
    } else {
        knob_wifi_forget();
        knob_haptic_buzz();
        show(P_WIFI);
    }
}

/* ---------------- keyboard (for passwords) ---------------- */
/* Item 0 = done, 1 = delete, then the characters. Swipe right jumps a group. */
static const char KEYCHARS[] =
    "abcdefghijklmnopqrstuvwxyz"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "0123456789"
    " !@#$%^&*()-_=+.,:;?/'\"~`[]{}<>|\\";
/* Accented letters, a group of their own. Each is more than one byte. */
static const char *const ACCENTS[] = {
    "ñ", "Ñ", "á", "é", "í", "ó", "ú", "ü", "Á", "É", "Í", "Ó", "Ú", "Ü", "ç", "Ç",
    "à", "è", "ì", "ò", "ù", "â", "ê", "î", "ô", "û", "ã", "õ", "ä", "ö", "å", "ø", "æ", "ß",
    "¿", "¡", "€", "£",
};
#define ASCII_N  ((int)sizeof(KEYCHARS) - 1)
#define ACCENT_N ((int)(sizeof ACCENTS / sizeof ACCENTS[0]))
#define KEY_DONE 0
#define KEY_DEL  1
#define KEY_N    (2 + ASCII_N + ACCENT_N)
static const int KEY_GROUPS[] = {2, 2 + 26, 2 + 52, 2 + 62, 2 + ASCII_N};

static int key_wrap(int k) { return ((k % KEY_N) + KEY_N) % KEY_N; }

static void key_label(int k, char *buf, size_t n)
{
    if (k == KEY_DONE) snprintf(buf, n, LV_SYMBOL_OK);
    else if (k == KEY_DEL) snprintf(buf, n, LV_SYMBOL_BACKSPACE);
    else if (k - 2 >= ASCII_N) snprintf(buf, n, "%s", ACCENTS[k - 2 - ASCII_N]);
    else if (KEYCHARS[k - 2] == ' ') snprintf(buf, n, "space");
    else snprintf(buf, n, "%c", KEYCHARS[k - 2]);
}

static void keys_update(void)
{
    static const int dx[7] = {-138, -96, -52, 0, 52, 96, 138};
    for (int i = 0; i < 7; i++) {
        char b[8];
        key_label(key_wrap(S.key + i - 3), b, sizeof b);
        lv_label_set_text(S.keys[i], b);
        lv_obj_align(S.keys[i], LV_ALIGN_CENTER, dx[i], 30);
    }
    /* Show the end of what's typed if it's long. */
    size_t len = strlen(S.typed);
    const char *tail = len > 16 ? S.typed + len - 16 : S.typed;
    while (((unsigned char)*tail & 0xC0) == 0x80) tail++;   /* not mid-letter */
    lv_label_set_text(S.text, len ? tail : " ");
}

static void build_keys(void)
{
    new_page(S.target_ssid);
    knob_ui_marker(S.page);
    S.text = knob_ui_text(S.page, "", false, -44);
    for (int i = 0; i < 7; i++) {
        lv_obj_t *l = lv_label_create(S.page);
        bool mid = i == 3;
        int dist = i < 3 ? 3 - i : i - 3;
        lv_obj_set_style_text_font(l, mid ? KNOB_UI_FONT_BIG : KNOB_UI_FONT, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(mid ? KNOB_UI_FG : dist == 1 ? KNOB_UI_DIM : KNOB_UI_FAINT), 0);
        S.keys[i] = l;
    }
    S.hint = knob_ui_hint(S.page, "tap to type\nswipe right: next set", 100);
    S.typed[0] = 0;
    S.key = 2;   /* 'a' */
    keys_update();
}

static void typed_delete(void)
{
    size_t len = strlen(S.typed);
    while (len && ((unsigned char)S.typed[--len] & 0xC0) == 0x80) { }
    S.typed[len] = 0;
}

static void keys_tap(void)
{
    int k = key_wrap(S.key);
    size_t len = strlen(S.typed);
    if (k == KEY_DONE) {
        knob_wifi_set_credentials(S.target_ssid, S.typed);
        show(P_JOIN);
        return;
    }
    if (k == KEY_DEL) {
        typed_delete();
    } else {
        char one[2] = { k - 2 < ASCII_N ? KEYCHARS[k - 2] : 0, 0 };
        const char *c = k - 2 < ASCII_N ? one : ACCENTS[k - 2 - ASCII_N];
        if (len + strlen(c) < sizeof S.typed) strlcat(S.typed, c, sizeof S.typed);
    }
    keys_update();
}

/* ---------------- joining ---------------- */
static void build_join(void)
{
    new_page(S.target_ssid);
    S.big = knob_ui_text(S.page, "", false, -10);
    S.hint = knob_ui_hint(S.page, "", 30);
    S.join_started_ms = now_ms();
    knob_wifi_wait_connected(0);
}

static void join_update(void)
{
    if (knob_wifi_is_connected() && !strcmp(knob_wifi_ssid(), S.target_ssid)) {
        lv_label_set_text(S.big, "Connected");
        lv_label_set_text(S.hint, knob_wifi_ip());
        knob_ui_dial_light(S.dial, 0, 40);
    } else if (now_ms() - S.join_started_ms > 20000) {
        lv_label_set_text(S.big, "Couldn't join");
        lv_label_set_text(S.hint, "Check the password and try again");
        knob_ui_dial_light(S.dial, 1, 0);
    } else {
        lv_label_set_text(S.big, "Joining");
        /* A few ticks sweep round while we wait. */
        int t = (int)((now_ms() - S.join_started_ms) / 100) % 40;
        knob_ui_dial_light(S.dial, t, t + 3);
    }
}

/* ---------------- Bluetooth ---------------- */
static void build_bt(void)
{
    new_page("Bluetooth");
    s_nsaved = knob_ble_saved(s_saved, KNOB_BLE_MAX_SAVED);
    char opts[KNOB_BLE_MAX_SAVED * 48 + 32] = "";
    for (int i = 0; i < s_nsaved; i++) {
        strlcat(opts, s_saved[i].name[0] ? s_saved[i].name : "Unnamed device", sizeof opts);
        strlcat(opts, "\n", sizeof opts);
    }
    strlcat(opts, "Find devices", sizeof opts);
    set_menu(opts, 0);
    if (!s_nsaved) S.hint = knob_ui_hint(S.page, "Remembered devices are used by apps like Mesh", 104);
}

static void build_bt_find(void)
{
    new_page("Find devices");
    S.text = knob_ui_hint(S.page, "Looking for Bluetooth devices...", 0);
    start_ble_scan();
}

static void dev_label(const knob_ble_dev_t *d, char *buf, size_t n)
{
    if (d->name[0]) snprintf(buf, n, "%s", d->name);
    else snprintf(buf, n, "%02X:%02X:%02X:%02X:%02X:%02X", d->addr[5], d->addr[4], d->addr[3], d->addr[2], d->addr[1], d->addr[0]);
}

static void bt_find_fill(void)
{
    if (S.text) {
        lv_obj_delete(S.text);
        S.text = NULL;
    }
    if (!s_dev_count) {
        S.text = knob_ui_hint(S.page, NOTHING_FOUND, 0);
        return;
    }
    char opts[16 * 48] = "";
    for (int i = 0; i < s_dev_count; i++) {
        char b[48];
        dev_label(&s_devs[i], b, sizeof b);
        if (i) strlcat(opts, "\n", sizeof opts);
        strlcat(opts, b, sizeof opts);
    }
    set_menu(opts, 0);
    S.hint = knob_ui_hint(S.page, "tap to remember", 110);
}

static void build_bt_dev(void)
{
    knob_ble_dev_t *d = &s_saved[S.bt_sel];
    new_page(d->name[0] ? d->name : "Device");
    char b[48];
    snprintf(b, sizeof b, "%s%s%02X:%02X:%02X:%02X:%02X:%02X", d->kind, d->kind[0] ? "\n" : "",
             d->addr[5], d->addr[4], d->addr[3], d->addr[2], d->addr[1], d->addr[0]);
    S.hint = knob_ui_hint(S.page, b, -76);
    set_menu("Forget\nBack", 1);
}

/* ---------------- Screen, Haptics, Lock ---------------- */
static const uint16_t DIM_OPTS[] = {10, 30, 60, 0};
static const uint16_t OFF_OPTS[] = {60, 120, 300, 600, 0};

static void fmt_secs(uint16_t s, char *b, size_t n)
{
    if (!s) snprintf(b, n, "never");
    else if (s < 60) snprintf(b, n, "%u s", s);
    else snprintf(b, n, "%u min", s / 60);
}

static void build_screen(int sel)
{
    new_page("Screen");
    uint16_t dim, off;
    knob_screen_get_timeouts(&dim, &off);
    char a[16], b[16], opts[96];
    fmt_secs(dim, a, sizeof a);
    fmt_secs(off, b, sizeof b);
    snprintf(opts, sizeof opts, "Dim after %s\nOff after %s\nRotate %u\u00B0", a, b,
             knob_display_get_rotation());
    set_menu(opts, sel);
    S.hint = knob_ui_hint(S.page, "tap to change", 104);
}

static uint16_t next_opt(const uint16_t *opts, int n, uint16_t cur)
{
    for (int i = 0; i < n; i++) {
        if (opts[i] == cur) return opts[(i + 1) % n];
    }
    return opts[0];
}

static void screen_tap(void)
{
    uint16_t dim, off;
    knob_screen_get_timeouts(&dim, &off);
    int sel = menu_sel();
    if (sel == 2) {
        knob_display_set_rotation((knob_display_get_rotation() + 90) % 360);
    } else {
        if (sel == 0) dim = next_opt(DIM_OPTS, 4, dim);
        else off = next_opt(OFF_OPTS, 5, off);
        knob_screen_set_timeouts(dim, off);
    }
    build_screen(sel);
}

static void build_haptics(void)
{
    new_page("Haptics");
    set_menu(knob_haptics_enabled() ? "On" : "Off", 0);
    S.hint = knob_ui_hint(S.page, "tap to switch", 104);
}

static const uint16_t IDLE_OPTS[] = {KNOB_LOCK_IDLE_NEVER, KNOB_LOCK_IDLE_SCREEN_OFF, 300, 1800};
enum { LOCK_BOOT, LOCK_WAKE, LOCK_IDLE, LOCK_ZONES, LOCK_CLICKS, LOCK_CODE };

static void build_lock(int sel)
{
    new_page("Lock");
    uint16_t idle = knob_lock_idle_after();
    char t[16], opts[128];
    if (idle == KNOB_LOCK_IDLE_NEVER) strlcpy(t, "never", sizeof t);
    else if (idle == KNOB_LOCK_IDLE_SCREEN_OFF) strlcpy(t, "screen off", sizeof t);
    else fmt_secs(idle, t, sizeof t);
    snprintf(opts, sizeof opts, "Power on: %s\nAfter Sleep: %s\nIdle: %s\nZones: %d\nClicks per zone: %d\n%s",
             knob_lock_at_power_on() ? "ask" : "no", knob_lock_after_sleep() ? "ask" : "no",
             t, knob_lock_zones(), knob_lock_clicks_per_zone(),
             knob_lock_has_code() ? "Change code" : "Set code");
    set_menu(opts, sel);
    S.hint = knob_ui_hint(S.page, knob_lock_has_code() ? "tap to change" : "no code yet: won't lock", 104);
}

static void lock_code_done(void)
{
    if (S.page && S.cur == P_LOCK) build_lock(menu_sel());
}

static void lock_tap(void)
{
    int sel = menu_sel();
    bool asked = false;   /* just turned a lock on */
    switch (sel) {
    case LOCK_BOOT:
        asked = !knob_lock_at_power_on();
        knob_lock_set_at_power_on(asked);
        break;
    case LOCK_WAKE:
        asked = !knob_lock_after_sleep();
        knob_lock_set_after_sleep(asked);
        break;
    case LOCK_IDLE: {
        uint16_t next = next_opt(IDLE_OPTS, 4, knob_lock_idle_after());
        knob_lock_set_idle_after(next);
        asked = next != KNOB_LOCK_IDLE_NEVER;
        break;
    }
    case LOCK_ZONES: {
        int zones = knob_lock_zones() == 6 ? 12 : 6;
        /* A code belongs to its zone count, so changing it means a new code. */
        if (knob_lock_has_code()) {
            knob_lock_set_code(zones, lock_code_done);
            return;
        }
        knob_lock_set_zones_pref(zones);
        break;
    }
    case LOCK_CLICKS: {
        int n = knob_lock_clicks_per_zone();
        knob_lock_set_clicks_per_zone(n >= 5 ? 2 : n + 1);   /* the code stays the same */
        break;
    }
    default:
        knob_lock_set_code(knob_lock_zones(), lock_code_done);
        return;
    }
    build_lock(sel);
    if (asked && !knob_lock_has_code()) knob_lock_set_code(knob_lock_zones(), lock_code_done);
}

/* ---------------- Update ---------------- */
static bool s_serving;
/* Shown on the Update page, to see where a stuck update stops. */
static esp_err_t s_serve_err;
static char s_direct_pass[16];   /* set while in direct mode */
static unsigned s_update_taps;

static void update_stop(void)
{
    if (s_serving) knob_update_server_stop();
    s_serving = false;
    if (s_direct_pass[0]) knob_wifi_direct_stop();
    s_direct_pass[0] = 0;
}

static bool update_busy(void)
{
    knob_update_state_t st = knob_update_state();
    return st == KNOB_UPDATE_CHECKING || st == KNOB_UPDATE_INSTALLING || st == KNOB_UPDATE_DONE;
}

static void update_refresh(void)
{
    if (!s_serving && (knob_wifi_is_connected() || s_direct_pass[0])) {
        s_serve_err = knob_update_server_start();
        s_serving = s_serve_err == ESP_OK;
    }

    char hint[192];
    const char *big = "";
    knob_update_state_t st = knob_update_state();
    hint[0] = 0;
    switch (st) {
    case KNOB_UPDATE_CHECKING: big = "Checking"; break;
    case KNOB_UPDATE_INSTALLING: {
        int pct = knob_update_percent();
        big = "Installing";
        snprintf(hint, sizeof hint, "%d%%\nkeep the knob on", pct);
        knob_ui_dial_light(S.dial, 0, pct * 40 / 100 - 1);
        break;
    }
    case KNOB_UPDATE_DONE: big = "Restarting"; break;
    case KNOB_UPDATE_CURRENT:
        big = "Up to date";
        break;
    case KNOB_UPDATE_FAILED:
        big = "Failed";
        if (s_direct_pass[0]) {
            snprintf(hint, sizeof hint, "%s\nupload again\npassword  %s", knob_update_error(), s_direct_pass);
        } else {
            snprintf(hint, sizeof hint, "%s\ntap to try again", knob_update_error());
        }
        break;
    default:
        if (s_direct_pass[0]) {
            big = "Direct";
            knob_activity();   /* the password has to stay readable */
            snprintf(hint, sizeof hint, "join Wi-Fi  " KNOB_DIRECT_SSID "\npassword  %s\nthen open\n%s",
                     s_direct_pass, s_serving ? KNOB_DIRECT_IP : "(web page off)");
        } else if (!knob_wifi_is_connected()) {
            big = "No Wi-Fi";
            snprintf(hint, sizeof hint, "tap for direct mode,\nor join a network in\nSettings > Wi-Fi");
        } else {
            big = "Tap to update";
            snprintf(hint, sizeof hint, "%s\n%s\n\nupdate %s\nfree %uk/%uk  tap %u\n%s",
                     s_serving ? "iPad: knob.local" : "web page off", knob_wifi_ip(),
                     esp_app_get_description()->version,
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
                     s_update_taps, s_serving ? "swipe up: direct mode" : esp_err_to_name(s_serve_err));
        }
        break;
    }
    if (update_busy()) knob_activity();   /* keep the screen on */
    /* Only touch the labels when the text changes, to avoid redraws. */
    if (strcmp(lv_label_get_text(S.big), big)) lv_label_set_text(S.big, big);
    if (strcmp(lv_label_get_text(S.hint), hint)) lv_label_set_text(S.hint, hint);
}

static void build_update(void)
{
    new_page("Update");
    S.big = knob_ui_text(S.page, "", false, -44);
    S.hint = knob_ui_hint(S.page, "", 30);
    knob_wifi_wait_connected(0);
    update_refresh();
}

/* ---------------- About ---------------- */
static void about_update(void)
{
    char buf[200], bat[48];
    const char *ip = knob_wifi_ip();
    int pct = knob_battery_percent();
    if (knob_on_usb()) snprintf(bat, sizeof bat, LV_SYMBOL_CHARGE " plugged in (%.2f V)", knob_battery_volts());
    else if (pct >= 0) snprintf(bat, sizeof bat, "%.2f V, %d%%", knob_battery_volts(), pct);
    else snprintf(bat, sizeof bat, "%.2f V", knob_battery_volts());
    snprintf(buf, sizeof buf, "Knob OS\nupdate %s\n\nIP  %s\nBattery  %s",
             esp_app_get_description()->version, ip[0] ? ip : "connecting...", bat);
    lv_label_set_text(S.hint, buf);
}

static void build_about(void)
{
    new_page("About");
    S.hint = knob_ui_hint(S.page, "", 0);
    knob_wifi_wait_connected(0);   /* so there is an IP to show */
    about_update();
}

/* ---------------- navigation ---------------- */
static void show(page_t p)
{
    S.cur = p;
    switch (p) {
    case P_MENU:
        new_page("Settings");
        set_menu(MENU_ITEMS, S.menu_sel);
        break;
    case P_BRIGHT: build_bright(); break;
    case P_WIFI: build_wifi(); break;
    case P_KEYS: build_keys(); break;
    case P_JOIN: build_join(); break;
    case P_BT: build_bt(); break;
    case P_BT_FIND: build_bt_find(); break;
    case P_BT_DEV: build_bt_dev(); break;
    case P_SCREEN: build_screen(0); break;
    case P_HAPTICS: build_haptics(); break;
    case P_LOCK: build_lock(0); break;
    case P_UPDATE: build_update(); break;
    case P_ABOUT: build_about(); break;
    }
}

static page_t parent_of(page_t p)
{
    switch (p) {
    case P_KEYS: case P_JOIN: return P_WIFI;
    case P_BT_FIND: case P_BT_DEV: return P_BT;
    default: return P_MENU;
    }
}

static void tick(lv_timer_t *t)
{
    switch (S.cur) {
    case P_WIFI:
        if (!S.menu && !s_wifi_scanning && s_ap_count >= 0) wifi_fill_menu();
        wifi_status_update();
        break;
    case P_BT_FIND:
        if (!S.menu && S.text && !s_ble_scanning && s_dev_count >= 0 &&
            strcmp(lv_label_get_text(S.text), NOTHING_FOUND)) {
            bt_find_fill();
        }
        break;
    case P_JOIN: join_update(); break;
    case P_UPDATE: update_refresh(); break;
    case P_ABOUT: about_update(); break;
    default: break;
    }
}

static void enter(lv_obj_t *root)
{
    memset(&S, 0, sizeof S);
    S.root = root;
    show(P_MENU);
    S.timer = lv_timer_create(tick, 100, NULL);
}

static bool input(const knob_input_t *in)
{
    /* Back */
    if (in->kind == KNOB_IN_SWIPE_DOWN || in->kind == KNOB_IN_LONG_PRESS) {
        if (S.cur == P_MENU) return false;   /* launcher goes home */
        if (S.cur == P_UPDATE) {
            if (update_busy()) return true;  /* finish installing first */
            update_stop();
        }
        knob_haptic_click();
        show(parent_of(S.cur));
        return true;
    }

    if (in->kind == KNOB_IN_ROTATE) {
        if (S.cur == P_BRIGHT) {
            int b = knob_display_get_brightness() + in->delta * 5;
            if (b < 5) b = 5;
            if (b > 100) b = 100;
            knob_display_set_brightness((uint8_t)b);
            bright_update();
        } else if (S.cur == P_KEYS) {
            S.key = key_wrap(S.key + in->delta);
            keys_update();
        } else if (S.menu) {
            knob_ui_menu_step(S.menu, in->delta);
        }
        knob_haptic_click();
        return true;
    }

    if (S.cur == P_UPDATE && !update_busy() && !s_direct_pass[0] &&
        (in->kind == KNOB_IN_SWIPE_UP || (in->kind == KNOB_IN_TAP && !knob_wifi_is_connected()))) {
        update_stop();   /* the web server restarts on the hotspot */
        knob_haptic_click();
        if (!knob_wifi_direct_start(s_direct_pass, sizeof s_direct_pass)) knob_haptic_buzz();
        update_refresh();
        return true;
    }

    if (S.cur == P_KEYS) {
        if (in->kind == KNOB_IN_SWIPE_RIGHT) {
            int k = key_wrap(S.key), next = KEY_GROUPS[0];
            for (int i = 0; i < 4; i++) {
                if (k < KEY_GROUPS[i]) { next = KEY_GROUPS[i]; break; }
            }
            S.key = next;
            keys_update();
            return true;
        }
        if (in->kind == KNOB_IN_SWIPE_LEFT) {
            size_t len = strlen(S.typed);
            if (len) S.typed[len - 1] = 0;
            keys_update();
            return true;
        }
        if (in->kind == KNOB_IN_SWIPE_UP) {
            S.key = KEY_DONE;
            keys_tap();
            return true;
        }
    }

    if (in->kind != KNOB_IN_TAP) return true;   /* other swipes do nothing inside Settings */
    knob_haptic_click();

    switch (S.cur) {
    case P_MENU:
        S.menu_sel = menu_sel();
        show(MENU_PAGES[S.menu_sel]);
        break;
    case P_WIFI: wifi_tap(); break;
    case P_KEYS: keys_tap(); break;
    case P_JOIN: show(P_WIFI); break;
    case P_BT:
        if (menu_sel() < s_nsaved) {
            S.bt_sel = menu_sel();
            show(P_BT_DEV);
        } else {
            show(P_BT_FIND);
        }
        break;
    case P_BT_FIND:
        if (S.menu && s_dev_count > 0) {
            knob_ble_remember(&s_devs[menu_sel()]);
            knob_haptic_buzz();
            show(P_BT);
        } else if (!s_ble_scanning) {
            show(P_BT_FIND);
        }
        break;
    case P_BT_DEV:
        if (menu_sel() == 0) {
            knob_ble_forget(s_saved[S.bt_sel].addr);
            knob_haptic_buzz();
        }
        show(P_BT);
        break;
    case P_SCREEN: screen_tap(); break;
    case P_HAPTICS:
        knob_haptics_set_enabled(!knob_haptics_enabled());
        build_haptics();
        break;
    case P_LOCK: lock_tap(); break;
    case P_UPDATE:
        s_update_taps++;
        if (knob_wifi_is_connected()) knob_update_from_github();
        update_refresh();
        break;
    default:
        break;
    }
    return true;
}

static void leave(void)
{
    update_stop();
    lv_timer_delete(S.timer);
    S.timer = NULL;
    S.page = NULL;   /* the launcher deletes root and everything in it */
}

const knob_app_t app_settings = {
    .id = "settings",
    .name = "Settings",
    .icon = LV_SYMBOL_SETTINGS,
    .needs = 0,
    .accent_rgb = 0xB0B0B0,
    .enter = enter,
    .input = input,
    .leave = leave,
};

/* ---------------- Sleep: its own spot on the ring ---------------- */
static lv_timer_t *s_sleep_timer;

static void sleep_now(lv_timer_t *t)
{
    s_sleep_timer = NULL;   /* a one-shot timer deletes itself */
    knob_sleep();
}

static void sleep_enter(lv_obj_t *root)
{
    knob_ui_title(root, "Sleep", 0xB0B0B0);
    knob_ui_text(root, "Goodnight", false, -10);
    knob_ui_hint(root, "turn the knob to wake", 60);
    s_sleep_timer = lv_timer_create(sleep_now, 1500, NULL);   /* time to back out */
    lv_timer_set_repeat_count(s_sleep_timer, 1);
}

static void sleep_leave(void)
{
    if (s_sleep_timer) lv_timer_delete(s_sleep_timer);
    s_sleep_timer = NULL;
}

const knob_app_t app_sleep = {
    .id = "sleep",
    .name = "Sleep",
    .icon = LV_SYMBOL_POWER,
    .accent_rgb = 0xB0B0B0,
    .enter = sleep_enter,
    .leave = sleep_leave,
};
