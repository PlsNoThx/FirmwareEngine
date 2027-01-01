/*
 * update.c - firmware updates over Wi-Fi, so only the first install needs a cable.
 *
 * Two ways in, both from Settings > Update:
 *   - tap the knob: download the newest build from GitHub (CONFIG_KNOB_UPDATE_URL)
 *   - open http://knob.local on a phone or iPad: press "Install latest", or
 *     upload a knob_os.bin
 * Builds go into the other OTA slot. A new build has to be confirmed (the
 * launcher does it when you open an app) or the bootloader goes back.
 */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "mdns.h"
#include "knob_services.h"
#include "knob_internal.h"

static const char *TAG = "knob_update";

/* Image header + first segment header come before the app description. */
#define DESC_OFFSET (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t))
#define HEAD_LEN    (DESC_OFFSET + sizeof(esp_app_desc_t))

static _Atomic int s_state = KNOB_UPDATE_IDLE;
static _Atomic int s_percent;
static const char *s_error = "";
static httpd_handle_t s_server;

knob_update_state_t knob_update_state(void) { return s_state; }
int knob_update_percent(void) { return s_percent; }
const char *knob_update_error(void) { return s_error; }

bool knob_update_unconfirmed(void)
{
    esp_ota_img_states_t st;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK &&
           st == ESP_OTA_IMG_PENDING_VERIFY;
}

void knob_update_confirm(void)
{
    if (knob_update_unconfirmed()) esp_ota_mark_app_valid_cancel_rollback();
}

/* Only one install at a time, whether it came from the knob or a browser. */
static bool claim(knob_update_state_t next)
{
    int cur = atomic_load(&s_state);
    if (cur == KNOB_UPDATE_CHECKING || cur == KNOB_UPDATE_INSTALLING || cur == KNOB_UPDATE_DONE) return false;
    if (!atomic_compare_exchange_strong(&s_state, &cur, next)) return false;
    s_percent = 0;
    s_error = "";
    return true;
}

/* Full-speed Wi-Fi for a transfer. With Bluetooth on, the radio is shared and
 * Wi-Fi has to keep modem sleep (ESP-IDF aborts otherwise). */
static void wifi_full_speed(void)
{
    if (!knob_ble_running()) esp_wifi_set_ps(WIFI_PS_NONE);
}

static void fail(const char *why)
{
    ESP_LOGE(TAG, "%s", why);
    s_error = why;
    s_state = KNOB_UPDATE_FAILED;
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
}

static bool is_knob_os(const esp_app_desc_t *d)
{
    return d->magic_word == ESP_APP_DESC_MAGIC_WORD &&
           !strncmp(d->project_name, esp_app_get_description()->project_name, sizeof d->project_name);
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1500));   /* let the screen and the browser hear about it */
    esp_restart();
}

static void finish(void)
{
    s_percent = 100;
    s_state = KNOB_UPDATE_DONE;
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
}

/* ---------------- from GitHub ---------------- */
#define URL_MAX 2048
#define HTTP_BUF 4096   /* GitHub's headers and signed URLs are long */

static char s_location[URL_MAX];
static char s_why[64];

static esp_err_t on_http(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key, "Location")) {
        strlcpy(s_location, e->header_value, sizeof s_location);
    }
    return ESP_OK;
}

static void http_config(esp_http_client_config_t *c, const char *url)
{
    *c = (esp_http_client_config_t){
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .buffer_size = HTTP_BUF,
        .buffer_size_tx = HTTP_BUF,
        .keep_alive_enable = true,
    };
}

/* GitHub answers with a redirect to another host. Follow it here, one fresh
 * client per hop, so the download starts on a connection with no leftovers
 * from the redirect. url holds URL_MAX bytes and ends up as the final one. */
static bool resolve(char *url)
{
    for (int hop = 0; hop < 5; hop++) {
        esp_http_client_config_t cfg;
        http_config(&cfg, url);
        cfg.event_handler = on_http;
        cfg.disable_auto_redirect = true;
        s_location[0] = 0;
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (!c) return false;
        int status = -1;
        if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0) {
            status = esp_http_client_get_status_code(c);
        }
        esp_http_client_cleanup(c);
        if (status == 200) return true;
        if (status < 300 || status > 399 || !s_location[0]) {
            snprintf(s_why, sizeof s_why, status < 0 ? "Couldn't reach GitHub" : "GitHub answered %d", status);
            return false;
        }
        strlcpy(url, s_location, URL_MAX);
    }
    strlcpy(s_why, "Too many redirects", sizeof s_why);
    return false;
}

