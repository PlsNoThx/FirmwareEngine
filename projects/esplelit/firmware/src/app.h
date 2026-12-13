#pragma once
// State shared between the control task and the network task.
// Rule: hold gLock while touching gSettings, gBeans, gStatus or calling control*().
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "machine.h"
#include "safety.h"
#include "settings.h"

constexpr int kMaxBeans = 12;

struct GrindRef {
  float position = NAN;   // knob turns from burr zero (grinder's unit); NAN = none
  char preset[24] = "";   // grinder preset id, label only
};

struct Bean {
  char name[32] = "";
  float brewTemp = 93.0f;
  float doseG = 18.0f;
  float yieldG = 36.0f;
  float doseS = 0;        // grinder dose by time (s); 0 = unset
  float preinfuseS = 0;   // used once pump control (phase 2) exists
  GrindRef grind;
};

struct Status {
  core::State state = core::State::Standby;
  core::Fault fault = core::Fault::None;
  float temp = 0, setpoint = 0, heat = 0, pressure = 0;
  bool tempOk = false, steam = false, autotuning = false;
  bool pidInControl = false;  // false = stock thermostats run the heater (boot, fault, ESP trouble)
  uint32_t shotMs = 0;
  float brewTemp = NAN;          // brew-water probe, NAN if not fitted
  float offsetSuggested = NAN;   // learned boiler-minus-brew offset
  uint32_t offsetShots = 0;
  uint32_t seq = 0;  // bumps on every control tick
};

enum class EventType : uint8_t { ShotStart, ShotEnd, Fault, AutotuneDone };
struct Event { EventType type; uint32_t value; };

extern SemaphoreHandle_t gLock;
extern core::Settings gSettings;
extern Bean gBeans[kMaxBeans];
extern int gBeanCount;
extern char gActiveBean[32];
extern Status gStatus;
extern QueueHandle_t gEvents;  // control -> network

// Control actions (call with gLock held).
void controlPower(bool on);
void controlResetFault();
void controlAutotune(bool start);
void controlSettingsChanged();  // re-apply PID gains etc.
bool controlApplyLearnedOffset();  // copy the learned offset into settings
