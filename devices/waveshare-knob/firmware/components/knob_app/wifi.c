/*
 * wifi.c - station mode, started lazily the first time an app needs it.
 * Credentials: NVS namespace "wifi" (keys ssid/pass) if set, else the
 * CONFIG_KNOB_WIFI_SSID / CONFIG_KNOB_WIFI_PASSWORD build defaults. Networks
 * joined before are kept too (key "known"), and tried in turn when the current
 * one isn't there.
 */
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "knob_internal.h"

static const char *TAG = "knob_wifi";

#define BIT_CONNECTED BIT0
#define BIT_STARTED   BIT1   /* the station is up and can scan */

static EventGroupHandle_t s_events;
static esp_netif_t *s_netif;
static bool s_started;
static char s_ip[16];
static int s_retry;
static volatile bool s_scanning;
static volatile bool s_direct;       /* the knob is its own hotspot */
static esp_netif_t *s_ap_netif;
static char s_ssid[33];

#define KNOWN_MAX 8
#define TRIES_EACH 3   /* failed joins before moving to the next known network */
static struct {
    uint8_t n;
    struct { char ssid[33]; char pass[65]; } net[KNOWN_MAX];   /* most recent first */
} s_known;
static bool s_known_loaded;

static int known_find(const char *ssid)
{
    for (int i = 0; i < s_known.n; i++) {
        if (!strcmp(s_known.net[i].ssid, ssid)) return i;
    }
    return -1;
}

static void known_remove(const char *ssid)
{
    int i = known_find(ssid);
    if (i < 0) return;
    memmove(&s_known.net[i], &s_known.net[i + 1], (s_known.n - i - 1) * sizeof s_known.net[0]);
    s_known.n--;
}

/* Put a network at the front, dropping the oldest if full. */
static void known_add(const char *ssid, const char *pass)
{
    if (!ssid[0]) return;
    known_remove(ssid);
    if (s_known.n == KNOWN_MAX) s_known.n--;
    memmove(&s_known.net[1], &s_known.net[0], s_known.n * sizeof s_known.net[0]);
    memset(&s_known.net[0], 0, sizeof s_known.net[0]);
    strlcpy(s_known.net[0].ssid, ssid, sizeof s_known.net[0].ssid);
    strlcpy(s_known.net[0].pass, pass, sizeof s_known.net[0].pass);
    s_known.n++;
}

static void make_config(wifi_config_t *cfg, const char *ssid, const char *pass)
{
    memset(cfg, 0, sizeof *cfg);
    strlcpy((char *)cfg->sta.ssid, ssid, sizeof cfg->sta.ssid);
    strlcpy((char *)cfg->sta.password, pass, sizeof cfg->sta.password);
    cfg->sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    cfg->sta.pmf_cfg.capable = true;
    strlcpy(s_ssid, ssid, sizeof s_ssid);
}

/* The current network keeps failing: point the driver at the next known one. */
static void try_next_known(void)
{
    if (!s_known.n) return;
    int i = (known_find(s_ssid) + 1) % s_known.n;   /* -1 (unknown) starts at 0 */
    if (!strcmp(s_known.net[i].ssid, s_ssid)) return;
    ESP_LOGI(TAG, "trying %s", s_known.net[i].ssid);
    wifi_config_t cfg;
    make_config(&cfg, s_known.net[i].ssid, s_known.net[i].pass);
    esp_wifi_set_config(WIFI_IF_STA, &cfg);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
        xEventGroupClearBits(s_events, BIT_STARTED);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        xEventGroupSetBits(s_events, BIT_STARTED);
        if (s_ssid[0] && !s_scanning && !s_direct) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_events, BIT_CONNECTED);
        s_ip[0] = 0;
        s_retry++;
        /* Never give up (the driver paces retries), but not while a scan runs. */
        if (s_ssid[0] && !s_scanning && !s_direct) {
            if (s_retry % TRIES_EACH == 0) try_next_known();
            esp_wifi_connect();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = data;
        snprintf(s_ip, sizeof s_ip, IPSTR, IP2STR(&ev->ip_info.ip));
        ESP_LOGI(TAG, "connected, ip %s", s_ip);
        s_retry = 0;
        xEventGroupSetBits(s_events, BIT_CONNECTED);
    }
}

