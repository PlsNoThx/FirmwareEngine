#pragma once
#include <ArduinoJson.h>

#include "app.h"

struct NetConfig {
  String ssid, pass, pin;  // pin: optional API PIN ("" = open)
};

void storageBegin();
void storageLoad();          // settings + beans into globals
void storageSaveSettings();  // call with gLock held
void storageSaveBeans();     // call with gLock held
NetConfig storageNetConfig();
void storageSaveNetConfig(const NetConfig& c);

// JSON helpers shared with the web API.
void settingsToJson(const core::Settings& s, JsonObject o);
void settingsFromJson(core::Settings& s, JsonObjectConst o);  // partial update
void beanToJson(const Bean& b, JsonObject o);
bool beanFromJson(Bean& b, JsonObjectConst o);
