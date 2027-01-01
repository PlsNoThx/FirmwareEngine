/*
 * knob_services.h - shared services Knob OS gives every app.
 * Implementations live in components/knob_app/.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- LVGL lock (needed only from an app's own tasks) ---- */
bool knob_lvgl_lock(uint32_t timeout_ms);   /* 0 = wait forever */
void knob_lvgl_unlock(void);

/* ---- Wi-Fi (station) ---- */
/* Starts Wi-Fi if it isn't running and waits up to ms for an IP. 0 = don't wait. */
bool knob_wifi_wait_connected(uint32_t ms);
bool knob_wifi_is_connected(void);
/* Current IPv4 as text, or "" if not connected. */
const char *knob_wifi_ip(void);
/* Save new credentials to NVS and reconnect. */
esp_err_t knob_wifi_set_credentials(const char *ssid, const char *password);
/* The network the knob is set to join ("" if none). */
const char *knob_wifi_ssid(void);
/* Direct mode: the knob drops its network and becomes a hotspot called
 * KNOB_DIRECT_SSID at KNOB_DIRECT_IP, until stopped. Fills in the password. */
#define KNOB_DIRECT_SSID "Knob"
#define KNOB_DIRECT_IP   "192.168.4.1"
bool knob_wifi_direct_start(char *password, size_t len);
void knob_wifi_direct_stop(void);
/* Networks joined before are remembered, with their passwords. */
bool knob_wifi_is_known(const char *ssid);
void knob_wifi_join_known(const char *ssid);
/* Forget the current network; falls back to another remembered one. */
void knob_wifi_forget(void);

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool secure;
} knob_wifi_ap_t;
/* Scan for networks (blocking, ~2-3 s; call from your own task). Strongest
 * first, one entry per name. Returns the count, or -1 if the scan failed. */
int knob_wifi_scan(knob_wifi_ap_t *out, int max);

/* ---- Bluetooth LE devices (NimBLE central) ---- */
typedef struct {
    uint8_t addr[6];
    uint8_t addr_type;
    char name[32];
    char kind[16];      /* "Meshtastic", or "" if not recognised */
    int8_t rssi;        /* scan results only */
} knob_ble_dev_t;
/* Starts the BLE host if needed. Blocking scan for ms; call from your own task.
 * Named devices first, strongest first. Returns the count. */
int knob_ble_scan(knob_ble_dev_t *out, int max, uint32_t ms);
/* Devices the user chose to remember in Settings (apps pick theirs by kind). */
int knob_ble_saved(knob_ble_dev_t *out, int max);
esp_err_t knob_ble_remember(const knob_ble_dev_t *dev);
esp_err_t knob_ble_forget(const uint8_t addr[6]);
#define KNOB_BLE_MAX_SAVED 6

/* ---- iPhone / iPad link (BLE; Apple's notification service, ANCS) ---- */
typedef enum {
    KNOB_PHONE_OFF,          /* not started */
    KNOB_PHONE_WAITING,      /* advertising as "Knob"; pair it in iPhone Settings > Bluetooth */
    KNOB_PHONE_CONNECTING,   /* connected, waiting for pairing or "Share System Notifications" */
    KNOB_PHONE_READY,        /* notifications are arriving */
} knob_phone_state_t;

typedef struct {
    uint32_t seq;            /* changes with every new or updated directions notification */
    int64_t at_ms;           /* esp_timer time it arrived */
    char title[96];
    char subtitle[96];
    char message[160];
} knob_phone_directions_t;

/* Start advertising and stay connected from now on (safe to call again). */
esp_err_t knob_phone_start(void);
knob_phone_state_t knob_phone_state(void);
/* The latest notification from Google Maps, Apple Maps or Waze. False if none yet. */
bool knob_phone_directions(knob_phone_directions_t *out);
/* App id of the latest notification from any app, or "" (shows the link works). */
void knob_phone_last_app(char *out, size_t n);
/* Forget the paired phone and disconnect. */
void knob_phone_forget(void);

