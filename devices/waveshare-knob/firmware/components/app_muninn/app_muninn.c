/*
 * app_muninn - Muninn's globe on the knob; the phone keeps the words.
 *
 * - Pairing: the knob asks Muninn for a code and shows it; you type it on the
 *   phone (Taste > Knob). The knob then gets its own token, kept in NVS
 *   ("muninn"/"token"). A 401 later means it was unlinked: back to a code.
 * - The globe: drawn here (globe.c), not streamed. Turn the knob to zoom, drag
 *   to move. Tap a coin to zoom into it; tap a single pin to open that place
 *   on the phone.
 * - The live link: a server-sent-events stream from Muninn. The phone's moves
 *   (a town search) fly the knob there; a place opened on the phone flies the
 *   knob to its pin. The knob's own moves go back to the phone, which searches
 *   around the knob's centre.
 *
 * Pins are Muninn's open-data display points only, held in RAM, never written
 * to flash (Google's terms keep Places names and coordinates out of storage;
 * these are not Places coordinates, but the names are).
 *
 * Tasks: one render task (draws into a back buffer, swaps it into the canvas
 * under the LVGL lock), one network task (pairing, pins, the stream) and one
 * sender task (short posts: view, focus). All three live for the life of the
 * device and sleep while the app is not in front.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "jpeg_decoder.h"
#include "nvs.h"

#include "globe.h"
#include "knob_app.h"
#include "knob_ui.h"

#define ACCENT 0xB95C2C
#define TAG "muninn"
#define BASE CONFIG_MUNINN_URL
#define ZOOM_STEP 0.35f       /* zoom per detent */
#define FOCUS_ZOOM 11.0f      /* a place opened on the phone */
#define VIEW_EVERY_MS 350     /* at most this often to the phone while moving */

/* ---------------------------------------------------------------- state */

typedef enum { ST_WIFI, ST_PAIRING, ST_LOADING, ST_GLOBE } state_t;

static SemaphoreHandle_t s_mx;              /* guards everything below except LVGL objects */
static volatile bool s_shown;               /* the app is in front */
static state_t s_state = ST_WIFI;
static char s_token[96];
static char s_code[12];

static globe_view_t s_view = {20, -75, 0.94f};   /* what is drawn */
static globe_view_t s_target = {20, -75, 0.94f}; /* where it is heading */
static globe_pin_t *s_pins;
static char **s_ids, **s_names;
static char *s_pin_text;                    /* the pins response; ids and names point into it */
static int s_npins, s_selected = -1;
static int s_pins_rev;
static globe_hits_t s_hits;
static int s_phones;                        /* phones on the link right now */
static bool s_linked;                       /* the stream is up */

static volatile bool s_dragging;            /* a finger is on the globe: light frames until it lifts */
static volatile bool s_view_dirty;          /* the knob moved: tell the phone */
static int64_t s_view_sent_ms;
static char s_focus_out[160];               /* a place_id to open on the phone */

static TaskHandle_t s_render_task, s_net_task, s_send_task;

/* LVGL objects (touch only with the LVGL lock, and only while s_root is set) */
static lv_obj_t *s_root, *s_canvas, *s_pair, *s_code_lbl, *s_pair_hint, *s_top, *s_bottom;
static uint16_t *s_buf[2];
static int s_front;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void lock(void) { xSemaphoreTake(s_mx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mx); }
static void kick_render(void) { if (s_render_task) xTaskNotifyGive(s_render_task); }

/* ---------------------------------------------------------------- token */

static void token_load(void)
{
    nvs_handle_t h;
    size_t n = sizeof s_token;
    s_token[0] = 0;
    if (nvs_open("muninn", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_str(h, "token", s_token, &n) != ESP_OK) s_token[0] = 0;
        nvs_close(h);
    }
}

static void token_save(const char *t)
{
    nvs_handle_t h;
    if (nvs_open("muninn", NVS_READWRITE, &h) != ESP_OK) return;
    if (t && *t) nvs_set_str(h, "token", t);
    else nvs_erase_key(h, "token");
    nvs_commit(h);
    nvs_close(h);
    strlcpy(s_token, t ? t : "", sizeof s_token);
}

