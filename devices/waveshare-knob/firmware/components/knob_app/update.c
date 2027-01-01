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
#include "esp_crt_bundle.h"
#include "esp_http_server.h"
#include "esp_https_ota.h"
#include "esp_log.h"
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

static void github_task(void *arg)
{
    static char url[URL_MAX];
    esp_https_ota_handle_t ota = NULL;
    esp_app_desc_t desc;
    wifi_full_speed();

    strlcpy(url, CONFIG_KNOB_UPDATE_URL, sizeof url);
    esp_http_client_config_t http;
    http_config(&http, url);
    esp_https_ota_config_t cfg = {.http_config = &http};

    if (!resolve(url)) {
        fail(s_why);
    } else if (esp_https_ota_begin(&cfg, &ota) != ESP_OK) {
        fail("The download didn't start");
    } else if (esp_https_ota_get_img_desc(ota, &desc) != ESP_OK) {
        fail("Couldn't read the download");
    } else if (!is_knob_os(&desc)) {
        fail("That isn't a Knob OS build");
    } else if (!memcmp(desc.app_elf_sha256, esp_app_get_description()->app_elf_sha256,
                       sizeof desc.app_elf_sha256)) {
        s_state = KNOB_UPDATE_CURRENT;
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    } else {
        s_state = KNOB_UPDATE_INSTALLING;
        int total = esp_https_ota_get_image_size(ota);
        esp_err_t err;
        while ((err = esp_https_ota_perform(ota)) == ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
            if (total > 0) s_percent = (int)(100LL * esp_https_ota_get_image_len_read(ota) / total);
        }
        if (err != ESP_OK || !esp_https_ota_is_complete_data_received(ota)) {
            fail("Download stopped early");
        } else {
            err = esp_https_ota_finish(ota);
            ota = NULL;
            if (err == ESP_OK) finish();
            else fail("The download was damaged");
        }
    }
    if (ota) esp_https_ota_abort(ota);
    vTaskDelete(NULL);
}

void knob_update_from_github(void)
{
    if (!claim(KNOB_UPDATE_CHECKING)) return;
    if (xTaskCreate(github_task, "ota_github", 12288, NULL, 5, NULL) != pdPASS) fail("Out of memory");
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
    static char buf[4096];
    _Static_assert(sizeof buf >= HEAD_LEN, "header must fit in one chunk");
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
        int len = total - done < (int)sizeof buf ? total - done : (int)sizeof buf;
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
