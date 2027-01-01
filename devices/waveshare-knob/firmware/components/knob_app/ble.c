/*
 * ble.c - Bluetooth LE devices: scanning and the list the user chose to
 * remember. The NimBLE host starts the first time something needs it.
 * Connecting to a device is each app's job (e.g. Mesh talks to its radio).
 */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "nvs.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_store.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "knob_internal.h"

static const char *TAG = "knob_ble";

#define BIT_SYNCED    BIT0
#define BIT_SCAN_DONE BIT1
#define SCAN_MAX      24

static EventGroupHandle_t s_ev;
static bool s_started;
static uint8_t s_own_addr_type;

/* Meshtastic's BLE service, 6ba1b218-15a8-461f-9fa8-5dcae273eafd (little-endian). */
static const ble_uuid128_t MESHTASTIC_UUID = BLE_UUID128_INIT(
    0xfd, 0xea, 0x73, 0xe2, 0xca, 0x5d, 0xa8, 0x9f, 0x1f, 0x46, 0xa8, 0x15, 0x18, 0xb2, 0xa1, 0x6b);

static knob_ble_dev_t s_found[SCAN_MAX];
static int s_nfound;

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    xEventGroupSetBits(s_ev, BIT_SYNCED);
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_store_config_init(void);   /* NimBLE has no header for it */

bool knob_ble_running(void) { return s_started; }

uint8_t knob_ble_own_addr_type(void) { return s_own_addr_type; }

bool knob_ble_host_start(void)
{
    if (!s_ev) s_ev = xEventGroupCreate();
    if (!s_started) {
        if (nimble_port_init() != ESP_OK) {
            ESP_LOGE(TAG, "NimBLE init failed");
            return false;
        }
        ble_hs_cfg.sync_cb = on_sync;
        /* Bond without a passkey (the knob has no keyboard), so a phone reconnects by itself. */
        ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
        ble_hs_cfg.sm_bonding = 1;
        ble_hs_cfg.sm_sc = 1;
        ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
        ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
        ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
        ble_svc_gap_init();
        ble_svc_gatt_init();
        ble_svc_gap_device_name_set("Knob");
        ble_store_config_init();
        nimble_port_freertos_init(host_task);
        s_started = true;
    }
    return xEventGroupWaitBits(s_ev, BIT_SYNCED, pdFALSE, pdTRUE, pdMS_TO_TICKS(3000)) & BIT_SYNCED;
}

static int gap_cb(struct ble_gap_event *ev, void *arg)
{
    if (ev->type == BLE_GAP_EVENT_DISC_COMPLETE) {
        xEventGroupSetBits(s_ev, BIT_SCAN_DONE);
        return 0;
    }
    if (ev->type != BLE_GAP_EVENT_DISC) return 0;

    struct ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, ev->disc.data, ev->disc.length_data) != 0) return 0;

    /* Find or add this address (scan responses arrive as a second report). */
    int i;
    for (i = 0; i < s_nfound; i++) {
        if (!memcmp(s_found[i].addr, ev->disc.addr.val, 6)) break;
    }
    if (i == s_nfound) {
        if (s_nfound >= SCAN_MAX) return 0;
        memset(&s_found[i], 0, sizeof s_found[i]);
        memcpy(s_found[i].addr, ev->disc.addr.val, 6);
        s_found[i].addr_type = ev->disc.addr.type;
        s_nfound++;
    }
    knob_ble_dev_t *d = &s_found[i];
    d->rssi = ev->disc.rssi;
    if (f.name && f.name_len && !d->name[0]) {
        size_t n = f.name_len < sizeof d->name - 1 ? f.name_len : sizeof d->name - 1;
        memcpy(d->name, f.name, n);
        d->name[n] = 0;
    }
    for (int u = 0; u < f.num_uuids128; u++) {
        if (ble_uuid_cmp(&f.uuids128[u].u, &MESHTASTIC_UUID.u) == 0) strlcpy(d->kind, "Meshtastic", sizeof d->kind);
    }
    return 0;
}

int knob_ble_scan(knob_ble_dev_t *out, int max, uint32_t ms)
{
    if (!knob_ble_host_start()) return 0;
    s_nfound = 0;
    xEventGroupClearBits(s_ev, BIT_SCAN_DONE);
    struct ble_gap_disc_params p = {
        .passive = 0,              /* active: ask for scan responses, which carry names */
        .filter_duplicates = 1,
    };
    int rc = ble_gap_disc(s_own_addr_type, ms, &p, gap_cb, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "scan failed: %d", rc);
        return 0;
    }
    xEventGroupWaitBits(s_ev, BIT_SCAN_DONE, pdTRUE, pdTRUE, pdMS_TO_TICKS(ms + 1000));

    /* Named first, then by signal. */
    int count = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (;;) {
            int best = -1;
            for (int i = 0; i < s_nfound; i++) {
                if (s_found[i].rssi == 127) continue;            /* already taken */
                bool named = s_found[i].name[0];
                if (named != (pass == 0)) continue;
                if (best < 0 || s_found[i].rssi > s_found[best].rssi) best = i;
            }
            if (best < 0 || count >= max) break;
            out[count++] = s_found[best];
            s_found[best].rssi = 127;
        }
    }
    return count;
}

/* ---------------- remembered devices (NVS "bt"/"saved") ---------------- */
static int load_saved(knob_ble_dev_t *list)
{
    nvs_handle_t h;
    size_t len = sizeof(knob_ble_dev_t) * KNOB_BLE_MAX_SAVED;
    if (nvs_open("bt", NVS_READONLY, &h) != ESP_OK) return 0;
    esp_err_t err = nvs_get_blob(h, "saved", list, &len);
    nvs_close(h);
    return err == ESP_OK ? (int)(len / sizeof(knob_ble_dev_t)) : 0;
}

static esp_err_t store_saved(const knob_ble_dev_t *list, int n)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open("bt", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = n ? nvs_set_blob(h, "saved", list, sizeof(knob_ble_dev_t) * n) : nvs_erase_key(h, "saved");
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    nvs_commit(h);
    nvs_close(h);
    return err;
}

int knob_ble_saved(knob_ble_dev_t *out, int max)
{
    knob_ble_dev_t list[KNOB_BLE_MAX_SAVED];
    int n = load_saved(list);
    if (n > max) n = max;
    memcpy(out, list, sizeof(knob_ble_dev_t) * n);
    return n;
}

esp_err_t knob_ble_remember(const knob_ble_dev_t *dev)
{
    knob_ble_dev_t list[KNOB_BLE_MAX_SAVED];
    int n = load_saved(list);
    for (int i = 0; i < n; i++) {
        if (!memcmp(list[i].addr, dev->addr, 6)) {
            list[i] = *dev;
            return store_saved(list, n);
        }
    }
    if (n == KNOB_BLE_MAX_SAVED) {   /* full: drop the oldest */
        memmove(list, list + 1, sizeof(knob_ble_dev_t) * (n - 1));
        n--;
    }
    list[n++] = *dev;
    return store_saved(list, n);
}

esp_err_t knob_ble_forget(const uint8_t addr[6])
{
    knob_ble_dev_t list[KNOB_BLE_MAX_SAVED];
    int n = load_saved(list), m = 0;
    for (int i = 0; i < n; i++) {
        if (memcmp(list[i].addr, addr, 6)) list[m++] = list[i];
    }
    return store_saved(list, m);
}
