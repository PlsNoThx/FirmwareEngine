// Sonos state machine. One task talks SOAP, one task fetches album art.
#include "sonos_core.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sonos_art.h"
#include "sonos_net.h"
#include "sonos_xml.h"

static const char *TAG = "sonos";

#define AVT_PATH "/MediaRenderer/AVTransport/Control"
#define RC_PATH  "/MediaRenderer/RenderingControl/Control"
#define GRC_PATH "/MediaRenderer/GroupRenderingControl/Control"
#define ZGT_PATH "/ZoneGroupTopology/Control"
#define INST0    "<InstanceID>0</InstanceID>"

#define POLL_MS            1000
#define TOPOLOGY_MS        30000
#define VOL_QUIET_MS       1500   // ignore speaker volume this long after a knob turn
#define REDISCOVER_MS      10000
#define RESP_LEN           (64 * 1024)
#define ART_MAX_BYTES      (2 * 1024 * 1024)

typedef enum {
    CMD_WAKE, CMD_PLAY_PAUSE, CMD_NEXT, CMD_PREV, CMD_VOLUME, CMD_MUTE, CMD_SELECT, CMD_REDISCOVER,
} cmd_kind_t;

typedef struct {
    cmd_kind_t kind;
} cmd_t;

static struct {
    SemaphoreHandle_t mu;
    QueueHandle_t q;
    TaskHandle_t task, art_task;
    sonos_cb_t cb;
    bool (*net_wait)(uint32_t);
    void *ctx;
    atomic_bool active;
    atomic_int pending_volume;

    // everything below is guarded by mu
    sx_group_t *groups;       // PSRAM: SX_MAX_GROUPS of them, too big for internal RAM
    sx_group_t *parsed;       // PSRAM: the task's scratch copy
    int ngroups;
    int sel;                  // index into groups, or -1
    char room_uuid[40];       // the room the user picked; we follow its group
    char select_req[40];      // pending selection from the UI
    sonos_now_t now;
    char art_uri[600];        // absolute URL of the art we want
    uint16_t *art_ready;      // decoded, waiting for the UI
    bool art_changed;
    char art_note[96];        // why there is no art, or ""
    char track_uri[192];
    char station[96];

    // task-only
    char *resp;
    uint32_t last_topology_ms, last_local_vol_ms, last_discover_ms;
    int fails;
    int poll_count;
} S;

