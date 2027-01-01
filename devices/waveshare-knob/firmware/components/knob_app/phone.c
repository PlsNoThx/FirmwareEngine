/*
 * phone.c - the link to an iPhone or iPad. The knob advertises as "Knob", asking
 * for Apple's Notification Center Service (ANCS); once paired it reads each
 * notification's text. No app is needed on the phone.
 *
 * Everything here except the public functions runs in the NimBLE host task.
 * Only navigation notifications are kept; of others, just the app id.
 */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "nimble/nimble_port.h"
#include "os/os_mbuf.h"
#include "ancs_parse.h"
#include "knob_internal.h"

static const char *TAG = "knob_phone";

#define RETRY_MS   3000    /* pairing or "Share System Notifications" not granted yet */
#define REPLY_MS   3000    /* give up on one notification's text */
#define PENDING    8

/* ANCS UUIDs, little-endian. Service 7905F431-B5CE-4E99-A40F-4B1E122D00D0. */
#define ANCS_SVC_BYTES 0xd0, 0x00, 0x2d, 0x12, 0x1e, 0x4b, 0x0f, 0xa4, \
                       0x99, 0x4e, 0xce, 0xb5, 0x31, 0xf4, 0x05, 0x79
static const ble_uuid128_t UUID_SVC = BLE_UUID128_INIT(ANCS_SVC_BYTES);
static const ble_uuid128_t UUID_NS = BLE_UUID128_INIT(    /* 9FBF120D-6301-42D9-8C58-25E699A21DBD */
    0xbd, 0x1d, 0xa2, 0x99, 0xe6, 0x25, 0x58, 0x8c, 0xd9, 0x42, 0x01, 0x63, 0x0d, 0x12, 0xbf, 0x9f);
static const ble_uuid128_t UUID_CP = BLE_UUID128_INIT(    /* 69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9 */
    0xd9, 0xd9, 0xaa, 0xfd, 0xbd, 0x9b, 0x21, 0x98, 0xa8, 0x49, 0xe1, 0x45, 0xf3, 0xd8, 0xd1, 0x69);
static const ble_uuid128_t UUID_DS = BLE_UUID128_INIT(    /* 22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB */
    0xfb, 0x7b, 0x7c, 0xce, 0x6a, 0xb3, 0x44, 0xbe, 0xb5, 0x4b, 0xd6, 0x24, 0xe9, 0xc6, 0xea, 0x22);

static SemaphoreHandle_t s_lock;            /* guards s_dir and s_last_app */
static knob_phone_directions_t s_dir;
static char s_last_app[ANCS_APP_MAX];

static volatile knob_phone_state_t s_state = KNOB_PHONE_OFF;
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_svc_start, s_svc_end;
static uint16_t s_ns, s_cp, s_ds;           /* value handles */
static uint16_t s_ns_end, s_ds_end;         /* last handle of each characteristic */
static uint16_t s_last_chr;                 /* which end the next characteristic closes */
static uint16_t s_cccd;

static uint32_t s_pending[PENDING];
static int s_npending;
static bool s_busy;                          /* a request is waiting for its reply */
static uint32_t s_uid;
static uint8_t s_reply[sizeof(ancs_attrs_t) + 32];
static size_t s_reply_len;

static struct ble_npl_callout s_retry, s_reply_timeout;

static void advertise(void);
static void discover(void);
static int gap_cb(struct ble_gap_event *ev, void *arg);

static void after(struct ble_npl_callout *c, uint32_t ms)
{
    ble_npl_callout_reset(c, ble_npl_time_ms_to_ticks32(ms));
}

static void try_again(const char *what, int status)
{
    if (s_conn == BLE_HS_CONN_HANDLE_NONE) return;
    ESP_LOGW(TAG, "%s failed (%d), retrying", what, status);
    after(&s_retry, RETRY_MS);
}

/* ---------------- notification text ---------------- */
static void request_next(void);

static int on_request_written(uint16_t conn, const struct ble_gatt_error *err,
                              struct ble_gatt_attr *attr, void *arg)
{
    if (err->status != 0 && s_busy) {   /* usually: the notification is already gone */
        s_busy = false;
        ble_npl_callout_stop(&s_reply_timeout);
        request_next();
    }
    return 0;
}

static void request_next(void)
{
    while (!s_busy && s_npending && s_conn != BLE_HS_CONN_HANDLE_NONE) {
        s_uid = s_pending[0];
        memmove(s_pending, s_pending + 1, --s_npending * sizeof s_pending[0]);
        uint8_t req[ANCS_REQUEST_LEN];
        ancs_build_request(s_uid, req);
        s_reply_len = 0;
        if (ble_gattc_write_flat(s_conn, s_cp, req, sizeof req, on_request_written, NULL) == 0) {
            s_busy = true;
            after(&s_reply_timeout, REPLY_MS);
        }
    }
}

