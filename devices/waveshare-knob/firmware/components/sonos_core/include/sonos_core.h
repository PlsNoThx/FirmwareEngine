// Sonos control over the local network (UPnP/SOAP on port 1400). No UI here.
//
// One background task does all the network work. Calls from the UI only
// queue commands or copy out state, so they never block, and are safe from
// the LVGL task. State changes are reported through a callback that runs on
// the Sonos task: keep it tiny (set a flag), don't touch LVGL from it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SONOS_MAX_GROUPS 16

typedef struct {
    char uuid[40];   // coordinator UUID, stable id for the group
    char name[64];   // "Kitchen" or "Kitchen + 2"
    int members;
} sonos_group_t;

#define SONOS_MAX_SPEAKERS 32

// One speaker (a stereo pair or home theatre counts as one).
typedef struct {
    char uuid[40];
    char name[48];
    bool in_group;   // part of the group being controlled
    bool line_in;    // has a line-in socket
    bool tv;         // a soundbar (TV input)
    int volume;      // its own level, 0..100; -1 until read
} sonos_speaker_t;

// What the group is playing from.
typedef enum {
    SONOS_INPUT_MUSIC = 0,  // queue, radio, AirPlay, Spotify Connect...
    SONOS_INPUT_LINE_IN,
    SONOS_INPUT_TV,
} sonos_input_t;

typedef enum {
    SONOS_STATE_UNKNOWN = 0,
    SONOS_STATE_STOPPED,
    SONOS_STATE_PLAYING,
    SONOS_STATE_PAUSED,
    SONOS_STATE_TRANSITIONING,
} sonos_play_state_t;

typedef enum {
    SONOS_LINK_IDLE = 0,     // not started / not active yet
    SONOS_LINK_SEARCHING,    // SSDP discovery running
    SONOS_LINK_NONE_FOUND,   // discovery finished, no players answered
    SONOS_LINK_OK,           // talking to the selected group
    SONOS_LINK_LOST,         // selected group stopped answering
    SONOS_LINK_NO_WIFI,      // the network hook said Wi-Fi isn't up
} sonos_link_t;

typedef struct {
    sonos_link_t link;
    sonos_play_state_t state;
    int volume;              // 0..100, group volume for groups
    bool muted;
    bool is_radio;
    char group_name[64];
    char title[128];
    char artist[96];
    char album[96];          // station name for radio
    uint32_t position_s;     // at the time of the last poll
    uint32_t duration_s;     // 0 for streams
    uint32_t polled_at_ms;   // esp_log_timestamp() of that poll
    sonos_input_t input;
    char input_uuid[40];     // whose line-in or TV, else ""
    uint32_t failures;       // counts grouping / input commands a speaker refused
    uint32_t regroups;       // counts grouping / input commands finished
} sonos_now_t;

typedef enum {
    SONOS_EVT_LINK    = 1 << 0,  // link state or group list changed
    SONOS_EVT_TRACK   = 1 << 1,  // title / artist / play state changed
    SONOS_EVT_VOLUME  = 1 << 2,  // volume or mute changed on the speaker
    SONOS_EVT_ART     = 1 << 3,  // new album art ready (sonos_core_take_art)
    SONOS_EVT_POS     = 1 << 4,  // position update
    SONOS_EVT_SPEAKERS = 1 << 5, // speaker list, membership or inputs changed
} sonos_evt_t;

typedef void (*sonos_cb_t)(uint32_t evt_mask, void *ctx);

// Start the task. Safe to call more than once. Does nothing on the network
// until sonos_core_set_active(true).
void sonos_core_start(sonos_cb_t cb, void *ctx);

// Poll only while the app is on screen. Going active triggers discovery if
// we don't know any players yet, and an immediate refresh.
void sonos_core_set_active(bool active);

// Optional: called on the Sonos task before discovery to wait for the
// network (e.g. knob_wifi_wait_connected). Returns false if still offline.
void sonos_core_set_network_wait(bool (*wait)(uint32_t timeout_ms));

void sonos_core_rediscover(void);

// Copy the current group list; returns count, *selected = index or -1.
int sonos_core_get_groups(sonos_group_t *out, int max, int *selected);
void sonos_core_select_group(const char *uuid);  // also saved to NVS

void sonos_core_get_now(sonos_now_t *out);

// Every speaker in the house, sorted by name; returns count.
int sonos_core_get_speakers(sonos_speaker_t *out, int max);

// Find out which speakers have line-in or a TV input (asks each one once).
// SONOS_EVT_SPEAKERS follows as the answers arrive.
void sonos_core_probe_inputs(void);

// Grouping, all relative to the selected group. Each ends with
// SONOS_EVT_SPEAKERS, with sonos_now_t.regroups counted up.
void sonos_core_toggle_speaker(const char *uuid);  // add to / take out of the group
void sonos_core_group_all(void);
void sonos_core_group_only(const char *uuid);      // just this speaker

// Each speaker's own volume, inside a group too. While watching, the levels of
// the group's speakers are read about every two seconds (SONOS_EVT_SPEAKERS).
void sonos_core_watch_volumes(bool watch);
void sonos_core_speaker_volume_step(const char *uuid, int delta);  // coalesced

// uuid: the speaker whose line-in to play, or the soundbar for TV.
void sonos_core_set_input(sonos_input_t input, const char *uuid);

// Commands go to the selected group's coordinator.
void sonos_core_play_pause(void);
void sonos_core_next(void);
void sonos_core_previous(void);
void sonos_core_volume_step(int delta);   // coalesced, rate-limited
void sonos_core_toggle_mute(void);

// Album art, decoded to SONOS_ART_SIZE square RGB565 (native byte order) in PSRAM.
// Ownership moves to the caller, who frees it with heap_caps_free(). Returns
// false if there's nothing new. *px may be NULL with true: "no art for this
// track", clear what you show.
#define SONOS_ART_SIZE 160
bool sonos_core_take_art(uint16_t **px);
// Why the last cover couldn't be shown, or "".
void sonos_core_art_note(char *out, size_t len);

#ifdef __cplusplus
}
#endif