static uint32_t now_ms(void) { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

static void emit(uint32_t mask)
{
    if (S.cb && mask) S.cb(mask, S.ctx);
}

static void send_cmd(cmd_kind_t k)
{
    if (!S.q) return;
    cmd_t c = {.kind = k};
    xQueueSend(S.q, &c, 0);
}

// ---- helpers that run on the Sonos task ---------------------------------

static bool sel_info(char ip[16], int *members)
{
    bool ok = false;
    xSemaphoreTake(S.mu, portMAX_DELAY);
    if (S.sel >= 0 && S.sel < S.ngroups) {
        sx_group_t *g = &S.groups[S.sel];
        strcpy(ip, g->members[g->coordinator_index].ip);
        if (members) *members = g->member_count;
        ok = true;
    }
    xSemaphoreGive(S.mu);
    return ok;
}

static void save_room(const char *uuid, const char *ip)
{
    nvs_handle_t h;
    if (nvs_open("sonos", NVS_READWRITE, &h) != ESP_OK) return;
    if (uuid) nvs_set_str(h, "room", uuid);
    if (ip) nvs_set_str(h, "ip", ip);
    nvs_commit(h);
    nvs_close(h);
}

static void load_saved(char *uuid, size_t ulen, char *ip, size_t iplen)
{
    uuid[0] = ip[0] = '\0';
    nvs_handle_t h;
    if (nvs_open("sonos", NVS_READONLY, &h) != ESP_OK) return;
    nvs_get_str(h, "room", uuid, &ulen);
    nvs_get_str(h, "ip", ip, &iplen);
    nvs_close(h);
}

// Choose S.sel: the group containing room_uuid, else the first group.
// Caller holds mu.
static void pick_group_locked(void)
{
    S.sel = S.ngroups > 0 ? 0 : -1;
    if (!S.room_uuid[0]) return;
    for (int i = 0; i < S.ngroups; i++)
        for (int m = 0; m < S.groups[i].member_count; m++)
            if (!strcmp(S.groups[i].members[m].uuid, S.room_uuid)) { S.sel = i; return; }
}

static bool read_topology(const char *ip)
{
    if (sonos_soap(ip, ZGT_PATH, "ZoneGroupTopology", "GetZoneGroupState", "", S.resp, RESP_LEN) != 200)
        return false;
    // The state is an escaped XML document inside <ZoneGroupState>; unescape
    // it in place where it sits.
    char *start = strstr(S.resp, "<ZoneGroupState>");
    if (!start) return false;
    start += strlen("<ZoneGroupState>");
    char *end = strstr(start, "</ZoneGroupState>");
    if (!end) return false;
    *end = '\0';
    sx_unescape(start);

    sx_group_t *tmp = S.parsed;
    int n = sx_parse_zone_groups(start, tmp, SX_MAX_GROUPS);
    if (n <= 0) return false;

    xSemaphoreTake(S.mu, portMAX_DELAY);
    char old_coord[40] = "";
    if (S.sel >= 0) strcpy(old_coord, S.groups[S.sel].coordinator_uuid);
    bool changed = n != S.ngroups || memcmp(tmp, S.groups, sizeof(sx_group_t) * n) != 0;
    memcpy(S.groups, tmp, sizeof(sx_group_t) * n);
    S.ngroups = n;
    pick_group_locked();
    bool sel_changed = S.sel < 0 || strcmp(old_coord, S.groups[S.sel].coordinator_uuid) != 0;
    if (S.sel >= 0) {
        sx_group_display_name(&S.groups[S.sel], S.now.group_name, sizeof(S.now.group_name));
        if (!S.room_uuid[0]) strcpy(S.room_uuid, S.groups[S.sel].coordinator_uuid);
    }
    bool link_changed = S.now.link != SONOS_LINK_OK;
    S.now.link = SONOS_LINK_OK;
    xSemaphoreGive(S.mu);

    S.last_topology_ms = now_ms();
    if (changed || sel_changed || link_changed) {
        ESP_LOGI(TAG, "%d group(s); selected %s", n, S.now.group_name);
        save_room(NULL, ip);
        emit(SONOS_EVT_LINK);
    }
    return true;
}

static void set_link(sonos_link_t l)
{
    xSemaphoreTake(S.mu, portMAX_DELAY);
    bool changed = S.now.link != l;
    S.now.link = l;
    xSemaphoreGive(S.mu);
    if (changed) emit(SONOS_EVT_LINK);
}

static void discover(void)
{
    S.last_discover_ms = now_ms();
    set_link(SONOS_LINK_SEARCHING);
    if (S.net_wait && !S.net_wait(10000)) {
        set_link(SONOS_LINK_NO_WIFI);
        return;
    }

    // Fast path: the player we talked to last time.
    char saved_uuid[40], saved_ip[16];
    load_saved(saved_uuid, sizeof(saved_uuid), saved_ip, sizeof(saved_ip));
    if (!S.room_uuid[0] && saved_uuid[0]) strcpy(S.room_uuid, saved_uuid);
    if (saved_ip[0] && read_topology(saved_ip)) return;

    char ips[4][16];
    int n = sonos_ssdp_find(ips, 4, 3000);
    for (int i = 0; i < n; i++)
        if (read_topology(ips[i])) return;
    ESP_LOGW(TAG, "no Sonos players found");
    set_link(SONOS_LINK_NONE_FOUND);
}

static int read_int_tag(const char *xml, const char *tag, int dflt)
{
    char v[16];
    return sx_tag_text(xml, NULL, tag, v, sizeof(v)) && v[0] ? atoi(v) : dflt;
}

static void poll_volume(const char *ip, int members)
{
    if (now_ms() - S.last_local_vol_ms < VOL_QUIET_MS) return;
    int vol = -1, mute = -1;
    if (members > 1) {
        if (sonos_soap(ip, GRC_PATH, "GroupRenderingControl", "GetGroupVolume", INST0, S.resp, RESP_LEN) == 200)
            vol = read_int_tag(S.resp, "CurrentVolume", -1);
        if (sonos_soap(ip, GRC_PATH, "GroupRenderingControl", "GetGroupMute", INST0, S.resp, RESP_LEN) == 200)
            mute = read_int_tag(S.resp, "CurrentMute", -1);
    } else {
        if (sonos_soap(ip, RC_PATH, "RenderingControl", "GetVolume", INST0 "<Channel>Master</Channel>", S.resp, RESP_LEN) == 200)
            vol = read_int_tag(S.resp, "CurrentVolume", -1);
        if (sonos_soap(ip, RC_PATH, "RenderingControl", "GetMute", INST0 "<Channel>Master</Channel>", S.resp, RESP_LEN) == 200)
            mute = read_int_tag(S.resp, "CurrentMute", -1);
    }
    if (now_ms() - S.last_local_vol_ms < VOL_QUIET_MS) return;  // a turn raced us
    xSemaphoreTake(S.mu, portMAX_DELAY);
    bool changed = false;
    if (vol >= 0 && vol != S.now.volume) { S.now.volume = vol; changed = true; }
    if (mute >= 0 && (mute == 1) != S.now.muted) { S.now.muted = mute == 1; changed = true; }
    xSemaphoreGive(S.mu);
    if (changed) emit(SONOS_EVT_VOLUME);
}

static void request_art(const char *ip, const char *uri)
{
    char url[600];
    if (!uri[0]) url[0] = '\0';
    else if (uri[0] == '/') snprintf(url, sizeof(url), "http://%s:1400%s", ip, uri);
    else snprintf(url, sizeof(url), "%s", uri);

    xSemaphoreTake(S.mu, portMAX_DELAY);
    bool changed = strcmp(url, S.art_uri) != 0;
    if (changed) strcpy(S.art_uri, url);
    xSemaphoreGive(S.mu);
    if (changed && S.art_task) xTaskNotifyGive(S.art_task);
}

static void poll_now(void)
{
    char ip[16];
    int members = 1;
    if (!sel_info(ip, &members)) return;

    if (sonos_soap(ip, AVT_PATH, "AVTransport", "GetTransportInfo", INST0, S.resp, RESP_LEN) != 200) {
        if (++S.fails >= 3) {
            ESP_LOGW(TAG, "lost %s, looking again", ip);
            set_link(SONOS_LINK_LOST);
            S.fails = 0;
            discover();
        }
        return;
    }
    S.fails = 0;
    char st[32];
    sx_tag_text(S.resp, NULL, "CurrentTransportState", st, sizeof(st));
    sonos_play_state_t ps = !strcmp(st, "PLAYING")           ? SONOS_STATE_PLAYING
                            : !strcmp(st, "PAUSED_PLAYBACK") ? SONOS_STATE_PAUSED
                            : !strcmp(st, "STOPPED")         ? SONOS_STATE_STOPPED
                            : !strcmp(st, "TRANSITIONING")   ? SONOS_STATE_TRANSITIONING
                                                             : SONOS_STATE_UNKNOWN;

    if (sonos_soap(ip, AVT_PATH, "AVTransport", "GetPositionInfo", INST0, S.resp, RESP_LEN) != 200) return;
    static sx_track_t t;
    sx_parse_position_info(S.resp, &t);

    if (t.source == SX_SOURCE_GROUPED) {
        // Our coordinator joined someone else's group: re-read topology.
        read_topology(ip);
        return;
    }

    // Radio: the station name lives in GetMediaInfo; fetch it when the stream changes.
    bool is_radio = t.source == SX_SOURCE_RADIO;
    if (strcmp(t.track_uri, S.track_uri) != 0) {
        strcpy(S.track_uri, t.track_uri);
        S.station[0] = '\0';
        if (is_radio && sonos_soap(ip, AVT_PATH, "AVTransport", "GetMediaInfo", INST0, S.resp, RESP_LEN) == 200)
            sx_didl_title(S.resp, "CurrentURIMetaData", S.station, sizeof(S.station));
    }
    if (is_radio) {
        if (!t.album[0]) snprintf(t.album, sizeof(t.album), "%s", S.station);
        if (!t.title[0]) snprintf(t.title, sizeof(t.title), "%s", S.station);
    }

    xSemaphoreTake(S.mu, portMAX_DELAY);
    sonos_now_t *n = &S.now;
    uint32_t mask = 0;
    if (n->state != ps || strcmp(n->title, t.title) || strcmp(n->artist, t.artist) ||
        strcmp(n->album, t.album) || n->is_radio != is_radio || n->duration_s != t.duration_s)
        mask |= SONOS_EVT_TRACK;
    n->state = ps;
    n->is_radio = is_radio;
    strcpy(n->title, t.title);
    strcpy(n->artist, t.artist);
    strcpy(n->album, t.album);
    n->duration_s = t.duration_s;
    n->position_s = t.position_s;
    n->polled_at_ms = now_ms();
    mask |= SONOS_EVT_POS;
    xSemaphoreGive(S.mu);
    emit(mask);

    request_art(ip, t.art_uri);
    if ((S.poll_count++ % 2) == 0) poll_volume(ip, members);
}

static void do_volume(void)
{
    int delta = atomic_exchange(&S.pending_volume, 0);
    if (!delta) return;
    char ip[16];
    int members = 1;
    if (!sel_info(ip, &members)) return;
    S.last_local_vol_ms = now_ms();
    char args[96];
    int nv = -1;
    if (members > 1) {
        // Snapshot keeps the speakers' relative levels when changing group volume.
        sonos_soap(ip, GRC_PATH, "GroupRenderingControl", "SnapshotGroupVolume", INST0, NULL, 0);
        snprintf(args, sizeof(args), INST0 "<Adjustment>%d</Adjustment>", delta);
        if (sonos_soap(ip, GRC_PATH, "GroupRenderingControl", "SetRelativeGroupVolume", args, S.resp, RESP_LEN) == 200)
            nv = read_int_tag(S.resp, "NewVolume", -1);
    } else {
        snprintf(args, sizeof(args), INST0 "<Channel>Master</Channel><Adjustment>%d</Adjustment>", delta);
        if (sonos_soap(ip, RC_PATH, "RenderingControl", "SetRelativeVolume", args, S.resp, RESP_LEN) == 200)
            nv = read_int_tag(S.resp, "NewVolume", -1);
    }
    S.last_local_vol_ms = now_ms();
    if (nv >= 0) {
        xSemaphoreTake(S.mu, portMAX_DELAY);
        S.now.volume = nv;
        xSemaphoreGive(S.mu);
        emit(SONOS_EVT_VOLUME);
    }
}

static void do_mute(void)
{
    char ip[16];
    int members = 1;
    if (!sel_info(ip, &members)) return;
    xSemaphoreTake(S.mu, portMAX_DELAY);
    bool want = !S.now.muted;
    S.now.muted = want;
    xSemaphoreGive(S.mu);
    S.last_local_vol_ms = now_ms();
    char args[96];
    if (members > 1) {
        snprintf(args, sizeof(args), INST0 "<DesiredMute>%d</DesiredMute>", want);
        sonos_soap(ip, GRC_PATH, "GroupRenderingControl", "SetGroupMute", args, NULL, 0);
    } else {
        snprintf(args, sizeof(args), INST0 "<Channel>Master</Channel><DesiredMute>%d</DesiredMute>", want);
        sonos_soap(ip, RC_PATH, "RenderingControl", "SetMute", args, NULL, 0);
    }
    emit(SONOS_EVT_VOLUME);
}

static void do_play_pause(void)
{
    char ip[16];
    if (!sel_info(ip, NULL)) return;
    xSemaphoreTake(S.mu, portMAX_DELAY);
    bool playing = S.now.state == SONOS_STATE_PLAYING || S.now.state == SONOS_STATE_TRANSITIONING;
    // optimistic, so the icon flips at once
    S.now.state = playing ? SONOS_STATE_PAUSED : SONOS_STATE_PLAYING;
    bool radio = S.now.is_radio;
    xSemaphoreGive(S.mu);
    emit(SONOS_EVT_TRACK);
    if (playing) {
        // Radio streams can't pause on some services; stop instead.
        if (sonos_soap(ip, AVT_PATH, "AVTransport", "Pause", INST0, NULL, 0) != 200 && radio)
            sonos_soap(ip, AVT_PATH, "AVTransport", "Stop", INST0, NULL, 0);
    } else {
        sonos_soap(ip, AVT_PATH, "AVTransport", "Play", INST0 "<Speed>1</Speed>", NULL, 0);
    }
}

static void do_select(void)
{
    xSemaphoreTake(S.mu, portMAX_DELAY);
    if (S.select_req[0]) {
        strcpy(S.room_uuid, S.select_req);
        S.select_req[0] = '\0';
        pick_group_locked();
        if (S.sel >= 0) sx_group_display_name(&S.groups[S.sel], S.now.group_name, sizeof(S.now.group_name));
        // clear what we showed for the old group
        S.now.title[0] = S.now.artist[0] = S.now.album[0] = '\0';
        S.now.state = SONOS_STATE_UNKNOWN;
        S.track_uri[0] = '\0';
    }
    char uuid[40];
    strcpy(uuid, S.room_uuid);
    xSemaphoreGive(S.mu);
    save_room(uuid, NULL);
    S.last_local_vol_ms = 0;
    emit(SONOS_EVT_LINK | SONOS_EVT_TRACK);
}

static void handle(cmd_kind_t k)
{
    switch (k) {
    case CMD_PLAY_PAUSE: do_play_pause(); break;
    case CMD_NEXT:
    case CMD_PREV: {
        char ip[16];
        if (sel_info(ip, NULL))
            sonos_soap(ip, AVT_PATH, "AVTransport", k == CMD_NEXT ? "Next" : "Previous", INST0, NULL, 0);
        break;
    }
    case CMD_VOLUME: do_volume(); break;
    case CMD_MUTE: do_mute(); break;
    case CMD_SELECT: do_select(); break;
    case CMD_REDISCOVER: discover(); break;
    case CMD_WAKE: break;
    }
}

static void sonos_task(void *arg)
{
    uint32_t last_poll = 0;
    for (;;) {
        TickType_t wait = portMAX_DELAY;
        if (atomic_load(&S.active)) {
            uint32_t since = now_ms() - last_poll;
            wait = since >= POLL_MS ? 0 : pdMS_TO_TICKS(POLL_MS - since);
        }
        cmd_t c;
        bool acted = false;
        while (xQueueReceive(S.q, &c, acted ? 0 : wait) == pdTRUE) {
            handle(c.kind);
            if (c.kind != CMD_WAKE && c.kind != CMD_VOLUME) last_poll = now_ms() - POLL_MS + 250;  // refresh soon after a command
            acted = true;
        }
        if (atomic_load(&S.pending_volume)) do_volume();
        if (!atomic_load(&S.active)) continue;

        int ngroups;
        sonos_link_t link;
        xSemaphoreTake(S.mu, portMAX_DELAY);
        ngroups = S.ngroups;
        link = S.now.link;
        xSemaphoreGive(S.mu);

        if (ngroups == 0) {
            bool gave_up = link == SONOS_LINK_NONE_FOUND || link == SONOS_LINK_NO_WIFI;
            if (!gave_up || now_ms() - S.last_discover_ms > REDISCOVER_MS) discover();
            last_poll = now_ms();
            if (S.ngroups == 0) vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (now_ms() - last_poll < POLL_MS) continue;
        last_poll = now_ms();
        if (now_ms() - S.last_topology_ms > TOPOLOGY_MS) {
            char ip[16];
            if (sel_info(ip, NULL) && !read_topology(ip)) discover();
        }
        poll_now();
    }
}

static void art_task(void *arg)
{
    char url[600];
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        xSemaphoreTake(S.mu, portMAX_DELAY);
        strcpy(url, S.art_uri);
        xSemaphoreGive(S.mu);

        uint16_t *px = NULL;
        char note[96] = "";
        if (url[0]) {
            uint8_t *jpg;
            size_t len;
            int status = sonos_http_get(url, &jpg, &len, ART_MAX_BYTES);
            if (status == 200) {
                const char *why = "";
                px = sonos_art_decode(jpg, len, SONOS_ART_SIZE, &why);
                if (!px) snprintf(note, sizeof(note), "album art (%u bytes): %s", (unsigned)len, why);
                heap_caps_free(jpg);
            } else {
                snprintf(note, sizeof(note), "album art download failed (%d)", status);
            }
        }
        xSemaphoreTake(S.mu, portMAX_DELAY);
        bool still_wanted = !strcmp(url, S.art_uri);
        if (still_wanted) {
            heap_caps_free(S.art_ready);
            S.art_ready = px;
            S.art_changed = true;
            strcpy(S.art_note, note);
            px = NULL;
        }
        xSemaphoreGive(S.mu);
        heap_caps_free(px);
        if (still_wanted) emit(SONOS_EVT_ART);
    }
}

// ---- public API ---------------------------------------------------------

void sonos_core_start(sonos_cb_t cb, void *ctx)
{
    if (S.task) return;
    S.cb = cb;
    S.ctx = ctx;
    S.sel = -1;
    S.mu = xSemaphoreCreateMutex();
    S.q = xQueueCreate(16, sizeof(cmd_t));
    S.groups = heap_caps_calloc(SX_MAX_GROUPS, sizeof(sx_group_t), MALLOC_CAP_SPIRAM);
    S.parsed = heap_caps_calloc(SX_MAX_GROUPS, sizeof(sx_group_t), MALLOC_CAP_SPIRAM);
    if (!S.groups || !S.parsed) {
        ESP_LOGE(TAG, "out of memory");
        return;
    }
    S.resp = heap_caps_malloc(RESP_LEN, MALLOC_CAP_SPIRAM);
    if (!S.resp) S.resp = malloc(RESP_LEN);
    // Generous stacks: esp_http_client, logging and (for https art) the TLS
    // handshake all run on these.
    xTaskCreate(sonos_task, "sonos", 12288, NULL, 4, &S.task);
    // The art task never writes flash, so its stack can live in PSRAM.
    xTaskCreateWithCaps(art_task, "sonos_art", 16384, NULL, 2, &S.art_task, MALLOC_CAP_SPIRAM);
}

void sonos_core_set_active(bool active)
{
    bool was = atomic_exchange(&S.active, active);
    if (active && !was) send_cmd(CMD_WAKE);
}

void sonos_core_set_network_wait(bool (*wait)(uint32_t timeout_ms)) { S.net_wait = wait; }

void sonos_core_rediscover(void) { send_cmd(CMD_REDISCOVER); }

int sonos_core_get_groups(sonos_group_t *out, int max, int *selected)
{
    if (!S.mu) { if (selected) *selected = -1; return 0; }
    xSemaphoreTake(S.mu, portMAX_DELAY);
    int n = S.ngroups < max ? S.ngroups : max;
    for (int i = 0; i < n; i++) {
        sx_group_t *g = &S.groups[i];
        snprintf(out[i].uuid, sizeof(out[i].uuid), "%s", g->coordinator_uuid);
        sx_group_display_name(g, out[i].name, sizeof(out[i].name));
        out[i].members = g->member_count;
    }
    if (selected) *selected = S.sel < n ? S.sel : -1;
    xSemaphoreGive(S.mu);
    return n;
}

void sonos_core_select_group(const char *uuid)
{
    if (!S.mu) return;
    xSemaphoreTake(S.mu, portMAX_DELAY);
    snprintf(S.select_req, sizeof(S.select_req), "%s", uuid);
    xSemaphoreGive(S.mu);
    send_cmd(CMD_SELECT);
}

void sonos_core_get_now(sonos_now_t *out)
{
    if (!S.mu) { memset(out, 0, sizeof(*out)); return; }
    xSemaphoreTake(S.mu, portMAX_DELAY);
    *out = S.now;
    xSemaphoreGive(S.mu);
}

void sonos_core_play_pause(void) { send_cmd(CMD_PLAY_PAUSE); }
void sonos_core_next(void) { send_cmd(CMD_NEXT); }
void sonos_core_previous(void) { send_cmd(CMD_PREV); }
void sonos_core_toggle_mute(void) { send_cmd(CMD_MUTE); }

void sonos_core_volume_step(int delta)
{
    atomic_fetch_add(&S.pending_volume, delta);
    send_cmd(CMD_VOLUME);  // if the queue is full the task still sees pending_volume
}

void sonos_core_art_note(char *out, size_t len)
{
    out[0] = '\0';
    if (!S.mu) return;
    xSemaphoreTake(S.mu, portMAX_DELAY);
    snprintf(out, len, "%s", S.art_note);
    xSemaphoreGive(S.mu);
}

bool sonos_core_take_art(uint16_t **px)
{
    *px = NULL;
    if (!S.mu) return false;
    xSemaphoreTake(S.mu, portMAX_DELAY);
    bool changed = S.art_changed;
    if (changed) {
        *px = S.art_ready;
        S.art_ready = NULL;
        S.art_changed = false;
    }
    xSemaphoreGive(S.mu);
    return changed;
}