static void on_event_packet(const uint8_t *p, size_t n)
{
    ancs_event_t e;
    if (!ancs_parse_event(p, n, &e) || e.event == ANCS_REMOVED) return;
    if (s_npending == PENDING) {        /* keep the newest */
        memmove(s_pending, s_pending + 1, --s_npending * sizeof s_pending[0]);
    }
    s_pending[s_npending++] = e.uid;
    request_next();
}

static void deliver(ancs_attrs_t *a)
{
    ancs_plain_text(a->title);
    ancs_plain_text(a->subtitle);
    ancs_plain_text(a->message);

    bool directions = ancs_is_directions_app(a->app);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_last_app, a->app, sizeof s_last_app);
    if (directions) {
        s_dir.seq++;
        s_dir.at_ms = esp_timer_get_time() / 1000;
        strlcpy(s_dir.title, a->title, sizeof s_dir.title);
        strlcpy(s_dir.subtitle, a->subtitle, sizeof s_dir.subtitle);
        strlcpy(s_dir.message, a->message, sizeof s_dir.message);
    }
    xSemaphoreGive(s_lock);

    if (directions) {   /* on the knob.local page, to see what each app really sends */
        static char note[sizeof(ancs_attrs_t) + 16];
        snprintf(note, sizeof note, "%s | %s | %s | %s", a->app, a->title, a->subtitle, a->message);
        knob_note_set(note);
    }
}

static void on_reply_piece(const uint8_t *p, size_t n)
{
    static ancs_attrs_t a;
    if (!s_busy) return;
    if (n > sizeof s_reply - s_reply_len) n = sizeof s_reply - s_reply_len;
    memcpy(s_reply + s_reply_len, p, n);
    s_reply_len += n;
    ancs_result_t r = ancs_parse_attrs(s_reply, s_reply_len, s_uid, &a);
    if (r == ANCS_MORE && s_reply_len < sizeof s_reply) return;
    if (r == ANCS_DONE) deliver(&a);
    s_busy = false;
    ble_npl_callout_stop(&s_reply_timeout);
    request_next();
}

static void on_reply_timeout(struct ble_npl_event *ev)
{
    s_busy = false;
    request_next();
}

/* ---------------- finding ANCS and subscribing ----------------
 * service -> characteristics -> Data Source CCCD -> Notification Source CCCD */
static void subscribe(uint16_t chr, uint16_t end);

static int on_subscribed(uint16_t conn, const struct ble_gatt_error *err,
                         struct ble_gatt_attr *attr, void *arg)
{
    if (err->status != 0) {
        try_again("subscribe", err->status);
    } else if ((uintptr_t)arg == s_ds) {
        subscribe(s_ns, s_ns_end);
    } else {
        s_state = KNOB_PHONE_READY;
        ESP_LOGI(TAG, "notifications on");
    }
    return 0;
}

static int on_descriptor(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr_handle,
                         const struct ble_gatt_dsc *dsc, void *arg)
{
    if (err->status == 0) {
        if (!s_cccd && ble_uuid_u16(&dsc->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) s_cccd = dsc->handle;
    } else if (err->status == BLE_HS_EDONE && s_cccd) {
        static const uint8_t notify[2] = { 1, 0 };
        int rc = ble_gattc_write_flat(conn, s_cccd, notify, sizeof notify, on_subscribed, arg);
        if (rc) try_again("subscribe", rc);
    } else {
        try_again("descriptor discovery", err->status);
    }
    return 0;
}

static void subscribe(uint16_t chr, uint16_t end)
{
    s_cccd = 0;
    int rc = ble_gattc_disc_all_dscs(s_conn, chr, end, on_descriptor, (void *)(uintptr_t)chr);
    if (rc) try_again("descriptor discovery", rc);
}

static int on_characteristic(uint16_t conn, const struct ble_gatt_error *err,
                             const struct ble_gatt_chr *chr, void *arg)
{
    if (err->status == 0) {
        if (s_last_chr && s_last_chr == s_ns) s_ns_end = chr->def_handle - 1;
        if (s_last_chr && s_last_chr == s_ds) s_ds_end = chr->def_handle - 1;
        if (!ble_uuid_cmp(&chr->uuid.u, &UUID_NS.u)) s_ns = chr->val_handle, s_ns_end = s_svc_end;
        if (!ble_uuid_cmp(&chr->uuid.u, &UUID_CP.u)) s_cp = chr->val_handle;
        if (!ble_uuid_cmp(&chr->uuid.u, &UUID_DS.u)) s_ds = chr->val_handle, s_ds_end = s_svc_end;
        s_last_chr = chr->val_handle;
    } else if (err->status == BLE_HS_EDONE && s_ns && s_cp && s_ds) {
        subscribe(s_ds, s_ds_end);
    } else {
        try_again("characteristic discovery", err->status);
    }
    return 0;
}

static int on_service(uint16_t conn, const struct ble_gatt_error *err,
                      const struct ble_gatt_svc *svc, void *arg)
{
    if (err->status == 0) {
        s_svc_start = svc->start_handle;
        s_svc_end = svc->end_handle;
    } else if (err->status == BLE_HS_EDONE && s_svc_start) {
        s_ns = s_cp = s_ds = s_last_chr = 0;
        int rc = ble_gattc_disc_all_chrs(conn, s_svc_start, s_svc_end, on_characteristic, NULL);
        if (rc) try_again("characteristic discovery", rc);
    } else {
        try_again("finding ANCS", err->status);
    }
    return 0;
}

static void discover(void)
{
    s_svc_start = 0;
    int rc = ble_gattc_disc_svc_by_uuid(s_conn, &UUID_SVC.u, on_service, NULL);
    if (rc) try_again("finding ANCS", rc);
}

static void on_retry(struct ble_npl_event *ev)
{
    if (s_conn == BLE_HS_CONN_HANDLE_NONE) {
        advertise();
        return;
    }
    struct ble_gap_conn_desc d;
    if (ble_gap_conn_find(s_conn, &d) != 0) return;
    if (d.sec_state.encrypted) {
        discover();
    } else {
        ble_gap_security_initiate(s_conn);
        after(&s_retry, RETRY_MS);
    }
}

/* ---------------- connection ---------------- */
static void advertise(void)
{
    if (s_state == KNOB_PHONE_OFF || s_conn != BLE_HS_CONN_HANDLE_NONE || ble_gap_adv_active()) return;

    /* flags, "I want ANCS", and a HID appearance so iOS lists us in Settings */
    static const uint8_t adv[] = {
        2, 0x01, 0x06,
        17, 0x15, ANCS_SVC_BYTES,
        3, 0x19, 0xC0, 0x03,
    };
    static const uint8_t rsp[] = { 5, 0x09, 'K', 'n', 'o', 'b' };
    struct ble_gap_adv_params p = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = BLE_GAP_ADV_ITVL_MS(150),
        .itvl_max = BLE_GAP_ADV_ITVL_MS(200),
    };
    int rc = ble_gap_adv_set_data(adv, sizeof adv);
    if (!rc) rc = ble_gap_adv_rsp_set_data(rsp, sizeof rsp);
    if (!rc) rc = ble_gap_adv_start(knob_ble_own_addr_type(), NULL, BLE_HS_FOREVER, &p, gap_cb, NULL);
    if (rc) {   /* e.g. Settings is scanning */
        ESP_LOGW(TAG, "advertising failed (%d)", rc);
        after(&s_retry, RETRY_MS);
    }
}

