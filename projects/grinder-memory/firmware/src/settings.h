#pragma once
#include <Arduino.h>
#include "config.h"

struct Config {
  float min_turns = 0.5f;        // never closer to burr touch than this
  float max_turns = 80.0f;       // coarsest allowed
  uint16_t run_current_ma = 350; // low on purpose: the collar teeth are plastic
  float speed_tps = 2.0f;        // knob turns per second
  bool finer_requires_running = false;
  bool index_learned = false;
  float index_turns = 0.0f;      // position where the index hall sensor triggers
  // Dosing
  float max_grind_s = 30.0f;     // hard cap on any ESP-started grind
  float weight_lead_g = 0.3f;    // learned: grams still falling after the motor stops
  float scale_factor = 1000.0f;  // HX711 counts per gram (calibrate with a known weight)
  bool run_while_adjusting = false;  // ESP runs the grinder during long finer moves (Lelit's advice)
};

struct Preset {
  char id[24];
  char name[32];
  float position;
  float dose_s;   // timed dose, 0 = none
  float dose_g;   // dose by weight (needs the scale), 0 = none
};

struct SavedPosition {
  int64_t enc_total = 0;   // accumulated encoder counts
  uint16_t raw = 0;        // AS5600 raw angle when saved
  int64_t enc_zero = 0;    // enc_total at burr-touch zero
  bool homed = false;
};

namespace settings {
void begin();
Config &config();
void saveConfig();

int presetCount();
const Preset *presets();
const Preset *findPreset(const char *id);
bool upsertPreset(const char *id, const char *name, float position, float dose_s = -1, float dose_g = -1);  // -1 = keep
bool deletePreset(const char *id);

SavedPosition loadPosition();
void savePosition(const SavedPosition &p);

String wifiSsid();
String wifiPass();
void saveWifi(const String &ssid, const String &pass);
}  // namespace settings