#define STALL_TRIES 5    /* attempts in a row with no new data before giving up */

static char s_chunk[4096];   /* one install at a time (claim), so one buffer */
_Static_assert(sizeof s_chunk >= HEAD_LEN, "header must fit in one chunk");

typedef struct {
    const esp_partition_t *slot;
    esp_ota_handle_t ota;
    int done, total;
    bool current;            /* GitHub's build is the one running */
} download_t;

/* One connection: carry on from d->done until the end, a stall or a drop.
 * Returns NULL to try again, else why it can't go on. */
static const char *fetch_more(download_t *d, char *url)
{
    esp_http_client_config_t cfg;
    http_config(&cfg, url);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NULL;
    char range[32];
    if (d->done) {
        snprintf(range, sizeof range, "bytes=%d-", d->done);
        esp_http_client_set_header(c, "Range", range);
    }
    const char *why = NULL;
    if (esp_http_client_open(c, 0) != ESP_OK) goto out;
    int64_t length = esp_http_client_fetch_headers(c);
    int status = esp_http_client_get_status_code(c);
    if (length <= 0 || status != (d->done ? 206 : 200)) goto out;
    if (!d->done) {
        if (length < (int)HEAD_LEN || length > (int)d->slot->size) {
            why = "The download is the wrong size";
            goto out;
        }
        d->total = (int)length;
    }
    while (d->done < d->total) {
        int want = d->total - d->done < (int)sizeof s_chunk ? d->total - d->done : (int)sizeof s_chunk;
        int n = esp_http_client_read(c, s_chunk, want);
        if (n <= 0) break;   /* timed out or closed: reconnect */
        if (!d->done) {
            if (n < (int)HEAD_LEN) break;
            esp_app_desc_t desc;
            memcpy(&desc, s_chunk + DESC_OFFSET, sizeof desc);
            if (!is_knob_os(&desc)) { why = "That isn't a Knob OS build"; break; }
            if (!memcmp(desc.app_elf_sha256, esp_app_get_description()->app_elf_sha256,
                        sizeof desc.app_elf_sha256)) { d->current = true; break; }
            if (esp_ota_begin(d->slot, OTA_WITH_SEQUENTIAL_WRITES, &d->ota) != ESP_OK) {
                why = "Couldn't start the update";
                break;
            }
            s_state = KNOB_UPDATE_INSTALLING;
        }
        if (esp_ota_write(d->ota, s_chunk, n) != ESP_OK) { why = "Couldn't write to flash"; break; }
        d->done += n;
        s_percent = (int)(100LL * d->done / d->total);
    }
out:
    esp_http_client_cleanup(c);
    return why;
}

/* Download and install, resuming where it left off after a stall.
 * Returns NULL on success (or d.current), else what went wrong. */
static const char *download(download_t *d)
{
    static char url[URL_MAX];
    url[0] = 0;
    d->slot = esp_ota_get_next_update_partition(NULL);
    if (!d->slot) return "No space for an update";

    for (int tries = 0; tries < STALL_TRIES; tries++) {
        if (tries) vTaskDelay(pdMS_TO_TICKS(2000));
        if (!url[0]) {
            strlcpy(url, CONFIG_KNOB_UPDATE_URL, sizeof url);
            if (!resolve(url)) { url[0] = 0; continue; }
        }
        int before = d->done;
        const char *why = fetch_more(d, url);
        if (why) return why;
        if (d->current || (d->total && d->done == d->total)) return NULL;
        if (d->done > before) tries = -1;   /* progress: start counting again */
        else url[0] = 0;                    /* the signed address may have expired */
    }
    if (d->done) return "Download stopped early";
    return s_why[0] ? s_why : "The download didn't start";
}

static void github_task(void *arg)
{
    download_t d = {0};
    wifi_full_speed();
    s_why[0] = 0;

    const char *why = download(&d);
    if (!why && d.current) {
        s_state = KNOB_UPDATE_CURRENT;
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    } else {
        if (!why) {
            esp_err_t err = esp_ota_end(d.ota);   /* checks the image */
            d.ota = 0;
            if (err != ESP_OK) why = "The download was damaged";
            else if (esp_ota_set_boot_partition(d.slot) != ESP_OK) why = "Couldn't switch to the new build";
        }
        if (why) fail(why);
        else finish();
    }
    if (d.ota) esp_ota_abort(d.ota);
    vTaskDelete(NULL);
}