static void disconnected(void)
{
    s_conn = BLE_HS_CONN_HANDLE_NONE;
    s_state = KNOB_PHONE_WAITING;
    s_npending = 0;
    s_busy = false;
    ble_npl_callout_stop(&s_retry);
    ble_npl_callout_stop(&s_reply_timeout);
    advertise();
}

static int gap_cb(struct ble_gap_event *ev, void *arg)
{
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status != 0) {
            advertise();
            break;
        }
        s_conn = ev->connect.conn_handle;
        s_state = KNOB_PHONE_CONNECTING;
        ble_gap_security_initiate(s_conn);
        after(&s_retry, RETRY_MS * 3);   /* in case encryption never reports back */
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        disconnected();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (ev->enc_change.status == 0) {
            ble_npl_callout_stop(&s_retry);
            if (s_state != KNOB_PHONE_READY) discover();
        } else {
            try_again("pairing", ev->enc_change.status);
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        /* the phone forgot us and is pairing again: drop our old bond */
        struct ble_gap_conn_desc d;
        if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0) {
            ble_store_util_delete_peer(&d.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
        static uint8_t buf[517];
        uint16_t len = 0;
        if (ble_hs_mbuf_to_flat(ev->notify_rx.om, buf, sizeof buf, &len) != 0) break;
        if (ev->notify_rx.attr_handle == s_ns) on_event_packet(buf, len);
        else if (ev->notify_rx.attr_handle == s_ds) on_reply_piece(buf, len);
        break;
    }
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    default:
        break;
    }
    return 0;
}

/* ---------------- public ---------------- */
esp_err_t knob_phone_start(void)
{
    if (s_state != KNOB_PHONE_OFF) return ESP_OK;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_lock || !knob_ble_host_start()) return ESP_FAIL;
    ble_npl_callout_init(&s_retry, nimble_port_get_dflt_eventq(), on_retry, NULL);
    ble_npl_callout_init(&s_reply_timeout, nimble_port_get_dflt_eventq(), on_reply_timeout, NULL);
    s_state = KNOB_PHONE_WAITING;
    after(&s_retry, 10);    /* first advertisement, from the host task */
    return ESP_OK;
}

knob_phone_state_t knob_phone_state(void) { return s_state; }

bool knob_phone_directions(knob_phone_directions_t *out)
{
    if (!s_lock) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_dir;
    xSemaphoreGive(s_lock);
    return out->seq != 0;
}

void knob_phone_last_app(char *out, size_t n)
{
    out[0] = 0;
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(out, s_last_app, n);
    xSemaphoreGive(s_lock);
}

void knob_phone_forget(void)
{
    if (s_state == KNOB_PHONE_OFF) return;
    ble_store_clear();
    if (s_conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
}