static void load_credentials(wifi_config_t *cfg)
{
    char ssid[33] = "", pass[65] = "";
    strlcpy(ssid, CONFIG_KNOB_WIFI_SSID, sizeof ssid);
    strlcpy(pass, CONFIG_KNOB_WIFI_PASSWORD, sizeof pass);
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof ssid;
        if (nvs_get_str(h, "ssid", ssid, &n) == ESP_OK) {
            n = sizeof pass;
            if (nvs_get_str(h, "pass", pass, &n) != ESP_OK) pass[0] = 0;
        }
        if (!s_known_loaded) {
            n = sizeof s_known;
            if (nvs_get_blob(h, "known", &s_known, &n) != ESP_OK || n != sizeof s_known ||
                s_known.n > KNOWN_MAX) {
                memset(&s_known, 0, sizeof s_known);
            }
        }
        nvs_close(h);
    }
    s_known_loaded = true;
    if (ssid[0] && known_find(ssid) < 0) known_add(ssid, pass);   /* saved before there was a list */
    make_config(cfg, ssid, pass);
}

static esp_err_t save(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open("wifi", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    nvs_set_str(h, "ssid", ssid);
    nvs_set_str(h, "pass", pass);
    nvs_set_blob(h, "known", &s_known, sizeof s_known);
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void knob_wifi_init(void)
{
    s_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
}

static void wifi_start(void)
{
    if (s_started) return;
    s_started = true;
    s_netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(s_netif, "knob");
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));
    wifi_config_t cfg;
    load_credentials(&cfg);
    if (!cfg.sta.ssid[0]) {
        ESP_LOGW(TAG, "no Wi-Fi network set (menuconfig > Knob OS, or Settings)");
    }
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    /* Modem sleep between beacons: big battery win, small latency cost. */
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
}

bool knob_wifi_wait_connected(uint32_t ms)
{
    wifi_start();
    if (ms == 0) return knob_wifi_is_connected();
    EventBits_t b = xEventGroupWaitBits(s_events, BIT_CONNECTED, pdFALSE, pdTRUE, pdMS_TO_TICKS(ms));
    return b & BIT_CONNECTED;
}

bool knob_wifi_is_connected(void)
{
    return s_events && (xEventGroupGetBits(s_events) & BIT_CONNECTED);
}

const char *knob_wifi_ip(void) { return s_ip; }

static void load_once(void)
{
    if (!s_known_loaded) {
        wifi_config_t cfg;
        load_credentials(&cfg);
    }
}

/* Point the driver at a network and connect, starting Wi-Fi if needed. */
static void use(const char *ssid, const char *pass)
{
    s_retry = 0;
    if (s_started) {
        wifi_config_t cfg;
        make_config(&cfg, ssid, pass);
        esp_wifi_disconnect();
        esp_wifi_set_config(WIFI_IF_STA, &cfg);
        esp_wifi_connect();
    } else {
        wifi_start();   /* reads what was just saved */
    }
}

esp_err_t knob_wifi_set_credentials(const char *ssid, const char *password)
{
    const char *pass = password ? password : "";
    load_once();
    known_add(ssid, pass);
    esp_err_t err = save(ssid, pass);
    use(ssid, pass);
    return err;
}

bool knob_wifi_is_known(const char *ssid)
{
    load_once();
    return known_find(ssid) >= 0;
}

void knob_wifi_join_known(const char *ssid)
{
    load_once();
    int i = known_find(ssid);
    if (i < 0) return;
    char name[33], pass[65];
    strlcpy(name, s_known.net[i].ssid, sizeof name);
    strlcpy(pass, s_known.net[i].pass, sizeof pass);
    knob_wifi_set_credentials(name, pass);
}

const char *knob_wifi_ssid(void)
{
    if (!s_started) {
        wifi_config_t cfg;
        load_credentials(&cfg);
    }
    return s_ssid;
}

void knob_wifi_forget(void)
{
    load_once();
    known_remove(s_ssid);
    /* fall back to another known network; an empty saved name means "none",
     * even if the build has a default */
    char name[33] = "", pass[65] = "";
    if (s_known.n) {
        strlcpy(name, s_known.net[0].ssid, sizeof name);
        strlcpy(pass, s_known.net[0].pass, sizeof pass);
    }
    save(name, pass);
    if (s_started) use(name, pass);
    else strlcpy(s_ssid, name, sizeof s_ssid);
}

