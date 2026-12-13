#pragma once
#include <stdint.h>
#include "settings.h"

namespace core {

enum class State : uint8_t { Standby, Heating, Ready, Brewing, Steam, Fault };
const char* stateName(State s);

struct Inputs {
  uint32_t nowMs = 0;
  float temp = 0;          // filtered boiler temperature
  bool brewSwitch = false; // pump running (sensed from the original switch)
  bool steamSwitch = false;
  bool faulted = false;    // from Safety
};

struct Outputs {
  State state = State::Standby;
  bool heaterEnabled = false;
  float setpoint = 0;      // boiler setpoint (brew offset already applied)
  float feedForward = 0;   // extra duty for the PID
  uint32_t shotMs = 0;     // running or last shot duration
  bool shotJustEnded = false;
  bool shotJustStarted = false;
};

class Machine {
 public:
  explicit Machine(const Settings& s) : s_(s) {}

  void powerOn(uint32_t nowMs) { power_ = true; lastActivity_ = nowMs; }
  void powerOff() { power_ = false; }
  bool powered() const { return power_; }

  Outputs update(const Inputs& in);
  State state() const { return state_; }

 private:
  const Settings& s_;
  State state_ = State::Standby;
  bool power_ = false;
  bool brewing_ = false;
  bool steamPrev_ = false;
  uint32_t shotStart_ = 0;
  uint32_t lastShotMs_ = 0;
  uint32_t lastActivity_ = 0;
};

}  // namespace core
