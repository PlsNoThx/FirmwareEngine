#include "storage.h"

#include <Preferences.h>

static Preferences prefs;

void storageBegin() { prefs.begin("esplelit", false); }

#define S_FIELDS(X)                                                          \
  X(brewSetpoint) X(steamSetpoint) X(brewOffset) X(readyBand) X(kp) X(ki) \
  X(kd) X(integralZone) X(brewBoost) X(maxTemp) X(runawayMinRise)

void settingsToJson(const core::Settings& s, JsonObject o) {
#define X(f) o[#f] = s.f;
  S_FIELDS(X)
#undef X
  o["idleTimeoutMin"] = s.idleTimeoutMs / 60000UL;
  o["powerOnAtBoot"] = s.powerOnAtBoot;
}

void settingsFromJson(core::Settings& s, JsonObjectConst o) {
#define X(f) if (o[#f].is<float>()) s.f = o[#f].as<float>();
  S_FIELDS(X)
#undef X
  if (o["idleTimeoutMin"].is<uint32_t>()) s.idleTimeoutMs = o["idleTimeoutMin"].as<uint32_t>() * 60000UL;
  if (o["powerOnAtBoot"].is<bool>()) s.powerOnAtBoot = o["powerOnAtBoot"].as<bool>();
  // Sanity limits: the UI must not be able to configure something dangerous.
  s.brewSetpoint = constrain(s.brewSetpoint, 80.0f, 105.0f);
  s.steamSetpoint = constrain(s.steamSetpoint, 110.0f, 150.0f);
  s.maxTemp = constrain(s.maxTemp, 120.0f, 165.0f);
  s.brewBoost = constrain(s.brewBoost, 0.0f, 1.0f);
}

void beanToJson(const Bean& b, JsonObject o) {
  o["name"] = b.name;
  o["brew_temp"] = b.brewTemp;
  o["dose_g"] = b.doseG;
  o["yield_g"] = b.yieldG;
  o["dose_s"] = b.doseS;
  o["preinfuse_s"] = b.preinfuseS;
  JsonObject g = o["grind"].to<JsonObject>();
  if (isnan(b.grind.position)) g["position"] = nullptr; else g["position"] = b.grind.position;
  if (b.grind.preset[0]) g["preset"] = b.grind.preset; else g["preset"] = nullptr;
}

bool beanFromJson(Bean& b, JsonObjectConst o) {
  const char* name = o["name"];
  if (!name || !name[0]) return false;
  strlcpy(b.name, name, sizeof(b.name));
  b.brewTemp = constrain(o["brew_temp"] | 93.0f, 80.0f, 105.0f);
  b.doseG = o["dose_g"] | 18.0f;
  b.yieldG = o["yield_g"] | 36.0f;
  b.doseS = o["dose_s"] | 0.0f;
  b.preinfuseS = o["preinfuse_s"] | 0.0f;
  JsonObjectConst g = o["grind"];
  b.grind.position = g["position"].is<float>() ? g["position"].as<float>() : NAN;
  strlcpy(b.grind.preset, g["preset"] | "", sizeof(b.grind.preset));
  return true;
}

void storageLoad() {
  JsonDocument doc;
  if (!deserializeJson(doc, prefs.getString("settings", "{}")))
    settingsFromJson(gSettings, doc.as<JsonObjectConst>());

  doc.clear();
  gBeanCount = 0;
  if (!deserializeJson(doc, prefs.getString("beans", "[]"))) {
    for (JsonObjectConst o : doc.as<JsonArrayConst>()) {
      if (gBeanCount >= kMaxBeans) break;
      if (beanFromJson(gBeans[gBeanCount], o)) gBeanCount++;
    }
  }
  strlcpy(gActiveBean, prefs.getString("bean", "").c_str(), sizeof(gActiveBean));
}

void storageSaveSettings() {
  JsonDocument doc;
  settingsToJson(gSettings, doc.to<JsonObject>());
  String s;
  serializeJson(doc, s);
  prefs.putString("settings", s);
  prefs.putString("bean", gActiveBean);
}

void storageSaveBeans() {
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (int i = 0; i < gBeanCount; i++) beanToJson(gBeans[i], arr.add<JsonObject>());
  String s;
  serializeJson(doc, s);
  prefs.putString("beans", s);
}

NetConfig storageNetConfig() {
  return {prefs.getString("ssid", ""), prefs.getString("pass", ""), prefs.getString("pin", "")};
}

void storageSaveNetConfig(const NetConfig& c) {
  prefs.putString("ssid", c.ssid);
  prefs.putString("pass", c.pass);
  prefs.putString("pin", c.pin);
}
