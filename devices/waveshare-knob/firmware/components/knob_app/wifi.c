/*
 * wifi.c - station mode, started lazily the first time an app needs it.
 * Credentials: NVS namespace "wifi" (keys ssid/pass) if set, else the
 * CONFIG_KNOB_WIFI_SSID / CONFIG_KNOB_WIFI_PASSWORD build defaults.
 */
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "knob_internal.h"

static const char *TAG = "knob_wifi";

#define BIT_CONNECTED BIT0

static EventGroupHandle_t s_events;
static esp_netif_t *s_netif;
static bool s_started;
static char s_ip[16];
static int s_retry;
static volatile bool s_scanning;
static char s_ssid[33];

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_ssid[0]) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_events, BIT_CONNECTED);
        s_ip[0] = 0;
        s_retry++;
        /* Never give up (the driver paces retries), but not while a scan runs. */
        if (s_ssid[0] && !s_scanning) esp_wifi_connect();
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
    memset(cfg, 0, sizeof *cfg);
    strlcpy((char *)cfg->sta.ssid, CONFIG_KNOB_WIFI_SSID, sizeof cfg->sta.ssid);
    strlcpy((char *)cfg->sta.password, CONFIG_KNOB_WIFI_PASSWORD, sizeof cfg->sta.password);
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof cfg->sta.ssid;
        if (nvs_get_str(h, "ssid", (char *)cfg->sta.ssid, &n) == ESP_OK) {
            n = sizeof cfg->sta.password;
            if (nvs_get_str(h, "pass", (char *)cfg->sta.password, &n) != ESP_OK) cfg->sta.password[0] = 0;
        }
        nvs_close(h);
    }
    cfg->sta.threshold.authmode = cfg->sta.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    strlcpy(s_ssid, (const char *)cfg->sta.ssid, sizeof s_ssid);
    cfg->sta.pmf_cfg.capable = true;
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

esp_err_t knob_wifi_set_credentials(const char *ssid, const char *password)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open("wifi", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    nvs_set_str(h, "ssid", ssid);
    nvs_set_str(h, "pass", password ? password : "");
    err = nvs_commit(h);
    nvs_close(h);
    if (s_started) {
        wifi_config_t cfg;
        load_credentials(&cfg);
        esp_wifi_disconnect();
        esp_wifi_set_config(WIFI_IF_STA, &cfg);
        esp_wifi_connect();
    } else {
        wifi_start();
    }
    return err;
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
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READWRITE, &h) == ESP_OK) {
        /* An empty saved name means "none", even if the build has a default. */
        nvs_set_str(h, "ssid", "");
        nvs_set_str(h, "pass", "");
        nvs_commit(h);
        nvs_close(h);
    }
    s_ssid[0] = 0;
    if (s_started) {
        wifi_config_t cfg = {0};
        esp_wifi_disconnect();
        esp_wifi_set_config(WIFI_IF_STA, &cfg);
    }
}

int knob_wifi_scan(knob_wifi_ap_t *out, int max)
{
    wifi_start();
    s_scanning = true;
    if (!knob_wifi_is_connected()) esp_wifi_disconnect();   /* stop a connect attempt so the scan can run */
    wifi_scan_config_t sc = {.show_hidden = false};
    esp_err_t err = esp_wifi_scan_start(&sc, true);
    uint16_t n = 0;
    wifi_ap_record_t *recs = NULL;
    if (err == ESP_OK) {
        esp_wifi_scan_get_ap_num(&n);
        if (n > 40) n = 40;
        recs = calloc(n ? n : 1, sizeof *recs);
        if (recs && esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) n = 0;
    } else {
        ESP_LOGW(TAG, "scan failed: %s", esp_err_to_name(err));
    }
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
    return count;
}
