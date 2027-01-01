/*
 * app_dailytext.c - the day's scripture and comment from "Examining the
 * Scriptures Daily".
 *
 * The knob downloads the year's official EPUB once, keeps it in the "storage"
 * partition and reads each day from there, so it works with no Wi-Fi. The text
 * itself is never part of the firmware.
 *
 * Turn to scroll, swipe sideways for the day before or after, tap for today,
 * swipe up to pick the time zone.
 */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_md5.h"
#include "esp_sntp.h"
#include "miniz.h"
#include "nvs.h"

#include "dtext.h"
#include "knob_app.h"
#include "knob_ui.h"

static const char *TAG = "dailytext";

/* "storage" partition: header, then the day index, then the EPUB. */
#define MAGIC      0x31545844u        /* "DXT1" */
#define INDEX_AT   0x1000
#define EPUB_AT    0x3000
#define LOOKUP_URL "https://b.jw-cdn.org/apis/pub-media/GETPUBMEDIALINKS" \
                   "?pub=es%02d&langwritten=E&fileformat=EPUB&output=json"
#define CLOCK_SET  1700000000         /* any later time is a real one */
#define SCROLL_PX  44
#define TEXT_W     264

_Static_assert(sizeof(dt_index_t) <= EPUB_AT - INDEX_AT, "index must fit before the EPUB");

typedef struct { uint32_t magic, year, size; } header_t;

