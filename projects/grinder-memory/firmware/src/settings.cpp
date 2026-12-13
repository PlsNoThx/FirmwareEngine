#include "settings.h"
#include <Preferences.h>

namespace {
Preferences prefs;
Config cfg;
Preset presetList[MAX_PRESETS];
int nPresets = 0;

void savePresets() {
  prefs.putInt("np", nPresets);
  prefs.putBytes("presets", presetList, sizeof(Preset) * nPresets);
}
}  // namespace

namespace settings {

void begin() {
  prefs.begin("grinder", false);
  size_t n = prefs.getBytesLength("cfg");
  if (n > 0 && n <= sizeof(Config)) prefs.getBytes("cfg", &cfg, n);  // new fields keep defaults
  nPresets = prefs.getInt("np", 0);
  if (nPresets < 0 || nPresets > MAX_PRESETS ||
      prefs.getBytesLength("presets") != sizeof(Preset) * nPresets) {
    nPresets = 0;
  } else if (nPresets > 0) {
    prefs.getBytes("presets", presetList, sizeof(Preset) * nPresets);
  }
}

Config &config() { return cfg; }
void saveConfig() { prefs.putBytes("cfg", &cfg, sizeof(Config)); }

int presetCount() { return nPresets; }
const Preset *presets() { return presetList; }

const Preset *findPreset(const char *id) {
  for (int i = 0; i < nPresets; i++)
    if (strcmp(presetList[i].id, id) == 0) return &presetList[i];
  return nullptr;
}

bool upsertPreset(const char *id, const char *name, float position, float dose_s, float dose_g) {
  if (!id || !*id) return false;
  Preset *p = const_cast<Preset *>(findPreset(id));
  if (!p) {
    if (nPresets >= MAX_PRESETS) return false;
    p = &presetList[nPresets++];
    memset(p, 0, sizeof(Preset));
    strlcpy(p->id, id, sizeof(p->id));
  }
  strlcpy(p->name, (name && *name) ? name : id, sizeof(p->name));
  p->position = position;
  if (dose_s >= 0) p->dose_s = dose_s;
  if (dose_g >= 0) p->dose_g = dose_g;
  savePresets();
  return true;
}

bool deletePreset(const char *id) {
  for (int i = 0; i < nPresets; i++) {
    if (strcmp(presetList[i].id, id) == 0) {
      for (int j = i; j < nPresets - 1; j++) presetList[j] = presetList[j + 1];
      nPresets--;
      savePresets();
      return true;
    }
  }
  return false;
}

SavedPosition loadPosition() {
  SavedPosition p;
  if (prefs.getBytesLength("pos") == sizeof(SavedPosition)) prefs.getBytes("pos", &p, sizeof(p));
  return p;
}

void savePosition(const SavedPosition &p) { prefs.putBytes("pos", &p, sizeof(p)); }

String wifiSsid() { return prefs.getString("ssid", ""); }
String wifiPass() { return prefs.getString("pass", ""); }
void saveWifi(const String &ssid, const String &pass) {
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
}

}  // namespace settings
