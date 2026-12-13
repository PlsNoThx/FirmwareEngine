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
};

struct Preset {
  char id[24];
  char name[32];
  float position;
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
bool upsertPreset(const char *id, const char *name, float position);
bool deletePreset(const char *id);

SavedPosition loadPosition();
void savePosition(const SavedPosition &p);

String wifiSsid();
String wifiPass();
void saveWifi(const String &ssid, const String &pass);
}  // namespace settings