/* ---------------------------------------------------------------- UI */

static void ui_update(void)
{
    if (!s_root) return;
    lock();
    state_t st = s_state;
    char code[12], top[64] = "", bottom[48];
    strlcpy(code, s_code, sizeof code);
    if (s_selected >= 0 && s_selected < s_npins && s_names &&
        strlcpy(top, s_names[s_selected], sizeof top) >= sizeof top) {
        size_t n = strlen(top);   /* too long: don't end on half a letter */
        while (n && ((unsigned char)s_names[s_selected][n] & 0xC0) == 0x80) top[--n] = 0;
    }
    snprintf(bottom, sizeof bottom, "%s", !s_linked ? "connecting…" : s_phones ? LV_SYMBOL_OK " phone" : "open Muninn on your phone");
    unlock();

    bool pairing = st != ST_GLOBE;
    if (pairing) lv_obj_remove_flag(s_pair, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_pair, LV_OBJ_FLAG_HIDDEN);
    if (st == ST_PAIRING && code[0]) {
        char shown[16];
        snprintf(shown, sizeof shown, "%.3s %.3s", code, code + 3);
        lv_label_set_text(s_code_lbl, shown);
        lv_label_set_text(s_pair_hint, "On your phone: Muninn,\nTaste, Knob. Type this code.");
    } else {
        lv_label_set_text(s_code_lbl, "");
        lv_label_set_text(s_pair_hint, st == ST_WIFI ? "Waiting for Wi-Fi…" : st == ST_LOADING ? "Fetching your places…" : "Asking Muninn for a code…");
    }
    lv_label_set_text(s_top, top);
    if (top[0]) lv_obj_remove_flag(s_top, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_top, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_bottom, pairing ? "" : bottom);
}

static void ui_update_locked_from_task(void)
{
    if (!s_shown) return;
    if (knob_lvgl_lock(100)) {
        ui_update();
        knob_lvgl_unlock();
    }
}

static void set_state(state_t st)
{
    lock();
    s_state = st;
    unlock();
    ui_update_locked_from_task();
    kick_render();
}

/* ---------------------------------------------------------------- the second core */

/* The globe's per-pixel passes run half on each core: the render task (core 1) takes the
   bottom half, this helper (core 0, beside Wi-Fi and LVGL) the top half. */
static globe_rows_fn s_job_fn;
static void *s_job_arg;
static SemaphoreHandle_t s_job_go, s_job_done;

static void helper_task(void *arg)
{
    for (;;) {
        xSemaphoreTake(s_job_go, portMAX_DELAY);
        s_job_fn(s_job_arg, 0, GLOBE_H / 2);
        xSemaphoreGive(s_job_done);
    }
}

static void two_cores(globe_rows_fn fn, void *arg)
{
    s_job_fn = fn;
    s_job_arg = arg;
    xSemaphoreGive(s_job_go);
    fn(arg, GLOBE_H / 2, GLOBE_H);
    xSemaphoreTake(s_job_done, portMAX_DELAY);
}

/* ---------------------------------------------------------------- render task */

static float ease_lng(double from, double to, float k)
{
    double d = fmod(to - from + 540.0, 360.0) - 180.0;
    return (float)(fmod(from + d * k + 540.0, 360.0) - 180.0);
}

