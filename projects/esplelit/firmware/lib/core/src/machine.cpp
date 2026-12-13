#include "machine.h"

namespace core {

const char* stateName(State s) {
  switch (s) {
    case State::Standby: return "STANDBY";
    case State::Heating: return "HEATING";
    case State::Ready: return "READY";
    case State::Brewing: return "BREWING";
    case State::Steam: return "STEAM";
    case State::Fault: return "FAULT";
  }
  return "?";
}

static float absf(float v) { return v < 0 ? -v : v; }

Outputs Machine::update(const Inputs& in) {
  Outputs out;

  // Shot timer follows the brew switch regardless of power state, so a shot
  // pulled with the controller in standby is still timed.
  if (in.brewSwitch && !brewing_) {
    brewing_ = true;
    shotStart_ = in.nowMs;
    out.shotJustStarted = true;
    // Using the machine wakes the controller up.
    if (!power_) power_ = true;
  } else if (!in.brewSwitch && brewing_) {
    brewing_ = false;
    lastShotMs_ = in.nowMs - shotStart_;
    out.shotJustEnded = true;
  }
  out.shotMs = brewing_ ? in.nowMs - shotStart_ : lastShotMs_;
  // Steam switch also wakes from auto-standby, so the machine never needs the
  // app or the knob to be usable.
  if (in.steamSwitch && !steamPrev_ && !power_) power_ = true;
  steamPrev_ = in.steamSwitch;
  if (brewing_ || in.steamSwitch) lastActivity_ = in.nowMs;

  if (power_ && s_.idleTimeoutMs && in.nowMs - lastActivity_ >= s_.idleTimeoutMs) {
    power_ = false;
  }

  if (in.faulted) {
    state_ = State::Fault;
  } else if (!power_) {
    state_ = State::Standby;
  } else if (in.steamSwitch) {
    state_ = State::Steam;
  } else if (brewing_) {
    state_ = State::Brewing;
  } else {
    const float target = s_.brewSetpoint + s_.brewOffset;
    state_ = absf(in.temp - target) <= s_.readyBand ? State::Ready : State::Heating;
  }

  switch (state_) {
    case State::Fault:
    case State::Standby:
      out.heaterEnabled = false;
      break;
    case State::Steam:
      out.heaterEnabled = true;
      out.setpoint = s_.steamSetpoint;
      break;
    case State::Brewing:
      out.heaterEnabled = true;
      out.setpoint = s_.brewSetpoint + s_.brewOffset;
      out.feedForward = s_.brewBoost;
      break;
    default:
      out.heaterEnabled = true;
      out.setpoint = s_.brewSetpoint + s_.brewOffset;
      break;
  }
  out.state = state_;
  return out;
}

}  // namespace core
