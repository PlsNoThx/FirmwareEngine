#pragma once
#include <stdint.h>

namespace core {

// Every tunable in one place. Persisted by the firmware (storage.cpp).
struct Settings {
  float brewSetpoint = 93.0f;     // degC, at the group (offset applied below)
  float steamSetpoint = 130.0f;   // degC, boiler (stock steam thermostat: 125)
  float brewOffset = 0.0f;        // boiler minus puck temp; probe sits on top of the boiler,
                                  // so expect a few degC. Measure with a Scace or puck probe.
  float readyBand = 1.0f;         // +/- degC counted as READY

  // Starting gains from a simulated ~1 kW / 1.5 kJ/K boiler with 3 s dead time.
  // They line up with GaggiMate users' Lelit Anna values (P61 I0.5 D976 on a
  // 0..1000 output = 0.061 / 0.0005 / 0.976 here). Autotune, then save.
  float kp = 0.08f;               // output is duty 0..1, error in degC
  float ki = 0.0005f;             // per second
  float kd = 1.0f;                // seconds
  float integralZone = 3.0f;      // degC
  float brewBoost = 0.35f;        // feed-forward duty added while brewing
  uint32_t pidWindowMs = 1000;    // SSR time-proportioning window

  float maxTemp = 160.0f;         // hard cut-off, latches FAULT
  uint32_t runawayWindowMs = 60000; // full heat for this long must raise temp...
  float runawayMinRise = 2.0f;      // ...by at least this many degC
  bool powerOnAtBoot = true;      // machine's own power switch is the on/off; no app needed
  uint32_t idleTimeoutMs = 30UL * 60UL * 1000UL; // auto standby, 0 = never
};

}  // namespace core