static void render_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        while (s_shown) {
            lock();
            if (s_state != ST_GLOBE) { unlock(); break; }
            /* ease towards the target: zoom first, the centre with it */
            globe_view_t v = s_view, t = s_target;
            float dz = t.zoom - v.zoom;
            double dlng = fmod(t.lng - v.lng + 540.0, 360.0) - 180.0, dlat = t.lat - v.lat;
            bool moving = fabsf(dz) > 0.005f || fabs(dlat) * globe_radius(v.zoom) / 57.3 > 0.3 || fabs(dlng) * globe_radius(v.zoom) / 57.3 > 0.3;
            if (moving) {
                v.zoom += dz * 0.3f;
                v.lat += dlat * 0.3;
                v.lng = ease_lng(v.lng, t.lng, 0.3f);
            } else {
                v = t;
            }
            s_view = v;
            /* while moving, a lighter frame (no relief or grain); the full one when it stops */
            globe_scene_t sc = {s_pins, s_npins, s_selected, false, 0, 0, moving || s_dragging};
            time_t now = time(NULL);
            if (now > 1700000000) {
                sc.night = true;
                globe_subsolar(now, &sc.sun_lat, &sc.sun_lng);
            }
            int back = s_front ^ 1;
            globe_render(s_buf[back], &v, &sc, &s_hits);
            unlock();

            if (knob_lvgl_lock(200)) {
                if (s_canvas) {
                    lv_canvas_set_buffer(s_canvas, s_buf[back], GLOBE_W, GLOBE_H, LV_COLOR_FORMAT_RGB565);
                    lv_obj_invalidate(s_canvas);
                    s_front = back;
                }
                knob_lvgl_unlock();
            }
            if (!moving) break;
            vTaskDelay(pdMS_TO_TICKS(16));
        }
    }
}

/* ---------------------------------------------------------------- HTTP */

typedef struct { char *buf; int len, cap; } body_t;