int knob_wifi_scan(knob_wifi_ap_t *out, int max)
{
    s_scanning = true;   /* before starting, so nothing tries to connect under us */
    wifi_start();
    xEventGroupWaitBits(s_events, BIT_STARTED, pdFALSE, pdTRUE, pdMS_TO_TICKS(3000));
    /* stop a connect attempt so the scan can run; with no network there is none */
    if (!knob_wifi_is_connected() && s_ssid[0]) esp_wifi_disconnect();
    if (!knob_ble_running()) esp_wifi_set_ps(WIFI_PS_NONE);   /* awake to listen */

    /* Try until something is heard: quick first, then longer on each channel,
     * and last just listening for beacons. */
    uint16_t n = 0;
    wifi_ap_record_t *recs = NULL;
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 4 && !n; attempt++) {
        if (attempt) vTaskDelay(pdMS_TO_TICKS(500));
        wifi_scan_config_t sc = {.show_hidden = false};
        if (attempt == 1 || attempt == 2) {
            sc.scan_time.active.min = 150;
            sc.scan_time.active.max = 400;
        } else if (attempt == 3) {
            sc.scan_type = WIFI_SCAN_TYPE_PASSIVE;
            sc.scan_time.passive = 400;
        }
        int64_t t0 = esp_timer_get_time();
        err = esp_wifi_scan_start(&sc, true);
        uint16_t found = 0;
        esp_err_t got = ESP_FAIL;
        if (err == ESP_OK) {
            esp_wifi_scan_get_ap_num(&found);
            n = found > 60 ? 60 : found;
            if (n) {
                recs = calloc(n, sizeof *recs);
                got = recs ? esp_wifi_scan_get_ap_records(&n, recs) : ESP_ERR_NO_MEM;
                if (got != ESP_OK) n = 0;
            }
        }
        ESP_LOGW(TAG, "scan %d: %s, %u networks, records %s, %d ms, free internal %u", attempt + 1,
                 esp_err_to_name(err), found, found ? esp_err_to_name(got) : "-",
                 (int)((esp_timer_get_time() - t0) / 1000),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        if (!n) {
            free(recs);
            recs = NULL;
        }
    }
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    s_scanning = false;
    if (!knob_wifi_is_connected() && s_ssid[0]) esp_wifi_connect();

    /* Records come strongest first; keep the first of each name. */
    int count = 0;
    for (int i = 0; i < n && count < max; i++) {
        const char *ssid = (const char *)recs[i].ssid;
        if (!ssid[0]) continue;
        bool dup = false;
        for (int j = 0; j < count; j++) {
            if (!strcmp(out[j].ssid, ssid)) { dup = true; break; }
        }
        if (dup) continue;
        strlcpy(out[count].ssid, ssid, sizeof out[count].ssid);
        out[count].rssi = recs[i].rssi;
        out[count].secure = recs[i].authmode != WIFI_AUTH_OPEN;
        count++;
    }
    free(recs);
    return err == ESP_OK ? count : -1;
}

/* ---------------- direct mode: a hotspot for uploading from a phone ---------------- */
bool knob_wifi_direct_start(char *password, size_t len)
{
    wifi_start();
    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.ap.ssid, KNOB_DIRECT_SSID, sizeof cfg.ap.ssid);
    /* a fresh password each time, shown only on the knob's screen */
    snprintf((char *)cfg.ap.password, sizeof cfg.ap.password, "%08u",
             (unsigned)(esp_random() % 100000000u));
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    cfg.ap.channel = 6;
    cfg.ap.max_connection = 2;

    s_direct = true;
    esp_wifi_stop();
    xEventGroupClearBits(s_events, BIT_CONNECTED);
    s_ip[0] = 0;
    if (!s_ap_netif) s_ap_netif = esp_netif_create_default_wifi_ap();
    if (!s_ap_netif || esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK ||
        esp_wifi_set_config(WIFI_IF_AP, &cfg) != ESP_OK || esp_wifi_start() != ESP_OK) {
        knob_wifi_direct_stop();
        return false;
    }
    strlcpy(password, (const char *)cfg.ap.password, len);
    return true;
}

void knob_wifi_direct_stop(void)
{
    if (!s_direct) return;
    esp_wifi_stop();
    esp_wifi_set_mode(WIFI_MODE_STA);
    s_direct = false;
    s_retry = 0;
    esp_wifi_start();   /* STA_START joins the saved network again */
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
}
