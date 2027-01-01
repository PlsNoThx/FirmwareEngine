/* prefs.c - small saved preferences, cached in RAM. Defaults come from menuconfig. */
#include "nvs.h"
#include "knob_internal.h"

static bool s_loaded;
static uint8_t s_haptics = 1, s_lock_boot, s_lock_wake, s_zones = 6, s_clicks = 3;
static uint16_t s_lock_idle = KNOB_LOCK_IDLE_NEVER;
static uint16_t s_dim = CONFIG_KNOB_DIM_SECONDS, s_off = CONFIG_KNOB_OFF_SECONDS;

static void load(void)
{
    if (s_loaded) return;
    s_loaded = true;
    s_haptics = CONFIG_KNOB_HAPTICS ? 1 : 0;
#if CONFIG_KNOB_LOCK
    s_lock_boot = s_lock_wake = 1;
#endif
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READONLY, &h) != ESP_OK) return;
    nvs_get_u8(h, "haptics", &s_haptics);
    /* "lock_on" was the one switch there used to be; it covered both. */
    if (nvs_get_u8(h, "lock_on", &s_lock_boot) == ESP_OK) s_lock_wake = s_lock_boot;
    nvs_get_u8(h, "lock_wake", &s_lock_wake);
    nvs_get_u16(h, "lock_idle", &s_lock_idle);
    nvs_get_u8(h, "lock_zones", &s_zones);
    nvs_get_u8(h, "lock_clicks", &s_clicks);
    nvs_get_u16(h, "dim_s", &s_dim);
    nvs_get_u16(h, "off_s", &s_off);
    nvs_close(h);
}

static void save_u16(const char *k, uint16_t v)
{
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u16(h, k, v);
    nvs_commit(h);
    nvs_close(h);
}

static void save_u8(const char *k, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, k, v);
    nvs_commit(h);
    nvs_close(h);
}

bool knob_haptics_enabled(void) { load(); return s_haptics; }
void knob_haptics_set_enabled(bool on) { load(); s_haptics = on; save_u8("haptics", on); }
bool knob_lock_at_power_on(void) { load(); return s_lock_boot; }
void knob_lock_set_at_power_on(bool on)
{
    load();
    s_lock_boot = on;
    save_u8("lock_wake", s_lock_wake);   /* first, so "lock_on" stops covering it */
    save_u8("lock_on", on);
}
bool knob_lock_after_sleep(void) { load(); return s_lock_wake; }
void knob_lock_set_after_sleep(bool on) { load(); s_lock_wake = on; save_u8("lock_wake", on); }
uint16_t knob_lock_idle_after(void) { load(); return s_lock_idle; }
void knob_lock_set_idle_after(uint16_t s) { load(); s_lock_idle = s; save_u16("lock_idle", s); }
int knob_lock_zones_pref(void) { load(); return s_zones == 12 ? 12 : 6; }
void knob_lock_set_zones_pref(int zones) { load(); s_zones = (uint8_t)zones; save_u8("lock_zones", s_zones); }
int knob_lock_clicks_per_zone(void) { load(); return s_clicks >= 2 && s_clicks <= 5 ? s_clicks : 3; }
void knob_lock_set_clicks_per_zone(int n) { load(); s_clicks = (uint8_t)n; save_u8("lock_clicks", s_clicks); }

void knob_screen_get_timeouts(uint16_t *dim_s, uint16_t *off_s)
{
    load();
    if (dim_s) *dim_s = s_dim;
    if (off_s) *off_s = s_off;
}

void knob_screen_set_timeouts(uint16_t dim_s, uint16_t off_s)
{
    load();
    s_dim = dim_s;
    s_off = off_s;
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u16(h, "dim_s", dim_s);
    nvs_set_u16(h, "off_s", off_s);
    nvs_commit(h);
    nvs_close(h);
}