static esp_http_client_handle_t client_new(const char *path, esp_http_client_method_t method, int timeout_ms)
{
    char url[160];
    snprintf(url, sizeof url, "%s%s", BASE, path);
    esp_http_client_config_t cfg = {
        .url = url,
        .method = method,
        .timeout_ms = timeout_ms,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .keep_alive_enable = true,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NULL;
    esp_http_client_set_header(c, "User-Agent", "muninn-knob/1");
    if (s_token[0]) {
        char auth[120];
        snprintf(auth, sizeof auth, "Bearer %s", s_token);
        esp_http_client_set_header(c, "Authorization", auth);
    }
    return c;
}

/* One request; the whole answer into out (PSRAM, NUL-terminated). Returns the HTTP status, or -1. */
static int http(const char *path, esp_http_client_method_t method, const char *json, body_t *out)
{
    esp_http_client_handle_t c = client_new(path, method, 15000);
    if (!c) return -1;
    int wlen = json ? (int)strlen(json) : 0;
    if (json) esp_http_client_set_header(c, "Content-Type", "application/json");
    int status = -1;
    if (esp_http_client_open(c, wlen) == ESP_OK) {
        if (!wlen || esp_http_client_write(c, json, wlen) == wlen) {
            esp_http_client_fetch_headers(c);
            status = esp_http_client_get_status_code(c);
            if (out) {
                out->len = 0;
                for (;;) {
                    if (out->cap - out->len < 2048) {
                        int cap = out->cap ? out->cap * 2 : 8192;
                        char *nb = heap_caps_realloc(out->buf, cap, MALLOC_CAP_SPIRAM);
                        if (!nb) break;
                        out->buf = nb; out->cap = cap;
                    }
                    int n = esp_http_client_read(c, out->buf + out->len, out->cap - out->len - 1);
                    if (n <= 0) break;
                    out->len += n;
                }
                if (out->buf) out->buf[out->len] = 0;
            }
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return status;
}

/* ---------------------------------------------------------------- pairing */

static bool pair(void)
{
    body_t b = {0};
    char poll[64] = "";
    int64_t expires = 0;
    bool ok = false;
    while (s_shown) {
        if (!poll[0] || now_ms() > expires) {
            set_state(ST_PAIRING);
            int st = http("/api/device/pair/start", HTTP_METHOD_POST, "{\"name\":\"Knob\"}", &b);
            cJSON *j = st == 200 ? cJSON_Parse(b.buf) : NULL;
            const char *code = j ? cJSON_GetStringValue(cJSON_GetObjectItem(j, "code")) : NULL;
            const char *p = j ? cJSON_GetStringValue(cJSON_GetObjectItem(j, "poll")) : NULL;
            if (code && p) {
                lock(); strlcpy(s_code, code, sizeof s_code); unlock();
                strlcpy(poll, p, sizeof poll);
                expires = now_ms() + 9 * 60 * 1000;
            }
            cJSON_Delete(j);
            ui_update_locked_from_task();
            if (!code) { vTaskDelay(pdMS_TO_TICKS(5000)); continue; }
        }
        vTaskDelay(pdMS_TO_TICKS(3000));
        char req[96];
        snprintf(req, sizeof req, "{\"poll\":\"%s\"}", poll);
        if (http("/api/device/pair/poll", HTTP_METHOD_POST, req, &b) != 200) continue;
        cJSON *j = cJSON_Parse(b.buf);
        const char *status = j ? cJSON_GetStringValue(cJSON_GetObjectItem(j, "status")) : NULL;
        if (status && !strcmp(status, "paired")) {
            const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(j, "token"));
            if (t) { token_save(t); ok = true; knob_haptic_buzz(); }
        } else if (status && !strcmp(status, "expired")) {
            poll[0] = 0;
        }
        cJSON_Delete(j);
        if (ok) break;
    }
    lock(); s_code[0] = 0; unlock();
    free(b.buf);
    return ok;
}

/* ---------------------------------------------------------------- pins */

/* "rev N\n" then "lat,lng,fav,place_id,name\n" per pin. Returns the HTTP status. */
static int load_pins(void)
{
    body_t b = {0};
    int st = http("/api/device/pins?fmt=lines", HTTP_METHOD_GET, NULL, &b);
    if (st != 200 || !b.buf) { free(b.buf); return st; }
    int lines = 0;
    for (int i = 0; i < b.len; i++) lines += b.buf[i] == '\n';
    globe_pin_t *pins = heap_caps_calloc(lines + 1, sizeof(globe_pin_t), MALLOC_CAP_SPIRAM);
    char **ids = heap_caps_calloc(lines + 1, sizeof(char *), MALLOC_CAP_SPIRAM);
    char **names = heap_caps_calloc(lines + 1, sizeof(char *), MALLOC_CAP_SPIRAM);
    if (!pins || !ids || !names) { free(pins); free(ids); free(names); free(b.buf); return -1; }
    int n = 0, rev = 0;
    char *save = NULL;
    for (char *line = strtok_r(b.buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if (!strncmp(line, "rev ", 4)) { rev = atoi(line + 4); continue; }
        char *f[5] = {line};
        int k = 1;
        for (char *c = line; *c && k < 5; c++) if (*c == ',') { *c = 0; f[k++] = c + 1; }
        if (k < 5) continue;
        pins[n].lat = strtof(f[0], NULL);
        pins[n].lng = strtof(f[1], NULL);
        pins[n].fav = f[2][0] == '1';
        ids[n] = f[3];
        names[n] = f[4];
        n++;
    }
    lock();
    char *old_text = s_pin_text; globe_pin_t *old_pins = s_pins; char **old_ids = s_ids, **old_names = s_names;
    char *sel_id = (s_selected >= 0 && s_selected < s_npins) ? strdup(s_ids[s_selected]) : NULL;
    s_pin_text = b.buf; s_pins = pins; s_ids = ids; s_names = names; s_npins = n; s_pins_rev = rev;
    s_selected = -1;
    if (sel_id) { for (int i = 0; i < n; i++) if (!strcmp(ids[i], sel_id)) s_selected = i; free(sel_id); }
    unlock();
    free(old_text); free(old_pins); free(old_ids); free(old_names);
    ESP_LOGI(TAG, "%d pins (rev %d)", n, rev);
    kick_render();
    return 200;
}

/* ---------------------------------------------------------------- clouds */

/* Today's clouds, once per boot: Muninn's /api/clouds snapshot (NASA VIIRS, 1024 x 512 JPEG),
   decoded at half size and turned into the phone's cloud mask. */
static bool s_clouds_done;

static void load_clouds(void)
{
    if (s_clouds_done) return;
    body_t b = {0};
    if (http("/api/clouds", HTTP_METHOD_GET, NULL, &b) != 200 || b.len < 1000) { free(b.buf); return; }
    const int W = 512, H = 256;
    uint8_t *rgb = heap_caps_malloc(W * H * 3, MALLOC_CAP_SPIRAM);
    uint8_t *mask = heap_caps_malloc(W * H, MALLOC_CAP_SPIRAM);
    if (rgb && mask) {
        esp_jpeg_image_cfg_t cfg = {
            .indata = (uint8_t *)b.buf,
            .indata_size = b.len,
            .outbuf = rgb,
            .outbuf_size = W * H * 3,
            .out_format = JPEG_IMAGE_FORMAT_RGB888,
            .out_scale = JPEG_IMAGE_SCALE_1_2,
        };
        esp_jpeg_image_output_t out;
        if (esp_jpeg_decode(&cfg, &out) == ESP_OK && out.width == W && out.height == H) {
            for (int i = 0; i < W * H; i++) mask[i] = globe_cloud_mask(rgb[3 * i], rgb[3 * i + 1], rgb[3 * i + 2]);
            lock();
            globe_set_clouds(mask, W, H);
            unlock();
            mask = NULL;   /* the globe keeps it */
            s_clouds_done = true;
            ESP_LOGI(TAG, "clouds loaded");
            kick_render();
        } else {
            ESP_LOGW(TAG, "clouds: could not decode the snapshot");
        }
    }
    free(rgb);
    free(mask);
    free(b.buf);
}

/* ---------------------------------------------------------------- the stream */

static void on_event(const char *ev, const char *data)
{
    cJSON *j = cJSON_Parse(data);
    if (!j) return;
    if (!strcmp(ev, "hello") || !strcmp(ev, "presence")) {
        cJSON *ph = cJSON_GetObjectItem(j, "phones");
        lock(); s_phones = cJSON_IsNumber(ph) ? ph->valueint : 0; unlock();
        cJSON *v = cJSON_GetObjectItem(j, "view");
        /* a fresh knob picks up where the phone left the globe */
        if (!strcmp(ev, "hello") && cJSON_IsObject(v)) {
            lock();
            s_target.lat = cJSON_GetNumberValue(cJSON_GetObjectItem(v, "lat"));
            s_target.lng = cJSON_GetNumberValue(cJSON_GetObjectItem(v, "lng"));
            s_target.zoom = fmaxf(GLOBE_MIN_ZOOM, fminf(GLOBE_MAX_ZOOM, (float)cJSON_GetNumberValue(cJSON_GetObjectItem(v, "zoom"))));
            unlock();
            kick_render();
        }
        cJSON *pins = cJSON_GetObjectItem(j, "pins");
        if (cJSON_IsNumber(pins) && pins->valueint != s_pins_rev && s_pins_rev) load_pins();
        ui_update_locked_from_task();
    } else if (!strcmp(ev, "view")) {
        lock();
        s_target.lat = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "lat"));
        s_target.lng = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "lng"));
        s_target.zoom = fmaxf(GLOBE_MIN_ZOOM, fminf(GLOBE_MAX_ZOOM, (float)cJSON_GetNumberValue(cJSON_GetObjectItem(j, "zoom"))));
        unlock();
        kick_render();
    } else if (!strcmp(ev, "focus")) {
        cJSON *la = cJSON_GetObjectItem(j, "lat"), *ln = cJSON_GetObjectItem(j, "lng");
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(j, "place_id"));
        lock();
        if (cJSON_IsNumber(la) && cJSON_IsNumber(ln)) {
            s_target.lat = la->valuedouble;
            s_target.lng = ln->valuedouble;
            if (s_target.zoom < FOCUS_ZOOM) s_target.zoom = FOCUS_ZOOM;
        }
        s_selected = -1;
        if (id) for (int i = 0; i < s_npins; i++) if (!strcmp(s_ids[i], id)) { s_selected = i; break; }
        unlock();
        ui_update_locked_from_task();
        kick_render();
    } else if (!strcmp(ev, "pins")) {
        load_pins();
    }
    cJSON_Delete(j);
}