/* ---- Updates over Wi-Fi ---- */
typedef enum {
    KNOB_UPDATE_IDLE,         /* ready */
    KNOB_UPDATE_CHECKING,     /* asking GitHub */
    KNOB_UPDATE_INSTALLING,   /* writing; don't leave the screen */
    KNOB_UPDATE_CURRENT,      /* GitHub has the build that is already running */
    KNOB_UPDATE_DONE,         /* installed; restarting */
    KNOB_UPDATE_FAILED,       /* see knob_update_error() */
} knob_update_state_t;
/* Serve the update page at http://knob.local (and the knob's IP). It runs only
 * between start and stop, so nothing can push firmware unless someone at the
 * knob has opened the Update screen. Needs Wi-Fi connected. */
esp_err_t knob_update_server_start(void);
void knob_update_server_stop(void);
/* Download the newest build from GitHub and install it (returns at once). */
void knob_update_from_github(void);   /* restarts first if memory is short */
bool knob_update_boot_requested(void); /* true once, after such a restart */
void knob_update_boot_start(void);     /* the download itself, after it */
knob_update_state_t knob_update_state(void);
int knob_update_percent(void);
const char *knob_update_error(void);
/* True after an update until the new build is confirmed; if the knob restarts
 * before then, it goes back to the previous build. */
bool knob_update_unconfirmed(void);
void knob_update_confirm(void);

/* ---- Crashes ---- */
/* What happened the last time the knob crashed, or "". */
const char *knob_crash_last(void);
/* A short diagnostic from an app, shown on the knob.local page ("" clears). */
void knob_note_set(const char *note);
const char *knob_note(void);

/* ---- Sleep ---- */
void knob_sleep(void);                      /* deep sleep; turning the knob restarts it */

/* ---- Haptics (DRV2605) ---- */
void knob_haptic_click(void);               /* light tick, e.g. one detent or a tap */
void knob_haptic_buzz(void);                /* stronger, e.g. confirm/save */
void knob_haptic_effect(uint8_t effect);    /* any DRV2605 library effect 1..123 */

/* ---- Display ---- */
void knob_display_set_brightness(uint8_t percent);   /* 0..100, saved to NVS */
uint8_t knob_display_get_brightness(void);
void knob_display_set_rotation(uint16_t degrees);    /* 0, 90, 180 or 270 clockwise, saved to NVS */
uint16_t knob_display_get_rotation(void);
/* Call on any user activity you handle yourself; the launcher already does it for knob/touch. */
void knob_activity(void);

/* ---- Preferences (saved; Settings changes them) ---- */
bool knob_haptics_enabled(void);
void knob_haptics_set_enabled(bool on);
void knob_screen_get_timeouts(uint16_t *dim_s, uint16_t *off_s);   /* 0 = never */
void knob_screen_set_timeouts(uint16_t dim_s, uint16_t off_s);
/* When the lock asks for the code. Nothing locks until a code is set. */
bool knob_lock_at_power_on(void);
void knob_lock_set_at_power_on(bool on);
bool knob_lock_after_sleep(void);           /* waking from the ring's Sleep */
void knob_lock_set_after_sleep(bool on);
#define KNOB_LOCK_IDLE_NEVER      0
#define KNOB_LOCK_IDLE_SCREEN_OFF 1         /* as soon as the screen turns off */
uint16_t knob_lock_idle_after(void);        /* one of those, or seconds idle */
void knob_lock_set_idle_after(uint16_t s);
int knob_lock_zones_pref(void);             /* 6 or 12; used until a code exists */
void knob_lock_set_zones_pref(int zones);
int knob_lock_clicks_per_zone(void);        /* knob clicks to move one zone, 2..5 */
void knob_lock_set_clicks_per_zone(int n);

/* ---- Lock ---- */
bool knob_lock_has_code(void);
int knob_lock_zones(void);                  /* zones of the saved code, else the preference */
/* Show the dial to set a new code (entered twice). Long press cancels. done is
 * called when the dial closes, saved or not. */
void knob_lock_set_code(int zones, void (*done)(void));

/* ---- Battery ---- */
float knob_battery_volts(void);
/* True while USB power is connected (charging, or already full: the board
 * can't tell which). knob_battery_percent() is -1 then. */
bool knob_on_usb(void);

#ifdef __cplusplus
}
#endif