/* ---- low memory: restart and update before any app has started ---------- */
#define DOWNLOAD_STACK 12288
/* Internal RAM in one piece for the task's stack, and then some for TLS. */
#define DOWNLOAD_ROOM  (DOWNLOAD_STACK + 16 * 1024)
#define BOOT_UPDATE    0x55504454u          /* "UPDT" */
static RTC_NOINIT_ATTR uint32_t s_boot_update;

static bool start_download(void)
{
    return xTaskCreate(github_task, "ota_github", DOWNLOAD_STACK, NULL, 5, NULL) == pdPASS;
}

void knob_update_from_github(void)
{
    if (!claim(KNOB_UPDATE_CHECKING)) return;
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) >= DOWNLOAD_ROOM && start_download()) return;
    ESP_LOGW(TAG, "not enough memory here; restarting to update");
    /* restarting an unconfirmed build would roll it back */
    knob_update_confirm();
    s_boot_update = BOOT_UPDATE;
    if (xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL) != pdPASS) esp_restart();
}

bool knob_update_boot_requested(void)
{
    bool yes = esp_reset_reason() == ESP_RST_SW && s_boot_update == BOOT_UPDATE;
    s_boot_update = 0;   /* once: whatever happens, the next start is normal */
    return yes;
}

void knob_update_boot_start(void)
{
    /* no memory check here: this is as good as it gets, so it can't loop */
    if (claim(KNOB_UPDATE_CHECKING) && !start_download()) fail("Out of memory");
}

/* ---------------- from a browser ---------------- */
static const char PAGE[] =
    "<!doctype html><html lang=en><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'><title>Knob update</title>"
    "<style>body{font:17px -apple-system,sans-serif;background:#000;color:#fff;max-width:420px;"
    "margin:40px auto;padding:0 20px}button,input{font:inherit;width:100%;margin:8px 0;box-sizing:border-box}"
    "button{padding:14px;border-radius:12px;border:0;background:#fff;color:#000}"
    "p{color:#9a9a9a}progress{width:100%}</style>"
    "<h1>Knob update</h1><p id=ver></p>"
    "<button id=gh>Install latest from GitHub</button>"
    "<p>Or install a file (knob_os.bin):</p><input type=file id=file accept=.bin>"
    "<button id=up>Upload and install</button>"
    "<progress id=bar max=100 value=0></progress><p id=msg></p>"
    "<p id=crash style='font:13px monospace;word-break:break-word;-webkit-user-select:all'></p>"
    "<script>"
    "const $=i=>document.getElementById(i),say=t=>$('msg').textContent=t;"
    "const N=['Ready','Checking GitHub','Installing','Already up to date','Installed. The knob is restarting.','Failed: '];"
    "let sending=false;"
    "async function poll(){if(!sending)try{const s=await(await fetch('/status')).json();"
    "$('ver').textContent='Running '+s.version;$('bar').value=s.percent;"
    "$('crash').textContent=(s.note?s.note+' | ':'')+(s.crash?'Last crash: '+s.crash:'');"
    "if(s.state)say(N[s.state]+(s.state==5?s.error:''))}catch(e){}setTimeout(poll,1000)}"
    "$('gh').onclick=()=>fetch('/github',{method:'POST',headers:{'X-Knob':'1'}});"
    "$('up').onclick=()=>{const f=$('file').files[0];if(!f)return say('Choose a file first');"
    "const x=new XMLHttpRequest();sending=true;x.open('POST','/upload');x.setRequestHeader('X-Knob','1');"
    "x.upload.onprogress=e=>{$('bar').value=100*e.loaded/e.total;say('Uploading')};"
    "x.onload=()=>{sending=false;say(x.responseText)};"
    "x.onerror=()=>{sending=false;say('Upload failed')};x.send(f)};"
    "poll();</script></html>";

static esp_err_t get_page(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, PAGE, HTTPD_RESP_USE_STRLEN);
}

/* Keep only what's safe inside a JSON string. */
static void json_safe(char *out, size_t len, const char *in)
{
    strlcpy(out, in, len);
    for (char *p = out; *p; p++) {
        if (*p < 0x20 || *p > 0x7e || *p == '"' || *p == '\\') *p = ' ';
    }
}