/* Hold the stream until it drops or the app leaves. Returns the HTTP status (or -1). */
static int stream(void)
{
    esp_http_client_handle_t c = client_new("/api/link/stream", HTTP_METHOD_GET, 40000);
    if (!c) return -1;
    esp_http_client_set_header(c, "Accept", "text/event-stream");
    int status = -1;
    if (esp_http_client_open(c, 0) == ESP_OK) {
        esp_http_client_fetch_headers(c);
        status = esp_http_client_get_status_code(c);
        if (status == 200) {
            lock(); s_linked = true; unlock();
            ui_update_locked_from_task();
            /* One byte at a time: esp_http_client_read waits to fill whatever it is
               asked for, and an event must not sit in a buffer until the next
               heartbeat. Events are a few hundred bytes, so this costs nothing. */
            static char line[2048];
            int len = 0;
            char ev[24] = "message";
            while (s_shown) {
                char ch;
                if (esp_http_client_read(c, &ch, 1) != 1) break;   /* closed, or no heartbeat for 40 s */
                if (ch == '\r') continue;
                if (ch != '\n') {
                    if (len < (int)sizeof line - 1) line[len++] = ch;
                    continue;
                }
                line[len] = 0;
                if (!strncmp(line, "event:", 6)) strlcpy(ev, line + 6 + (line[6] == ' '), sizeof ev);
                else if (!strncmp(line, "data:", 5)) on_event(ev, line + 5 + (line[5] == ' '));
                else if (!len) strcpy(ev, "message");
                len = 0;
            }
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    lock(); s_linked = false; s_phones = 0; unlock();
    ui_update_locked_from_task();
    return status;
}

/* ---------------------------------------------------------------- network task */

static void time_start(void)
{
    if (time(NULL) > 1700000000 || esp_sntp_enabled()) return;
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_init();
}

static void net_task(void *arg)
{
    int backoff = 1;
    for (;;) {
        if (!s_shown) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); backoff = 1; continue; }
        if (!knob_wifi_wait_connected(10000)) { set_state(ST_WIFI); continue; }
        time_start();
        if (!s_token[0]) {
            if (!pair()) continue;
        }
        set_state(s_npins ? ST_GLOBE : ST_LOADING);
        int st = load_pins();
        if (st == 401) { token_save(NULL); continue; }   /* unlinked on the phone */
        if (st != 200 && !s_npins) {
            vTaskDelay(pdMS_TO_TICKS(1000 * backoff));
            backoff = backoff < 30 ? backoff * 2 : 30;
            continue;
        }
        set_state(ST_GLOBE);
        load_clouds();
        st = stream();
        if (st == 401) { token_save(NULL); continue; }
        if (st == 200) backoff = 1;
        if (s_shown) {
            vTaskDelay(pdMS_TO_TICKS(1000 * backoff));   /* a deploy restarts Muninn: come back gently */
            backoff = backoff < 30 ? backoff * 2 : 30;
        }
    }
}