static const struct { const char *name, *tz; } ZONES[] = {
    { "US Eastern",  "EST5EDT,M3.2.0,M11.1.0" },
    { "US Central",  "CST6CDT,M3.2.0,M11.1.0" },
    { "US Mountain", "MST7MDT,M3.2.0,M11.1.0" },
    { "Arizona",     "MST7" },
    { "US Pacific",  "PST8PDT,M3.2.0,M11.1.0" },
    { "Alaska",      "AKST9AKDT,M3.2.0,M11.1.0" },
    { "Hawaii",      "HST10" },
    { "UK",          "GMT0BST,M3.5.0/1,M10.5.0" },
    { "Europe",      "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "Japan",       "JST-9" },
    { "Sydney",      "AEST-10AEDT,M10.1.0,M4.1.0/3" },
};
#define ZONE_COUNT ((int)(sizeof ZONES / sizeof ZONES[0]))

typedef enum { ST_IDLE, ST_CONNECTING, ST_DOWNLOADING, ST_INDEXING, ST_READY, ST_FAILED } state_t;

static _Atomic int s_state;
static _Atomic int s_percent;
static _Atomic bool s_task_running;
static const char *s_error = "";
static const esp_partition_t *s_part;
static header_t s_head;
static dt_index_t *s_index;
static dt_day_t *s_day;

static lv_obj_t *s_root, *s_scroll, *s_status, *s_menu;
static lv_timer_t *s_timer;
static int s_month, s_dom;          /* the day on screen */
static int s_zone;
static bool s_browsing;             /* swiped off today */
static int s_shown_state, s_shown_percent;

/* ---------------- storage ---------------- */
static bool part_read(void *ctx, uint32_t off, void *buf, size_t n)
{
    return esp_partition_read(s_part, EPUB_AT + off, buf, n) == ESP_OK;
}

static bool rom_inflate(void *ctx, const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len)
{
    tinfl_decompressor *d = heap_caps_malloc(sizeof *d, MALLOC_CAP_SPIRAM);
    if (!d) return false;
    tinfl_init(d);
    size_t in_n = in_len, out_n = out_len;
    tinfl_status st = tinfl_decompress(d, in, &in_n, out, out, &out_n,
                                       TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    free(d);
    return st == TINFL_STATUS_DONE && out_n == out_len;
}

static void *psram_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

static const dt_io_t IO = { NULL, part_read, rom_inflate, psram_alloc, free };

static bool load_store(void)
{
    if (esp_partition_read(s_part, 0, &s_head, sizeof s_head) != ESP_OK || s_head.magic != MAGIC ||
        s_head.size > s_part->size - EPUB_AT) {
        s_head = (header_t){0};
        return false;
    }
    return esp_partition_read(s_part, INDEX_AT, s_index, sizeof *s_index) == ESP_OK;
}

/* ---------------- date ---------------- */
static bool today(struct tm *out)
{
    time_t now = time(NULL);
    if (now < CLOCK_SET) return false;
    localtime_r(&now, out);
    return true;
}

static void set_zone(int z)
{
    s_zone = z;
    setenv("TZ", ZONES[z].tz, 1);
    tzset();
}

static void save(void)
{
    nvs_handle_t h;
    if (nvs_open("dailytext", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "zone", s_zone);
    nvs_set_u16(h, "day", s_month * 100 + s_dom);
    nvs_commit(h);
    nvs_close(h);
}

/* ---------------- download (own task, internal stack: it writes flash) ---- */
/* Open url and return the client with headers read, or NULL. */
static esp_http_client_handle_t get(const char *url, int64_t *length)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .buffer_size = 4096,
        .buffer_size_tx = 1024,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NULL;
    if (esp_http_client_open(c, 0) == ESP_OK) {
        *length = esp_http_client_fetch_headers(c);
        if (esp_http_client_get_status_code(c) == 200) return c;
    }
    esp_http_client_cleanup(c);
    return NULL;
}

/* The string value after "key": in json, with "\/" unescaped. */
static bool json_string(const char *json, const char *key, char *out, size_t cap)
{
    const char *p = strstr(json, key);
    if (!p || !(p = strchr(p + strlen(key), ':')) || !(p = strchr(p, '"'))) return false;
    size_t n = 0;
    for (p++; *p && *p != '"'; p++) {
        if (*p == '\\' && p[1]) p++;
        if (n + 1 >= cap) return false;
        out[n++] = *p;
    }
    out[n] = 0;
    return n > 0;
}

static const char *download(int year)
{
    enum { JSON_MAX = 8192, CHUNK = 4096 };
    const char *why = "Couldn't reach jw.org";
    char *json = psram_alloc(JSON_MAX);
    uint8_t *chunk = malloc(CHUNK);
    esp_http_client_handle_t c = NULL;
    char url[256], md5[40];
    int64_t length = 0;
    if (!json || !chunk) { why = "Not enough memory"; goto out; }

    snprintf(url, sizeof url, LOOKUP_URL, year % 100);
    c = get(url, &length);
    if (!c) goto out;
    int n = esp_http_client_read_response(c, json, JSON_MAX - 1);
    esp_http_client_cleanup(c);
    c = NULL;
    if (n <= 0) goto out;
    json[n] = 0;
    const char *file = strstr(json, "\"file\"");
    const char *size_at = strstr(json, "\"filesize\"");
    if (!file || !size_at || !json_string(file, "\"url\"", url, sizeof url) ||
        !json_string(file, "\"checksum\"", md5, sizeof md5)) {
        why = "This year's text isn't listed";
        goto out;
    }
    long size = strtol(strchr(size_at, ':') + 1, NULL, 10);
    if (size <= 0 || size > (long)(s_part->size - EPUB_AT)) { why = "The file is too big"; goto out; }

    c = get(url, &length);
    if (!c || length != size) goto out;
    s_state = ST_DOWNLOADING;
    s_head = (header_t){0};
    if (esp_partition_erase_range(s_part, 0, EPUB_AT) != ESP_OK) { why = "Couldn't write to flash"; goto out; }

    md5_context_t sum;
    esp_rom_md5_init(&sum);
    uint32_t done = 0, erased = EPUB_AT;
    while (done < size) {
        int got = esp_http_client_read(c, (char *)chunk, CHUNK);
        if (got <= 0) { why = "Download stopped early"; goto out; }
        while (EPUB_AT + done + got > erased) {
            if (esp_partition_erase_range(s_part, erased, 0x1000) != ESP_OK) { why = "Couldn't write to flash"; goto out; }
            erased += 0x1000;
        }
        if (esp_partition_write(s_part, EPUB_AT + done, chunk, got) != ESP_OK) { why = "Couldn't write to flash"; goto out; }
        esp_rom_md5_update(&sum, chunk, got);
        done += got;
        s_percent = (int)(100LL * done / size);
    }
    uint8_t digest[16];
    char hex[33];
    esp_rom_md5_final(digest, &sum);
    for (int i = 0; i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    if (strcasecmp(hex, md5)) { why = "Download was damaged"; goto out; }

    s_state = ST_INDEXING;
    if (dt_build_index(&IO, size, s_index) < 300) { why = "Couldn't read the file"; goto out; }
    header_t head = { MAGIC, year, size };
    if (esp_partition_write(s_part, INDEX_AT, s_index, sizeof *s_index) != ESP_OK ||
        esp_partition_write(s_part, 0, &head, sizeof head) != ESP_OK) {   /* header last */
        why = "Couldn't write to flash";
        goto out;
    }
    s_head = head;
    why = NULL;
out:
    if (c) esp_http_client_cleanup(c);
    free(chunk);
    free(json);
    return why;
}

/* Sets the clock and, if this year's file isn't stored, fetches it. */
static void net_task(void *arg)
{
    const char *why = NULL;
    struct tm tm;
    if (!knob_wifi_wait_connected(20000)) {
        why = "No Wi-Fi";
    } else {
        if (!today(&tm)) {
            if (!esp_sntp_enabled()) {
                esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
                esp_sntp_setservername(0, "pool.ntp.org");
                esp_sntp_init();
            }
            for (int i = 0; i < 100 && !today(&tm); i++) vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (!today(&tm)) why = "Couldn't get the date";
        else if (s_head.year != (uint32_t)tm.tm_year + 1900) why = download(tm.tm_year + 1900);
    }
    if (why) ESP_LOGW(TAG, "%s", why);
    s_error = why ? why : "";
    s_state = s_head.magic == MAGIC ? ST_READY : ST_FAILED;
    s_task_running = false;
    vTaskDelete(NULL);
}

static void start_net(void)
{
    if (atomic_exchange(&s_task_running, true)) return;
    s_state = ST_CONNECTING;
    if (xTaskCreate(net_task, "dailytext", 8192, NULL, 4, NULL) != pdPASS) {
        s_task_running = false;
        s_error = "Not enough memory";
        s_state = ST_FAILED;
    }
}

/* ---------------- screen ---------------- */
#include "view.inc"

static bool up_to_date(void)
{
    struct tm tm;
    return s_head.magic == MAGIC && today(&tm) && s_head.year == (uint32_t)tm.tm_year + 1900;
}

static void go_today(void)
{
    struct tm tm;
    s_browsing = false;
    if (today(&tm)) {
        s_month = tm.tm_mon + 1;
        s_dom = tm.tm_mday;
    }
}

static void show(void)
{
    s_shown_state = s_state;
    s_shown_percent = s_percent;
    if (s_menu) return;
    struct tm tm;
    bool busy = s_state == ST_DOWNLOADING || s_state == ST_INDEXING;
    /* Never read while the task may be rewriting the file. */
    if (!busy && s_head.magic == MAGIC && (s_state == ST_READY || up_to_date())) {
        if (!s_browsing) go_today();
        const char *note = "";
        if (!today(&tm)) note = "No date yet: join Wi-Fi";
        else if (s_head.year != (uint32_t)tm.tm_year + 1900) note = s_error;
        if (dt_load_day(&IO, s_index, s_month, s_dom, s_day)) view_day(s_day, s_head.year, s_month, s_dom, note);
        else view_message("No text for this day", "Swipe sideways");
        return;
    }
    char line[40] = "";
    switch (s_state) {
    case ST_CONNECTING:  view_message("Connecting...", ""); break;
    case ST_DOWNLOADING:
        snprintf(line, sizeof line, "%d%%", s_percent);
        view_message("Downloading this year's text", line);
        break;
    case ST_INDEXING:    view_message("Almost ready...", ""); break;
    default:             view_message(s_error, "Tap to try again"); break;
    }
}

static void tick(lv_timer_t *t)
{
    struct tm tm;
    bool new_day = !s_browsing && s_state == ST_READY && today(&tm) &&
                   (tm.tm_mday != s_dom || tm.tm_mon + 1 != s_month);
    if (new_day || s_state != s_shown_state || s_percent != s_shown_percent) show();
}

static void step_day(int by)
{
    static const int len[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    do {
        s_dom += by;
        if (s_dom < 1) { s_month = s_month == 1 ? 12 : s_month - 1; s_dom = len[s_month - 1]; }
        if (s_dom > len[s_month - 1]) { s_month = s_month == 12 ? 1 : s_month + 1; s_dom = 1; }
    } while (!s_index->day[s_month - 1][s_dom - 1].usize);
    s_browsing = true;
}

static void open_zones(void)
{
    static char options[200];
    options[0] = 0;
    for (int i = 0; i < ZONE_COUNT; i++) {
        if (i) strlcat(options, "\n", sizeof options);
        strlcat(options, ZONES[i].name, sizeof options);
    }
    view_zones(options, s_zone);
}

static void enter(lv_obj_t *root)
{
    s_root = root;
    s_scroll = s_menu = s_status = NULL;
    s_browsing = false;
    s_month = s_dom = 1;

    uint8_t zone = 0;
    uint16_t last = 101;
    nvs_handle_t h;
    if (nvs_open("dailytext", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "zone", &zone);
        nvs_get_u16(h, "day", &last);
        nvs_close(h);
    }
    set_zone(zone < ZONE_COUNT ? zone : 0);
    s_month = last / 100;
    s_dom = last % 100;
    if (s_month < 1 || s_month > 12 || s_dom < 1 || s_dom > 31) s_month = s_dom = 1;

    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!s_index) s_index = heap_caps_calloc(1, sizeof *s_index, MALLOC_CAP_SPIRAM);
    if (!s_day) s_day = heap_caps_calloc(1, sizeof *s_day, MALLOC_CAP_SPIRAM);
    if (!s_part || !s_index || !s_day) {
        knob_ui_text(root, "Not enough memory", false, 0);
        return;
    }
    if (!s_task_running) {
        s_state = load_store() ? ST_READY : ST_IDLE;
        s_error = "";
        if (!up_to_date()) start_net();
    }
    show();
    s_timer = lv_timer_create(tick, 250, NULL);
}

static bool input(const knob_input_t *in)
{
    if (!s_timer) return false;
    if (s_menu) {
        switch (in->kind) {
        case KNOB_IN_ROTATE: knob_ui_menu_step(s_menu, in->delta); break;
        case KNOB_IN_TAP:
            set_zone(lv_roller_get_selected(s_menu));
            save();
            s_menu = NULL;
            s_browsing = false;
            show();
            break;
        case KNOB_IN_SWIPE_DOWN: s_menu = NULL; show(); break;
        default: return true;
        }
        knob_haptic_click();
        return true;
    }
    switch (in->kind) {
    case KNOB_IN_ROTATE:
        if (s_scroll) lv_obj_scroll_by_bounded(s_scroll, 0, -in->delta * SCROLL_PX, LV_ANIM_ON);
        return true;
    case KNOB_IN_TAP:
        go_today();
        if (!up_to_date()) start_net();   /* try again */
        break;
    case KNOB_IN_SWIPE_LEFT:
    case KNOB_IN_SWIPE_RIGHT:
        if (s_state != ST_READY) return true;
        step_day(in->kind == KNOB_IN_SWIPE_LEFT ? 1 : -1);
        break;
    case KNOB_IN_SWIPE_UP:
        open_zones();
        break;
    default:
        return false;            /* swipe down, long press: launcher goes home */
    }
    knob_haptic_click();
    show();
    return true;
}

static void leave(void)
{
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
        if (s_head.magic == MAGIC) save();
    }
    s_scroll = s_menu = s_status = s_root = NULL;
}

const knob_app_t app_dailytext = {
    .id = "dailytext",
    .name = "Daily Text",
    .icon = LV_SYMBOL_FILE,
    .accent_rgb = 0xFFFFFF,
    .enter = enter,
    .input = input,
    .leave = leave,
};