static esp_err_t get_status(httpd_req_t *req)
{
    static char crash[440], note[96], json[768];
    json_safe(crash, sizeof crash, knob_crash_last());
    json_safe(note, sizeof note, knob_note());
    snprintf(json, sizeof json,
             "{\"version\":\"%.31s\",\"state\":%d,\"percent\":%d,\"error\":\"%s\",\"crash\":\"%s\",\"note\":\"%s\"}",
             esp_app_get_description()->version, (int)s_state, (int)s_percent, s_error, crash, note);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

/* A custom header makes browsers refuse these requests from other websites. */
static bool from_our_page(httpd_req_t *req)
{
    return httpd_req_get_hdr_value_len(req, "X-Knob") > 0;
}

static esp_err_t refuse(httpd_req_t *req, const char *status, const char *why)
{
    httpd_resp_set_status(req, status);
    httpd_resp_sendstr(req, why);
    return ESP_FAIL;   /* closes the connection, dropping any unread body */
}

static esp_err_t post_github(httpd_req_t *req)
{
    if (!from_our_page(req)) return refuse(req, "403 Forbidden", "Use the update page");
    knob_update_from_github();
    return httpd_resp_sendstr(req, "ok");
}

/* Read exactly len bytes, riding out a few slow spots. */
static bool recv_all(httpd_req_t *req, char *buf, int len)
{
    int got = 0, timeouts = 0;
    while (got < len) {
        int n = httpd_req_recv(req, buf + got, len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
        if (n <= 0) return false;
        got += n;
    }
    return true;
}

static esp_err_t post_upload(httpd_req_t *req)
{
    char *buf = s_chunk;
    if (!from_our_page(req)) return refuse(req, "403 Forbidden", "Use the update page");

    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    int total = req->content_len;
    if (!slot || total < (int)HEAD_LEN || total > (int)slot->size) {
        return refuse(req, "400 Bad Request", "That file is the wrong size");
    }
    if (!claim(KNOB_UPDATE_INSTALLING)) return refuse(req, "409 Conflict", "An update is already running");
    wifi_full_speed();

    const char *why = NULL;
    esp_ota_handle_t ota = 0;
    int done = 0;
    while (done < total && !why) {
        int len = total - done < (int)sizeof s_chunk ? total - done : (int)sizeof s_chunk;
        if (!recv_all(req, buf, len)) {
            why = "The upload stopped early";
        } else if (done == 0) {
            esp_app_desc_t desc;
            memcpy(&desc, buf + DESC_OFFSET, sizeof desc);
            if (!is_knob_os(&desc)) why = "That isn't a Knob OS build (use knob_os.bin, not the full image)";
            else if (esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK) why = "Couldn't start the update";
        }
        if (!why && esp_ota_write(ota, buf, len) != ESP_OK) why = "Couldn't write to flash";
        if (!why) {
            done += len;
            s_percent = (int)(100LL * done / total);
        }
    }
    if (!why) {
        esp_err_t err = esp_ota_end(ota);   /* checks the image */
        ota = 0;
        if (err != ESP_OK) why = "The file is damaged";
        else if (esp_ota_set_boot_partition(slot) != ESP_OK) why = "Couldn't switch to the new build";
    }
    if (why) {
        if (ota) esp_ota_abort(ota);
        fail(why);
        return refuse(req, "400 Bad Request", why);
    }
    finish();
    return httpd_resp_sendstr(req, "Installed. The knob is restarting.");
}

esp_err_t knob_update_server_start(void)
{
    if (s_server) return ESP_OK;
    if (s_state == KNOB_UPDATE_FAILED || s_state == KNOB_UPDATE_CURRENT) s_state = KNOB_UPDATE_IDLE;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    esp_err_t err = httpd_start(&s_server, &cfg);
    if (err != ESP_OK) return err;

    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = get_page},
        {.uri = "/status", .method = HTTP_GET, .handler = get_status},
        {.uri = "/github", .method = HTTP_POST, .handler = post_github},
        {.uri = "/upload", .method = HTTP_POST, .handler = post_upload},
    };
    for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++) {
        httpd_register_uri_handler(s_server, &routes[i]);
    }
    if (mdns_init() == ESP_OK) {
        mdns_hostname_set("knob");
        mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    }
    return ESP_OK;
}

void knob_update_server_stop(void)
{
    if (!s_server) return;
    mdns_free();
    httpd_stop(s_server);
    s_server = NULL;
}