/* ---------------------------------------------------------------- sender task */

static void send_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(VIEW_EVERY_MS));
        if (!s_shown || !s_linked) continue;
        char body[200], focus[160];
        lock();
        strlcpy(focus, s_focus_out, sizeof focus);
        s_focus_out[0] = 0;
        bool view = s_view_dirty && now_ms() - s_view_sent_ms >= VIEW_EVERY_MS;
        globe_view_t t = s_target;
        if (view) { s_view_dirty = false; s_view_sent_ms = now_ms(); }
        unlock();
        if (focus[0]) {
            snprintf(body, sizeof body, "{\"place_id\":\"%s\"}", focus);
            http("/api/link/focus", HTTP_METHOD_POST, body, NULL);
        }
        if (view) {
            snprintf(body, sizeof body, "{\"lat\":%.6f,\"lng\":%.6f,\"zoom\":%.3f}", t.lat, t.lng, t.zoom);
            http("/api/link/view", HTTP_METHOD_POST, body, NULL);
        }
    }
}

static void moved_by_knob(void)
{
    s_view_dirty = true;
    kick_render();
    if (s_send_task) xTaskNotifyGive(s_send_task);
}

/* ---------------------------------------------------------------- app */

extern const uint8_t relief_bin_start[] asm("_binary_relief_bin_start");
extern const uint8_t relief_bin_end[] asm("_binary_relief_bin_end");

