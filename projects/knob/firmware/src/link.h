#pragma once
// Wi-Fi + discovery + WebSocket clients for the espresso controller ("lelit")
// and the grinder. Protocol: ../../esplelit/PROTOCOL.md
#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>

struct LelitState {
  bool online = false;
  String state = "--";
  float temp = NAN, setpoint = NAN, pressure = 0;
  float brewTemp = NAN;  // water in the brew tube; NAN if that probe isn't fitted
  uint32_t shotMs = 0;
  String fault, bean;
  bool autotuning = false;
  bool stockHeater = true;  // controller handed the heater back to the stock thermostats
};

struct BeanInfo {
  String name;
  float brewTemp = 93;
  float grind = NAN;  // knob turns
  float doseS = 0, doseG = 0;
};

struct GrinderPreset { String id, name; float position; };
struct GrinderState {
  bool online = false, homed = false, busy = false;
  float position = NAN, target = NAN;
  String error;
  bool dosing = false;
  String doseMode;
  float doseTarget = 0, doseElapsed = 0, doseWeight = NAN;
  std::vector<GrinderPreset> presets;
};

extern LelitState gLelit;
extern GrinderState gGrinder;
extern std::vector<BeanInfo> gBeans;
extern volatile uint32_t gModelSeq;  // bumps on any state change (UI refresh hint)
extern bool gSetupMode;              // no Wi-Fi configured: running setup AP

void linkBegin();
void linkLoop();
void lelitCmd(const char* cmd, const JsonDocument& args);
void grinderCmd(const char* cmd, const JsonDocument& args);
void linkSaveBeanGrind(const String& bean, float position);  // writes into the controller's recipe
