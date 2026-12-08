/* prefs.c - small saved preferences, cached in RAM. Defaults come from menuconfig. */
#include "nvs.h"
#include "knob_internal.h"

static bool s_loaded;
static uint8_t s_haptics = 1, s_lock = 1;
static uint16_t s_dim = CONFIG_KNOB_DIM_SECONDS, s_off = CONFIG_KNOB_OFF_SECONDS;

static void load(void)
{
    if (s_loaded) return;
    s_loaded = true;
    s_haptics = CONFIG_KNOB_HAPTICS ? 1 : 0;
#if CONFIG_KNOB_LOCK
    s_lock = 1;
#else
    s_lock = 0;
#endif
    nvs_handle_t h;
    if (nvs_open("knob", NVS_READONLY, &h) != ESP_OK) return;
    nvs_get_u8(h, "haptics", &s_haptics);
    nvs_get_u8(h, "lock_on", &s_lock);
    nvs_get_u16(h, "dim_s", &s_dim);
    nvs_get_u16(h, "off_s", &s_off);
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
bool knob_lock_enabled(void) { load(); return s_lock; }
void knob_lock_set_enabled(bool on) { load(); s_lock = on; save_u8("lock_on", on); }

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