static void init(void)
{
    s_mx = xSemaphoreCreateMutex();
    /* the baked hillshade: copied to PSRAM (faster than reading flash at random), or read in place */
    size_t n = relief_bin_end - relief_bin_start;
    uint8_t *relief = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (relief) memcpy(relief, relief_bin_start, n);
    globe_set_relief(relief ? relief : relief_bin_start);
    token_load();
}

static void enter(lv_obj_t *root)
{
    if (!s_buf[0]) {
        for (int i = 0; i < 2; i++) {
            s_buf[i] = heap_caps_malloc(GLOBE_W * GLOBE_H * 2, MALLOC_CAP_SPIRAM);
            if (s_buf[i]) memset(s_buf[i], 0, GLOBE_W * GLOBE_H * 2);
        }
    }
    if (!s_buf[0] || !s_buf[1]) {
        knob_ui_placeholder(root, LV_SYMBOL_GPS, "Muninn", "Not enough memory for the globe.", ACCENT);
        return;
    }
    s_root = root;
    s_canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(s_canvas, s_buf[s_front], GLOBE_W, GLOBE_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_center(s_canvas);
    lv_obj_add_flag(s_canvas, LV_OBJ_FLAG_IGNORE_LAYOUT);

    /* the pairing card */
    s_pair = lv_obj_create(root);
    lv_obj_remove_style_all(s_pair);
    lv_obj_set_size(s_pair, GLOBE_W, GLOBE_H);
    lv_obj_set_style_bg_color(s_pair, lv_color_hex(0x0e1014), 0);
    lv_obj_set_style_bg_opa(s_pair, LV_OPA_COVER, 0);
    knob_ui_title(s_pair, "Muninn", ACCENT);
    s_code_lbl = lv_label_create(s_pair);
    lv_obj_set_style_text_font(s_code_lbl, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_code_lbl, lv_color_hex(0xf7f0dc), 0);
    lv_obj_set_style_text_letter_space(s_code_lbl, 4, 0);
    lv_obj_align(s_code_lbl, LV_ALIGN_CENTER, 0, -10);
    s_pair_hint = lv_label_create(s_pair);
    lv_obj_set_style_text_font(s_pair_hint, &knob_font_16, 0);
    lv_obj_set_style_text_color(s_pair_hint, lv_color_hex(0xb3a486), 0);
    lv_obj_set_style_text_align(s_pair_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_pair_hint, 260);
    lv_obj_align(s_pair_hint, LV_ALIGN_CENTER, 0, 60);

    /* over the globe: the picked place's name, and the link state */
    s_top = lv_label_create(root);
    lv_obj_set_style_text_font(s_top, &knob_font_16, 0);
    lv_obj_set_style_text_color(s_top, lv_color_hex(0x3a2f1e), 0);
    lv_obj_set_style_bg_color(s_top, lv_color_hex(0xf7f0dc), 0);
    lv_obj_set_style_bg_opa(s_top, LV_OPA_90, 0);
    lv_obj_set_style_pad_hor(s_top, 10, 0);
    lv_obj_set_style_pad_ver(s_top, 4, 0);
    lv_obj_set_style_radius(s_top, 10, 0);
    lv_obj_set_style_text_align(s_top, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_top, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_top, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(s_top, 220, 0);
    lv_obj_align(s_top, LV_ALIGN_TOP_MID, 0, 46);
    s_bottom = lv_label_create(root);
    lv_obj_set_style_text_font(s_bottom, &knob_font_14, 0);
    lv_obj_set_style_text_color(s_bottom, lv_color_hex(0x7c6b4e), 0);
    lv_obj_align(s_bottom, LV_ALIGN_BOTTOM_MID, 0, -26);

    s_shown = true;
    if (!s_render_task) {
        s_job_go = xSemaphoreCreateBinary();
        s_job_done = xSemaphoreCreateBinary();
        TaskHandle_t helper = NULL;
        if (s_job_go && s_job_done && xTaskCreatePinnedToCoreWithCaps(helper_task, "muninn_draw2", 8192, NULL, 4, &helper, 0, MALLOC_CAP_SPIRAM) == pdPASS) {
            globe_set_runner(two_cores);
        }
        xTaskCreatePinnedToCoreWithCaps(render_task, "muninn_draw", 8192, NULL, 4, &s_render_task, 1, MALLOC_CAP_SPIRAM);
    }
    /* HTTPS needs room: the net task also fetches pins from inside the open stream. */
    if (!s_net_task) xTaskCreate(net_task, "muninn_net", 16384, NULL, 5, &s_net_task);
    if (!s_send_task) xTaskCreateWithCaps(send_task, "muninn_send", 12288, NULL, 5, &s_send_task, MALLOC_CAP_SPIRAM);
    /* A task that couldn't be created leaves a NULL handle, and notifying NULL aborts. */
    if (!s_net_task || !s_render_task) {
        s_shown = false;
        lv_obj_clean(root);
        s_root = s_canvas = s_pair = s_code_lbl = s_pair_hint = s_top = s_bottom = NULL;
        knob_ui_placeholder(root, LV_SYMBOL_GPS, "Muninn", "Not enough memory. Restart the knob.", ACCENT);
        return;
    }
    ui_update();
    xTaskNotifyGive(s_net_task);
    kick_render();
}

static bool input(const knob_input_t *in)
{
    lock();
    state_t st = s_state;
    unlock();
    if (st != ST_GLOBE) {
        if (in->kind == KNOB_IN_TAP && st == ST_PAIRING) return true;   /* nothing to do; the code refreshes itself */
        return in->kind == KNOB_IN_ROTATE;
    }
    switch (in->kind) {
    case KNOB_IN_ROTATE:
        lock();
        s_target.zoom = fmaxf(GLOBE_MIN_ZOOM, fminf(GLOBE_MAX_ZOOM, s_target.zoom + in->delta * ZOOM_STEP));
        unlock();
        moved_by_knob();
        return true;
    case KNOB_IN_DRAG:
        s_dragging = in->phase != KNOB_DRAG_END;
        lock();
        globe_pan(&s_target, in->dx, in->dy);
        /* the finger moves the globe at once, no easing */
        s_view.lat = s_target.lat;
        s_view.lng = s_target.lng;
        unlock();
        moved_by_knob();
        return true;
    case KNOB_IN_TAP: {
        lock();
        int best = -1, bd = 26 * 26;
        for (int i = 0; i < s_hits.n; i++) {
            int dx = s_hits.hit[i].x - in->x, dy = s_hits.hit[i].y - in->y, d = dx * dx + dy * dy;
            int reach = s_hits.hit[i].r + 14;
            if (d < reach * reach && d < bd) { bd = d; best = i; }
        }
        bool zoomed = false, picked = false;
        if (best >= 0 && s_hits.hit[best].count > 1) {
            /* a coin: open it up */
            s_target.lat = s_hits.hit[best].lat;
            s_target.lng = s_hits.hit[best].lng;
            s_target.zoom = fminf(GLOBE_MAX_ZOOM, s_target.zoom + 2.0f);
            s_selected = -1;
            zoomed = true;
        } else if (best >= 0) {
            /* one place: show its name here, open it on the phone */
            s_selected = s_hits.hit[best].pin;
            if (s_selected >= 0 && s_selected < s_npins) strlcpy(s_focus_out, s_ids[s_selected], sizeof s_focus_out);
            picked = true;
        } else {
            s_selected = -1;
        }
        unlock();
        if (zoomed) { knob_haptic_click(); moved_by_knob(); }
        if (picked) { knob_haptic_buzz(); if (s_send_task) xTaskNotifyGive(s_send_task); }
        ui_update();
        kick_render();
        return true;
    }
    default:
        return false;   /* long press goes home */
    }
}

static void leave(void)
{
    s_shown = false;
    s_root = s_canvas = s_pair = s_code_lbl = s_pair_hint = s_top = s_bottom = NULL;
    /* the tasks notice s_shown and go to sleep; the stream closes on its next read */
}

const knob_app_t app_muninn = {
    .id = "muninn",
    .name = "Muninn",
    .icon = LV_SYMBOL_GPS,
    .needs = KNOB_NEEDS_WIFI | KNOB_NEEDS_DRAG,
    .accent_rgb = ACCENT,
    .init = init,
    .enter = enter,
    .input = input,
    .leave = leave,
};
